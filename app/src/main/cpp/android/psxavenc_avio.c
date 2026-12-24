#define _LARGEFILE64_SOURCE
#include "psxavenc_avio.h"
#include "psxavenc_log.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define AVIO_FD_BUFFER_SIZE 65536

static int avio_interrupt_cb(void *opaque) {
	(void)opaque;
	return psxavenc_is_cancelled() ? 1 : 0;
}

static int avio_fd_read(void *opaque, uint8_t *buf, int buf_size) {
	psxavenc_avio_fd_ctx_t *ctx = (psxavenc_avio_fd_ctx_t *)opaque;
	if (ctx == NULL || ctx->dup_fd < 0) {
		return AVERROR(EBADF);
	}
	for (;;) {
		if (psxavenc_is_cancelled()) {
			return AVERROR_EXIT;
		}
		ssize_t n = read(ctx->dup_fd, buf, (size_t)buf_size);
		if (n > 0) {
			return (int)n;
		}
		if (n == 0) {
			return AVERROR_EOF;
		}
		if (errno == EINTR) {
			continue;
		}
		return AVERROR(errno);
	}
}

#if defined(LIBAVFORMAT_VERSION_MAJOR) && LIBAVFORMAT_VERSION_MAJOR >= 61
static int avio_fd_write(void *opaque, const uint8_t *buf, int buf_size) {
#else
static int avio_fd_write(void *opaque, uint8_t *buf, int buf_size) {
#endif
	psxavenc_avio_fd_ctx_t *ctx = (psxavenc_avio_fd_ctx_t *)opaque;
	if (ctx == NULL || ctx->dup_fd < 0) {
		return AVERROR(EBADF);
	}
	int written = 0;
	while (written < buf_size) {
		if (psxavenc_is_cancelled()) {
			return AVERROR_EXIT;
		}
		ssize_t n = write(ctx->dup_fd, buf + written, (size_t)(buf_size - written));
		if (n > 0) {
			written += (int)n;
			ctx->bytes_written += n;
			continue;
		}
		if (n < 0 && errno == EINTR) {
			continue;
		}
		return AVERROR(errno ? errno : EIO);
	}
	return written;
}

static int64_t avio_fd_seek(void *opaque, int64_t offset, int whence) {
	psxavenc_avio_fd_ctx_t *ctx = (psxavenc_avio_fd_ctx_t *)opaque;
	if (ctx == NULL || ctx->dup_fd < 0) {
		return AVERROR(EBADF);
	}
	if (whence == AVSEEK_SIZE) {
		return ctx->size >= 0 ? ctx->size : AVERROR(ENOSYS);
	}
	if (!ctx->seekable) {
		return AVERROR(ESPIPE);
	}
	int real_whence = whence & ~AVSEEK_FORCE;
#ifdef __ANDROID__
	off64_t pos = lseek64(ctx->dup_fd, (off64_t)offset, real_whence);
#else
	off_t pos = lseek(ctx->dup_fd, (off_t)offset, real_whence);
#endif
	if (pos < 0) {
		return AVERROR(errno);
	}
	return (int64_t)pos;
}

psxavenc_status_t psxavenc_avio_open_fd(int in_fd, const char *name_hint, AVFormatContext **out_fmt,
                                        psxavenc_avio_fd_ctx_t **out_ctx, psxavenc_error_t *err) {
	if (out_fmt == NULL || out_ctx == NULL || in_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "avio_open", -1, -1, EINVAL, 0,
		                   "Invalid input file descriptor");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	*out_fmt = NULL;
	*out_ctx = NULL;

	int dup_fd = dup(in_fd);
	if (dup_fd < 0) {
		int e = errno;
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "avio_open", -1, -1, e, 0,
		                   "dup() failed on input descriptor: %s", strerror(e));
		return PSXAVENC_INPUT_OPEN_FAILED;
	}

#ifdef __ANDROID__
	off64_t probe_seek = lseek64(dup_fd, 0, SEEK_SET);
#else
	off_t probe_seek = lseek(dup_fd, 0, SEEK_SET);
#endif
	if (probe_seek < 0) {
		int e = errno;
		close(dup_fd);
		psxavenc_error_set(err, PSXAVENC_INPUT_UNSUPPORTED, "avio_open", -1, -1, e, 0,
		                   "Input descriptor is not seekable (%s)", strerror(e));
		return PSXAVENC_INPUT_UNSUPPORTED;
	}

	struct stat st;
	int64_t file_size = -1;
	if (fstat(dup_fd, &st) == 0 && S_ISREG(st.st_mode)) {
		file_size = (int64_t)st.st_size;
	}

	psxavenc_avio_fd_ctx_t *ctx = (psxavenc_avio_fd_ctx_t *)calloc(1, sizeof(psxavenc_avio_fd_ctx_t));
	if (ctx == NULL) {
		close(dup_fd);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_open", -1, -1, ENOMEM, 0,
		                   "Failed to allocate AVIO fd context");
		return PSXAVENC_OUT_OF_MEMORY;
	}
	ctx->dup_fd = dup_fd;
	ctx->seekable = true;
	ctx->size = file_size;

	unsigned char *avio_buf = (unsigned char *)av_malloc(AVIO_FD_BUFFER_SIZE);
	if (avio_buf == NULL) {
		close(dup_fd);
		free(ctx);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_open", -1, -1, ENOMEM, 0,
		                   "Failed to allocate AVIO buffer");
		return PSXAVENC_OUT_OF_MEMORY;
	}

	AVIOContext *avio = avio_alloc_context(avio_buf, AVIO_FD_BUFFER_SIZE, 0, ctx, avio_fd_read, NULL, avio_fd_seek);
	if (avio == NULL) {
		av_free(avio_buf);
		close(dup_fd);
		free(ctx);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_open", -1, -1, ENOMEM, 0,
		                   "avio_alloc_context() failed");
		return PSXAVENC_OUT_OF_MEMORY;
	}
	avio->seekable = AVIO_SEEKABLE_NORMAL;

	AVFormatContext *fmt = avformat_alloc_context();
	if (fmt == NULL) {
		av_freep(&avio->buffer);
		avio_context_free(&avio);
		close(dup_fd);
		free(ctx);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_open", -1, -1, ENOMEM, 0,
		                   "avformat_alloc_context() failed");
		return PSXAVENC_OUT_OF_MEMORY;
	}

	fmt->pb = avio;
	fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
	fmt->interrupt_callback.callback = avio_interrupt_cb;
	fmt->interrupt_callback.opaque = NULL;

	const char *hint = (name_hint != NULL && name_hint[0] != '\0') ? name_hint : "input.bin";
	int ret = avformat_open_input(&fmt, hint, NULL, NULL);
	if (ret < 0) {
		if (fmt != NULL) {
			bool custom_io = (fmt->flags & AVFMT_FLAG_CUSTOM_IO) != 0;
			AVIOContext *pb = custom_io ? fmt->pb : NULL;
			avformat_close_input(&fmt);
			if (pb != NULL) {
				av_freep(&pb->buffer);
				avio_context_free(&pb);
			}
		} else {
			av_freep(&avio->buffer);
			avio_context_free(&avio);
		}
		close(dup_fd);
		free(ctx);
		if (psxavenc_is_cancelled() || ret == AVERROR_EXIT) {
			psxavenc_error_set(err, PSXAVENC_CANCELLED, "avio_open", -1, -1, 0, ret, "Cancelled while opening input");
			return PSXAVENC_CANCELLED;
		}
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "avio_open", -1, -1, 0, ret, "Could not open input stream");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}

	ret = avformat_find_stream_info(fmt, NULL);
	if (ret < 0) {
		bool custom_io = (fmt->flags & AVFMT_FLAG_CUSTOM_IO) != 0;
		AVIOContext *pb = custom_io ? fmt->pb : NULL;
		avformat_close_input(&fmt);
		if (pb != NULL) {
			av_freep(&pb->buffer);
			avio_context_free(&pb);
		}
		close(dup_fd);
		free(ctx);
		if (psxavenc_is_cancelled() || ret == AVERROR_EXIT) {
			psxavenc_error_set(err, PSXAVENC_CANCELLED, "stream_info", -1, -1, 0, ret, "Cancelled while probing input");
			return PSXAVENC_CANCELLED;
		}
		psxavenc_error_set(err, PSXAVENC_INPUT_UNSUPPORTED, "stream_info", -1, -1, 0, ret, "Could not probe stream info");
		return PSXAVENC_INPUT_UNSUPPORTED;
	}

	*out_fmt = fmt;
	*out_ctx = ctx;
	return PSXAVENC_OK;
}

void psxavenc_avio_close_fd(AVFormatContext **fmt, psxavenc_avio_fd_ctx_t **ctx) {
	if (fmt != NULL && *fmt != NULL) {
		bool custom_io = ((*fmt)->flags & AVFMT_FLAG_CUSTOM_IO) != 0;
		AVIOContext *pb = custom_io ? (*fmt)->pb : NULL;
		avformat_close_input(fmt);
		if (pb != NULL) {
			av_freep(&pb->buffer);
			avio_context_free(&pb);
		}
	}
	if (ctx != NULL && *ctx != NULL) {
		if ((*ctx)->dup_fd >= 0) {
			close((*ctx)->dup_fd);
			(*ctx)->dup_fd = -1;
		}
		free(*ctx);
		*ctx = NULL;
	}
}

psxavenc_status_t psxavenc_avio_open_fd_write(int out_fd, AVIOContext **out_pb,
                                              psxavenc_avio_fd_ctx_t **out_ctx, psxavenc_error_t *err) {
	if (out_pb == NULL || out_ctx == NULL || out_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "avio_write_open", -1, -1, EINVAL, 0,
		                   "Invalid output file descriptor");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	*out_pb = NULL;
	*out_ctx = NULL;

	int dup_fd = dup(out_fd);
	if (dup_fd < 0) {
		int e = errno;
		psxavenc_error_set(err, PSXAVENC_OUTPUT_OPEN_FAILED, "avio_write_open", -1, -1, e, 0,
		                   "dup() failed on output descriptor: %s", strerror(e));
		return PSXAVENC_OUTPUT_OPEN_FAILED;
	}

	if (ftruncate(dup_fd, 0) < 0) {
		// Non-fatal on pipes/streams.
	}
	bool seekable = (lseek(dup_fd, 0, SEEK_SET) == 0);

	psxavenc_avio_fd_ctx_t *ctx = (psxavenc_avio_fd_ctx_t *)calloc(1, sizeof(*ctx));
	if (!ctx) {
		close(dup_fd);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_write_open", -1, -1, ENOMEM, 0,
		                   "Out of memory allocating write AVIO context");
		return PSXAVENC_OUT_OF_MEMORY;
	}
	ctx->dup_fd = dup_fd;
	ctx->seekable = seekable;
	ctx->size = -1;

	unsigned char *avio_buf = (unsigned char *)av_malloc(AVIO_FD_BUFFER_SIZE);
	if (!avio_buf) {
		close(dup_fd);
		free(ctx);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_write_open", -1, -1, ENOMEM, 0,
		                   "Out of memory allocating write AVIO buffer");
		return PSXAVENC_OUT_OF_MEMORY;
	}

	AVIOContext *pb = avio_alloc_context(
		avio_buf, AVIO_FD_BUFFER_SIZE, 1, ctx, NULL, avio_fd_write, seekable ? avio_fd_seek : NULL
	);
	if (!pb) {
		av_free(avio_buf);
		close(dup_fd);
		free(ctx);
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "avio_write_open", -1, -1, ENOMEM, 0,
		                   "avio_alloc_context() failed for output");
		return PSXAVENC_OUT_OF_MEMORY;
	}
	pb->seekable = seekable ? AVIO_SEEKABLE_NORMAL : 0;
	*out_pb = pb;
	*out_ctx = ctx;
	return PSXAVENC_OK;
}

void psxavenc_avio_close_fd_write(AVIOContext **pb, psxavenc_avio_fd_ctx_t **ctx) {
	if (pb != NULL && *pb != NULL) {
		avio_flush(*pb);
		av_freep(&(*pb)->buffer);
		avio_context_free(pb);
	}
	if (ctx != NULL && *ctx != NULL) {
		if ((*ctx)->dup_fd >= 0) {
			close((*ctx)->dup_fd);
			(*ctx)->dup_fd = -1;
		}
		free(*ctx);
		*ctx = NULL;
	}
}
