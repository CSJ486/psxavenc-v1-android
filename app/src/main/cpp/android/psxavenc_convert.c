#include "psxavenc_api.h"
#include "psxavenc_avio.h"
#include "psxavenc_log.h"
#include "psxavenc_psxdec.h"
#include "args.h"
#include "libpsxav.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const uint8_t CD_SYNC_BYTES[12] = {
	0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
};

static double conv_monotonic_sec(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
		return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
	return (double)time(NULL);
}

static uint32_t le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t le16(const uint8_t *p) {
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t be32(const uint8_t *p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static uint16_t be16(const uint8_t *p) {
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static const char *map_container_to_muxer(const char *container) {
	if (!container || !container[0]) return "mp4";
	if (strcmp(container, "mkv") == 0) return "matroska";
	if (strcmp(container, "aac") == 0) return "adts";
	if (strcmp(container, "m4a") == 0) return "ipod";
	if (strcmp(container, "mpegts") == 0) return "mpegts";
	if (strcmp(container, "ts") == 0) return "mpegts";
	return container;
}

static bool is_audio_only_container(const char *container) {
	return strcmp(container, "wav") == 0 || strcmp(container, "flac") == 0 ||
	       strcmp(container, "mp3") == 0 || strcmp(container, "aac") == 0 ||
	       strcmp(container, "m4a") == 0 || strcmp(container, "ogg") == 0 ||
	       strcmp(container, "opus") == 0 || strcmp(container, "aiff") == 0;
}

static int detect_psx_format(int fd, int64_t file_size, psxavenc_psx_probe_t *out) {
	uint8_t buf[2352 * 4];
	memset(buf, 0, sizeof(buf));
	lseek(fd, 0, SEEK_SET);
	ssize_t n = read(fd, buf, sizeof(buf));
	lseek(fd, 0, SEEK_SET);
	if (n < 16) return -1;

	/* ADP (AIFF-APCM) */
	if (n >= 54 && memcmp(buf, "FORM", 4) == 0 && memcmp(buf + 8, "AIFF", 4) == 0 &&
	    memcmp(buf + 12, "COMM", 4) == 0 && memcmp(buf + 38, "APCM", 4) == 0) {
		if (out) {
			out->detected_format = FORMAT_ADP;
			out->has_audio = 1;
			out->channels = (int)be16(buf + 20);
			out->bits_per_sample = (int)be16(buf + 26);
			out->sample_rate = (int)psxdec_decode_ieee_extended(buf + 28);
			uint32_t apcm_size = be32(buf + 42);
			out->sector_size = (int)be32(buf + 50);
			out->total_sectors = (apcm_size >= 8 && out->sector_size > 0) ? (int64_t)((apcm_size - 8) / (uint32_t)out->sector_size) : 0;
			int spb = (out->bits_per_sample == 8) ? 2016 : 4032;
			if (out->channels == 2) spb /= 2;
			(void)spb;
			uint32_t frames = be32(buf + 22);
			if (out->sample_rate > 0) {
				out->duration_sec = (double)frames / (double)out->sample_rate;
			}
		}
		return FORMAT_ADP;
	}

	/* VAGp / VAGi */
	if (n >= 0x30 && memcmp(buf, "VAG", 3) == 0 && (buf[3] == 'p' || buf[3] == 'i')) {
		bool is_i = (buf[3] == 'i');
		if (out) {
			out->detected_format = is_i ? FORMAT_VAGI : FORMAT_VAG;
			out->has_audio = 1;
			out->interleave = is_i ? (int)le32(buf + 0x08) : 0;
			uint32_t len_ch = be32(buf + 0x0C);
			out->sample_rate = (int)be32(buf + 0x10);
			out->channels = buf[0x1E] > 0 ? buf[0x1E] : 1;
			out->bits_per_sample = 4;
			out->sector_size = 16;
			out->total_sectors = (int64_t)(len_ch / 16);
			if (out->sample_rate > 0) {
				out->duration_sec = (double)((int64_t)(len_ch / 16) * 28) / (double)out->sample_rate;
			}
		}
		return is_i ? FORMAT_VAGI : FORMAT_VAG;
	}

	/* Raw CD Mode 2 (2352 bytes/sector) */
	if (n >= 2352 && memcmp(buf, CD_SYNC_BYTES, 12) == 0 && (file_size % 2352) == 0) {
		int64_t nsec = file_size / 2352;
		bool has_v = false, has_a = false;
		int w = 0, h = 0, bs = 0, sr = 0, ch = 0, bps = 0;
		for (int i = 0; i < 4 && (i * 2352 + 64) <= n; i++) {
			const uint8_t *sec = buf + i * 2352;
			const uint8_t *sub = sec + 16;
			if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
				has_a = true;
				ch = (sub[3] & 1) ? 2 : 1;
				sr = (sub[3] & 4) ? 18900 : 37800;
				bps = (sub[3] & 16) ? 8 : 4;
			} else if (sec[24] == 0x60 && sec[25] == 0x01) {
				has_v = true;
				w = (int)le16(sec + 24 + 16);
				h = (int)le16(sec + 24 + 18);
				bs = sec[24 + 20 + 6];
			}
		}
		int fmt = has_v ? FORMAT_STRCD : FORMAT_XACD;
		if (out) {
			out->detected_format = fmt;
			out->has_video = has_v ? 1 : 0;
			out->has_audio = has_a ? 1 : 0;
			out->width = w; out->height = h; out->bs_version = bs;
			out->sample_rate = sr; out->channels = ch; out->bits_per_sample = bps;
			out->sector_size = 2352;
			out->total_sectors = nsec;
			out->fps_num = has_v ? 15 : 0; out->fps_den = 1;
			out->duration_sec = (double)nsec / 150.0;
		}
		return fmt;
	}

	/* Headerless XA/STR (2336 bytes/sector) */
	if (n >= 2336 && (file_size % 2336) == 0 && memcmp(buf, buf + 4, 4) == 0) {
		bool has_v = false, has_a = false;
		int w = 0, h = 0, bs = 0, sr = 0, ch = 0, bps = 0;
		for (int i = 0; i < 4 && (i * 2336 + 64) <= n; i++) {
			const uint8_t *sec = buf + i * 2336;
			if (sec[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
				has_a = true;
				ch = (sec[3] & 1) ? 2 : 1;
				sr = (sec[3] & 4) ? 18900 : 37800;
				bps = (sec[3] & 16) ? 8 : 4;
			} else if (sec[8] == 0x60 && sec[9] == 0x01) {
				has_v = true;
				w = (int)le16(sec + 8 + 16);
				h = (int)le16(sec + 8 + 18);
				bs = sec[8 + 20 + 6];
			}
		}
		if (has_v || has_a) {
			int fmt = has_v ? FORMAT_STR : FORMAT_XA;
			if (out) {
				out->detected_format = fmt;
				out->has_video = has_v ? 1 : 0;
				out->has_audio = has_a ? 1 : 0;
				out->width = w; out->height = h; out->bs_version = bs;
				out->sample_rate = sr; out->channels = ch; out->bits_per_sample = bps;
				out->sector_size = 2336;
				out->total_sectors = file_size / 2336;
				out->fps_num = has_v ? 15 : 0; out->fps_den = 1;
				out->duration_sec = (double)(file_size / 2336) / 150.0;
			}
			return fmt;
		}
	}

	/* STRV (2048 bytes/sector) */
	if (n >= 2048 && (file_size % 2048) == 0 && buf[0] == 0x60 && buf[1] == 0x01) {
		if (out) {
			out->detected_format = FORMAT_STRV;
			out->has_video = 1;
			out->width = (int)le16(buf + 16);
			out->height = (int)le16(buf + 18);
			out->bs_version = buf[20 + 6];
			out->sector_size = 2048;
			out->total_sectors = file_size / 2048;
			out->fps_num = 15; out->fps_den = 1;
			out->duration_sec = (double)(file_size / 2048) / 150.0;
		}
		return FORMAT_STRV;
	}

	/* SBS raw BS frame stream */
	if (n >= 8 && buf[3] == 0x38 && (buf[6] == 0x02 || buf[6] == 0x03)) {
		if (out) {
			out->detected_format = FORMAT_SBS;
			out->has_video = 1;
			out->bs_version = buf[6];
			out->fps_num = 15; out->fps_den = 1;
		}
		return FORMAT_SBS;
	}

	/* Fallback raw SPU */
	if ((file_size % 16) == 0) {
		if (out) {
			out->detected_format = FORMAT_SPU;
			out->has_audio = 1;
			out->bits_per_sample = 4;
			out->sector_size = 16;
			out->total_sectors = file_size / 16;
		}
		return FORMAT_SPU;
	}
	return -1;
}

psxavenc_status_t psxavenc_probe_psx_fd(int in_fd, int format_hint,
                                        int fallback_rate, int fallback_ch, int fallback_interleave,
                                        psxavenc_psx_probe_t *out_probe,
                                        psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	if (!out_probe || in_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "psx_probe", -1, -1, EINVAL, 0, "Invalid PSX probe args");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out_probe, 0, sizeof(*out_probe));
	out_probe->detected_format = -1;

	int dup_fd = dup(in_fd);
	if (dup_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "psx_probe", -1, -1, errno, 0, "dup() failed");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}
	struct stat st;
	if (fstat(dup_fd, &st) != 0) {
		close(dup_fd);
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "psx_probe", -1, -1, errno, 0, "fstat() failed");
		return PSXAVENC_IO_ERROR;
	}
	out_probe->file_size = (int64_t)st.st_size;

	int fmt = detect_psx_format(dup_fd, out_probe->file_size, out_probe);
	if (format_hint >= 0) {
		out_probe->detected_format = format_hint;
		fmt = format_hint;
	}
	close(dup_fd);

	if (fmt < 0) {
		psxavenc_error_set(err, PSXAVENC_INPUT_UNSUPPORTED, "psx_probe", -1, -1, 0, 0,
		                   "Unrecognized PSX media format");
		return PSXAVENC_INPUT_UNSUPPORTED;
	}
	if ((fmt == FORMAT_SPU || fmt == FORMAT_SPUI) && out_probe->sample_rate <= 0) {
		out_probe->sample_rate = fallback_rate > 0 ? fallback_rate : 44100;
		out_probe->channels = (fmt == FORMAT_SPUI && fallback_ch > 0) ? fallback_ch : 1;
		out_probe->interleave = (fmt == FORMAT_SPUI && fallback_interleave > 0) ? fallback_interleave : 2048;
		if (out_probe->sample_rate > 0 && out_probe->channels > 0) {
			out_probe->duration_sec = (double)((out_probe->file_size / (16 * out_probe->channels)) * 28) / (double)out_probe->sample_rate;
		}
	}
	snprintf(out_probe->format_name, sizeof(out_probe->format_name), "%s", psxavenc_format_name(fmt));
	snprintf(out_probe->summary, sizeof(out_probe->summary), "%s | %lld bytes | %s%s%s",
	         out_probe->format_name, (long long)out_probe->file_size,
	         out_probe->has_video ? "Video " : "",
	         (out_probe->has_video && out_probe->has_audio) ? "+ " : "",
	         out_probe->has_audio ? "Audio" : "");
	return PSXAVENC_OK;
}

/* ---------------- FFmpeg 8.0.1 Output Pipeline ---------------- */

typedef struct {
	AVFormatContext *fmt;
	AVIOContext *pb;
	psxavenc_avio_fd_ctx_t *pb_ctx;

	AVStream *v_stream;
	AVCodecContext *v_ctx;
	struct SwsContext *sws;
	AVFrame *v_frame;
	int64_t next_v_pts;
	int src_w, src_h;
	int dst_w, dst_h;

	AVStream *a_stream;
	AVCodecContext *a_ctx;
	struct SwrContext *swr;
	AVAudioFifo *a_fifo;
	AVFrame *a_frame;
	int64_t next_a_pts;
	int src_sr, src_ch;
	int dst_sr, dst_ch;

	bool header_written;
	int64_t v_frames_out;
	int64_t a_samples_in;
} conv_mux_t;

static bool open_mux_output(conv_mux_t *m, int out_fd, const psxavenc_convert_options_t *opts,
                            bool want_video, int src_w, int src_h, int src_fps_num, int src_fps_den,
                            bool want_audio, int src_sr, int src_ch,
                            psxavenc_error_t *err) {
	memset(m, 0, sizeof(*m));
	const char *mux_name = map_container_to_muxer(opts->output_container);
	if (avformat_alloc_output_context2(&m->fmt, NULL, mux_name, NULL) < 0 || !m->fmt) {
		psxavenc_error_set(err, PSXAVENC_UNSUPPORTED_FEATURE, "conv_mux", -1, -1, 0, 0,
		                   "Output container '%s' is not available in this FFmpeg build", opts->output_container);
		return false;
	}

	psxavenc_status_t st = psxavenc_avio_open_fd_write(out_fd, &m->pb, &m->pb_ctx, err);
	if (st != PSXAVENC_OK) {
		avformat_free_context(m->fmt);
		m->fmt = NULL;
		return false;
	}
	m->fmt->pb = m->pb;
	m->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

	if (want_video && !is_audio_only_container(opts->output_container)) {
		const AVCodec *vc = avcodec_find_encoder_by_name(opts->video_codec);
		if (!vc) {
			psxavenc_error_set(err, PSXAVENC_UNSUPPORTED_FEATURE, "conv_video", -1, -1, 0, 0,
			                   "Video encoder '%s' is unavailable in this LGPL FFmpeg build", opts->video_codec);
			return false;
		}
		m->v_stream = avformat_new_stream(m->fmt, NULL);
		m->v_ctx = avcodec_alloc_context3(vc);
		if (!m->v_stream || !m->v_ctx) {
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_video", -1, -1, ENOMEM, 0, "OOM creating video encoder");
			return false;
		}

		m->src_w = src_w;
		m->src_h = src_h;
		m->dst_w = (opts->target_width > 0) ? (opts->target_width & ~1) : src_w;
		m->dst_h = (opts->target_height > 0) ? (opts->target_height & ~1) : src_h;
		if (m->dst_w < 16) m->dst_w = 16;
		if (m->dst_h < 16) m->dst_h = 16;

		int fps_n = (opts->target_fps_num > 0) ? opts->target_fps_num : (src_fps_num > 0 ? src_fps_num : 15);
		int fps_d = (opts->target_fps_den > 0) ? opts->target_fps_den : (src_fps_den > 0 ? src_fps_den : 1);

		m->v_ctx->width = m->dst_w;
		m->v_ctx->height = m->dst_h;
		m->v_ctx->time_base = (AVRational){ fps_d, fps_n };
		m->v_ctx->framerate = (AVRational){ fps_n, fps_d };
		m->v_ctx->pix_fmt = (strcmp(opts->video_codec, "mjpeg") == 0) ? AV_PIX_FMT_YUVJ420P :
		                    (strcmp(opts->video_codec, "png") == 0) ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_YUV420P;
		int dst_full_range = (m->v_ctx->pix_fmt == AV_PIX_FMT_YUVJ420P || m->v_ctx->pix_fmt == AV_PIX_FMT_RGB24) ? 1 : 0;
		m->v_ctx->colorspace = AVCOL_SPC_SMPTE170M;
		m->v_ctx->color_range = dst_full_range ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
		m->v_ctx->gop_size = 12;
		if (opts->video_bitrate_kbps > 0) {
			m->v_ctx->bit_rate = (int64_t)opts->video_bitrate_kbps * 1000;
		} else if (opts->quality_level > 0 && strcmp(opts->video_codec, "ffv1") != 0 &&
		           strcmp(opts->video_codec, "rawvideo") != 0 && strcmp(opts->video_codec, "png") != 0) {
			m->v_ctx->flags |= AV_CODEC_FLAG_QSCALE;
			m->v_ctx->global_quality = opts->quality_level * FF_QP2LAMBDA;
		}
		if (m->fmt->oformat->flags & AVFMT_GLOBALHEADER)
			m->v_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

		int ret = avcodec_open2(m->v_ctx, vc, NULL);
		if (ret < 0) {
			psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_video", -1, -1, 0, ret,
			                   "Failed to open video encoder '%s'", opts->video_codec);
			return false;
		}
		if (avcodec_parameters_from_context(m->v_stream->codecpar, m->v_ctx) < 0) {
			psxavenc_error_set(err, PSXAVENC_INTERNAL_ERROR, "conv_video", -1, -1, 0, 0, "codecpar copy failed");
			return false;
		}
		m->v_stream->time_base = m->v_ctx->time_base;

		m->sws = sws_getContext(src_w, src_h, AV_PIX_FMT_YUV420P,
		                        m->dst_w, m->dst_h, m->v_ctx->pix_fmt,
		                        SWS_BICUBIC, NULL, NULL, NULL);
		m->v_frame = av_frame_alloc();
		if (!m->sws || !m->v_frame) {
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_video", -1, -1, ENOMEM, 0, "OOM allocating video frame");
			return false;
		}
		/* PSX MDEC decodes full-range BT.601 YCbCr [0..255], matching decoding.c. */
		sws_setColorspaceDetails(
			m->sws,
			sws_getCoefficients(SWS_CS_ITU601),
			1,
			sws_getCoefficients(SWS_CS_ITU601),
			dst_full_range,
			0,
			1 << 16,
			1 << 16
		);
		m->v_frame->format = m->v_ctx->pix_fmt;
		m->v_frame->width = m->dst_w;
		m->v_frame->height = m->dst_h;
		m->v_frame->colorspace = m->v_ctx->colorspace;
		m->v_frame->color_range = m->v_ctx->color_range;
		if (av_frame_get_buffer(m->v_frame, 32) < 0) {
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_video", -1, -1, ENOMEM, 0, "OOM allocating video buffer");
			return false;
		}
	}

	if (want_audio) {
		const AVCodec *ac = avcodec_find_encoder_by_name(opts->audio_codec);
		if (!ac) {
			psxavenc_error_set(err, PSXAVENC_UNSUPPORTED_FEATURE, "conv_audio", -1, -1, 0, 0,
			                   "Audio encoder '%s' is unavailable in this LGPL FFmpeg build", opts->audio_codec);
			return false;
		}
		m->a_stream = avformat_new_stream(m->fmt, NULL);
		m->a_ctx = avcodec_alloc_context3(ac);
		if (!m->a_stream || !m->a_ctx) {
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_audio", -1, -1, ENOMEM, 0, "OOM creating audio encoder");
			return false;
		}

		m->src_sr = src_sr > 0 ? src_sr : 44100;
		m->src_ch = (src_ch == 2) ? 2 : 1;
		m->dst_sr = (opts->audio_sample_rate > 0) ? opts->audio_sample_rate : m->src_sr;
		m->dst_ch = (opts->audio_channels == 1 || opts->audio_channels == 2) ? opts->audio_channels : m->src_ch;

		if (strcmp(opts->audio_codec, "opus") == 0) {
			m->dst_sr = 48000;
		} else if (strcmp(opts->audio_codec, "mp2") == 0) {
			if (m->dst_sr != 32000 && m->dst_sr != 44100 && m->dst_sr != 48000) m->dst_sr = 44100;
		} else if (strcmp(opts->audio_codec, "aac") == 0 || strcmp(opts->audio_codec, "libmp3lame") == 0) {
			if (m->dst_sr != 48000 && m->dst_sr != 44100 && m->dst_sr != 32000 &&
			    m->dst_sr != 24000 && m->dst_sr != 22050 && m->dst_sr != 16000) {
				m->dst_sr = (m->dst_sr <= 22050) ? 22050 : 44100;
			}
		}

		enum AVSampleFormat target_fmt = AV_SAMPLE_FMT_S16;
		if (strcmp(opts->audio_codec, "aac") == 0 || strcmp(opts->audio_codec, "vorbis") == 0 || strcmp(opts->audio_codec, "opus") == 0) {
			target_fmt = AV_SAMPLE_FMT_FLTP;
		} else if (strcmp(opts->audio_codec, "alac") == 0) {
			target_fmt = AV_SAMPLE_FMT_S16P;
		} else if (strcmp(opts->audio_codec, "pcm_s16be") == 0) {
			target_fmt = AV_SAMPLE_FMT_S16;
		}

		m->a_ctx->sample_rate = m->dst_sr;
		m->a_ctx->sample_fmt = target_fmt;
		av_channel_layout_default(&m->a_ctx->ch_layout, m->dst_ch);
		m->a_ctx->time_base = (AVRational){ 1, m->dst_sr };
		if (opts->audio_bitrate_kbps > 0 && strcmp(opts->audio_codec, "flac") != 0 &&
		    strncmp(opts->audio_codec, "pcm_", 4) != 0 && strcmp(opts->audio_codec, "alac") != 0) {
			m->a_ctx->bit_rate = (int64_t)opts->audio_bitrate_kbps * 1000;
		}
		if (strcmp(opts->audio_codec, "opus") == 0 || strcmp(opts->audio_codec, "vorbis") == 0) {
			m->a_ctx->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
		}
		if (m->fmt->oformat->flags & AVFMT_GLOBALHEADER)
			m->a_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

		int ret = avcodec_open2(m->a_ctx, ac, NULL);
		if (ret < 0) {
			psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_audio", -1, -1, 0, ret,
			                   "Failed to open audio encoder '%s'", opts->audio_codec);
			return false;
		}
		if (avcodec_parameters_from_context(m->a_stream->codecpar, m->a_ctx) < 0) {
			psxavenc_error_set(err, PSXAVENC_INTERNAL_ERROR, "conv_audio", -1, -1, 0, 0, "audio codecpar copy failed");
			return false;
		}
		m->a_stream->time_base = m->a_ctx->time_base;

		AVChannelLayout in_layout;
		av_channel_layout_default(&in_layout, m->src_ch);
		int sret = swr_alloc_set_opts2(&m->swr, &m->a_ctx->ch_layout, target_fmt, m->dst_sr,
		                               &in_layout, AV_SAMPLE_FMT_S16, m->src_sr, 0, NULL);
		av_channel_layout_uninit(&in_layout);
		if (sret < 0 || swr_init(m->swr) < 0) {
			psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_audio", -1, -1, 0, sret, "Failed to init swresample");
			return false;
		}

		m->a_fifo = av_audio_fifo_alloc(target_fmt, m->dst_ch, 4096);
		m->a_frame = av_frame_alloc();
		if (!m->a_fifo || !m->a_frame) {
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_audio", -1, -1, ENOMEM, 0, "OOM allocating audio FIFO");
			return false;
		}
	}

	if (!m->v_stream && !m->a_stream) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "conv_mux", -1, -1, 0, 0, "No output streams enabled");
		return false;
	}

	int hret = avformat_write_header(m->fmt, NULL);
	if (hret < 0) {
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "conv_mux", -1, -1, 0, hret, "Failed to write container header");
		return false;
	}
	m->header_written = true;
	return true;
}

static bool drain_codec(conv_mux_t *m, AVCodecContext *ctx, AVStream *stream, bool flush, psxavenc_error_t *err) {
	if (!ctx || !stream) return true;
	if (flush) {
		avcodec_send_frame(ctx, NULL);
	}
	AVPacket *pkt = av_packet_alloc();
	if (!pkt) return false;
	for (;;) {
		int r = avcodec_receive_packet(ctx, pkt);
		if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
			av_packet_free(&pkt);
			return true;
		}
		if (r < 0) {
			av_packet_free(&pkt);
			psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_encode", -1, -1, 0, r, "Encoder receive_packet failed");
			return false;
		}
		av_packet_rescale_ts(pkt, ctx->time_base, stream->time_base);
		pkt->stream_index = stream->index;
		int wret = av_interleaved_write_frame(m->fmt, pkt);
		av_packet_unref(pkt);
		if (wret < 0) {
			av_packet_free(&pkt);
			psxavenc_error_set(err, PSXAVENC_IO_ERROR, "conv_mux", -1, -1, 0, wret, "Muxer write_frame failed");
			return false;
		}
	}
}

static bool push_video_yuv420p(conv_mux_t *m, const uint8_t *y, const uint8_t *u, const uint8_t *v,
                               int y_str, int u_str, int v_str, psxavenc_error_t *err) {
	if (!m->v_ctx) return true;
	if (av_frame_make_writable(m->v_frame) < 0) return false;
	const uint8_t *src_data[3] = { y, u, v };
	int src_linesize[3] = { y_str, u_str, v_str };
	sws_scale(m->sws, src_data, src_linesize, 0, m->src_h, m->v_frame->data, m->v_frame->linesize);
	m->v_frame->pts = m->next_v_pts++;
	int r = avcodec_send_frame(m->v_ctx, m->v_frame);
	if (r < 0) {
		psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_video", m->v_frames_out, -1, 0, r, "Video send_frame failed");
		return false;
	}
	m->v_frames_out++;
	return drain_codec(m, m->v_ctx, m->v_stream, false, err);
}

static bool drain_audio_fifo(conv_mux_t *m, bool flush, psxavenc_error_t *err) {
	if (!m->a_ctx || !m->a_fifo) return true;
	int frame_size = (m->a_ctx->frame_size > 0) ? m->a_ctx->frame_size : 1024;
	while (av_audio_fifo_size(m->a_fifo) >= frame_size || (flush && av_audio_fifo_size(m->a_fifo) > 0)) {
		int take = av_audio_fifo_size(m->a_fifo);
		if (take > frame_size) take = frame_size;

		av_frame_unref(m->a_frame);
		m->a_frame->nb_samples = take;
		m->a_frame->format = m->a_ctx->sample_fmt;
		m->a_frame->sample_rate = m->a_ctx->sample_rate;
		av_channel_layout_copy(&m->a_frame->ch_layout, &m->a_ctx->ch_layout);
		if (av_frame_get_buffer(m->a_frame, 0) < 0) return false;
		if (av_audio_fifo_read(m->a_fifo, (void **)m->a_frame->data, take) < take) return false;

		m->a_frame->pts = m->next_a_pts;
		m->next_a_pts += take;
		int r = avcodec_send_frame(m->a_ctx, m->a_frame);
		if (r < 0) {
			psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "conv_audio", -1, -1, 0, r, "Audio send_frame failed");
			return false;
		}
		if (!drain_codec(m, m->a_ctx, m->a_stream, false, err)) return false;
	}
	return true;
}

static bool push_audio_s16(conv_mux_t *m, const int16_t *pcm, int frames, psxavenc_error_t *err) {
	if (!m->a_ctx || frames <= 0) return true;
	int out_max = swr_get_out_samples(m->swr, frames);
	if (out_max <= 0) return true;

	uint8_t **conv = NULL;
	int linesize = 0;
	if (av_samples_alloc_array_and_samples(&conv, &linesize, m->dst_ch, out_max, m->a_ctx->sample_fmt, 0) < 0) {
		psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_audio", -1, -1, ENOMEM, 0, "OOM allocating resampled buffer");
		return false;
	}
	const uint8_t *in_ptr = (const uint8_t *)pcm;
	int out_n = swr_convert(m->swr, conv, out_max, &in_ptr, frames);
	if (out_n > 0) {
		if (av_audio_fifo_write(m->a_fifo, (void **)conv, out_n) < out_n) {
			av_freep(&conv[0]);
			av_freep(&conv);
			psxavenc_error_set(err, PSXAVENC_OUT_OF_MEMORY, "conv_audio", -1, -1, ENOMEM, 0, "Audio FIFO write failed");
			return false;
		}
	}
	av_freep(&conv[0]);
	av_freep(&conv);
	m->a_samples_in += frames;
	return drain_audio_fifo(m, false, err);
}

static void close_mux_output(conv_mux_t *m, bool write_trailer, psxavenc_error_t *err) {
	if (write_trailer && m->header_written) {
		if (m->a_ctx) {
			drain_audio_fifo(m, true, err);
			drain_codec(m, m->a_ctx, m->a_stream, true, err);
		}
		if (m->v_ctx) {
			drain_codec(m, m->v_ctx, m->v_stream, true, err);
		}
		av_write_trailer(m->fmt);
	}
	if (m->v_frame) av_frame_free(&m->v_frame);
	if (m->a_frame) av_frame_free(&m->a_frame);
	if (m->sws) sws_freeContext(m->sws);
	if (m->swr) swr_free(&m->swr);
	if (m->a_fifo) av_audio_fifo_free(m->a_fifo);
	if (m->v_ctx) avcodec_free_context(&m->v_ctx);
	if (m->a_ctx) avcodec_free_context(&m->a_ctx);
	if (m->fmt) {
		m->fmt->pb = NULL;
		avformat_free_context(m->fmt);
	}
	psxavenc_avio_close_fd_write(&m->pb, &m->pb_ctx);
}

static void report_conv_progress(psxavenc_progress_cb cb, void *ud, int64_t pos, int64_t total,
                                 int64_t frames, int64_t sectors, double elapsed, const char *stage) {
	if (!cb) return;
	psxavenc_progress_t p;
	memset(&p, 0, sizeof(p));
	p.bytes_read = pos;
	p.frames_written = frames;
	p.sectors_written = sectors;
	p.elapsed_sec = elapsed;
	p.progress_percent = (total > 0) ? (int)((pos * 100) / total) : -1;
	if (p.progress_percent > 99) p.progress_percent = 99;
	snprintf(p.stage, sizeof(p.stage), "%s", stage);
	cb(&p, ud);
}

psxavenc_status_t psxavenc_convert_fd(int in_fd, int out_fd,
                                      const psxavenc_convert_options_t *opts,
                                      psxavenc_progress_cb on_progress,
                                      psxavenc_log_cb on_log,
                                      void *user_data,
                                      psxavenc_progress_t *out_stats,
                                      psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	psxavenc_reset_cancel();

	if (!opts || in_fd < 0 || out_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "convert", -1, -1, EINVAL, 0, "Invalid converter arguments");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	int dup_in = dup(in_fd);
	if (dup_in < 0) {
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "convert", -1, -1, errno, 0, "dup(in_fd) failed");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}

	struct stat st;
	if (fstat(dup_in, &st) != 0) {
		close(dup_in);
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "convert", -1, -1, errno, 0, "fstat() failed");
		return PSXAVENC_IO_ERROR;
	}
	int64_t file_size = (int64_t)st.st_size;

	psxavenc_psx_probe_t probe;
	memset(&probe, 0, sizeof(probe));
	int fmt = detect_psx_format(dup_in, file_size, &probe);
	if (opts->psx_format >= 0) fmt = opts->psx_format;
	if (fmt < 0) {
		close(dup_in);
		psxavenc_error_set(err, PSXAVENC_INPUT_UNSUPPORTED, "convert", -1, -1, 0, 0, "Unrecognized PSX input format");
		return PSXAVENC_INPUT_UNSUPPORTED;
	}

	bool audio_only_out = is_audio_only_container(opts->output_container);
	bool want_v = (opts->extract_mode != 2) && !audio_only_out &&
	              (fmt == FORMAT_STR || fmt == FORMAT_STRCD || fmt == FORMAT_STRV || fmt == FORMAT_SBS);
	bool want_a = (opts->extract_mode != 1) &&
	              (fmt == FORMAT_XA || fmt == FORMAT_XACD || fmt == FORMAT_ADP ||
	               fmt == FORMAT_SPU || fmt == FORMAT_VAG || fmt == FORMAT_SPUI || fmt == FORMAT_VAGI ||
	               ((fmt == FORMAT_STR || fmt == FORMAT_STRCD) && probe.has_audio));

	if (!want_v && !want_a) {
		close(dup_in);
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "convert", -1, -1, 0, 0,
		                   "Selected extraction mode has no matching stream in %s input", psxavenc_format_name(fmt));
		return PSXAVENC_INVALID_ARGUMENT;
	}

	double t0 = conv_monotonic_sec();
	conv_mux_t mux;
	memset(&mux, 0, sizeof(mux));
	bool ok = false;

	int src_w = (probe.width > 0) ? probe.width : (opts->fallback_width > 0 ? opts->fallback_width : 320);
	int src_h = (probe.height > 0) ? probe.height : (opts->fallback_height > 0 ? opts->fallback_height : 240);
	int src_sr = (probe.sample_rate > 0) ? probe.sample_rate : (opts->fallback_sample_rate > 0 ? opts->fallback_sample_rate : 44100);
	int src_ch = (probe.channels > 0) ? probe.channels : (fmt == FORMAT_SPUI ? (opts->fallback_channels > 0 ? opts->fallback_channels : 2) : 1);

	psxavenc_log_msg(0, on_log, user_data, "Converting %s -> %s (V:%s A:%s)",
	                 psxavenc_format_name(fmt), opts->output_container,
	                 want_v ? opts->video_codec : "off", want_a ? opts->audio_codec : "off");

	if (!open_mux_output(&mux, out_fd, opts, want_v, src_w, src_h, 15, 1, want_a, src_sr, src_ch, err)) {
		close_mux_output(&mux, false, NULL);
		close(dup_in);
		return err->code != PSXAVENC_OK ? err->code : PSXAVENC_ENCODE_ERROR;
	}

	if (fmt == FORMAT_ADP) {
		uint8_t hdr[54];
		lseek(dup_in, 0, SEEK_SET);
		if (read(dup_in, hdr, sizeof(hdr)) == 54) {
			uint32_t block_size = be32(hdr + 50);
			if (block_size == 0 || block_size > 8192) block_size = 2324;
			uint8_t *blk = malloc(block_size);
			int16_t pcm[4032 * 2];
			psxdec_xa_state_t xa_st;
			memset(&xa_st, 0, sizeof(xa_st));
			int bps = (probe.bits_per_sample == 8) ? 8 : 4;
			bool stereo = (src_ch == 2);
			int64_t pos = 54, sec = 0;
			ok = (blk != NULL);
			while (ok && !psxavenc_is_cancelled()) {
				ssize_t r = read(dup_in, blk, block_size);
				if (r < (ssize_t)block_size) break;
				int nf = psxdec_xa_decode_payload(&xa_st, blk + 20, (size_t)(block_size - 20), stereo, bps, pcm, 4032);
				ok = push_audio_s16(&mux, pcm, nf, err);
				pos += r; sec++;
				if ((sec % 16) == 0) report_conv_progress(on_progress, user_data, pos, file_size, 0, sec, conv_monotonic_sec() - t0, "converting");
			}
			free(blk);
		}
	} else if (fmt == FORMAT_SPU || fmt == FORMAT_VAG) {
		int64_t pos = 0;
		if (fmt == FORMAT_VAG) { lseek(dup_in, 0x30, SEEK_SET); pos = 0x30; }
		else { lseek(dup_in, 0, SEEK_SET); }
		uint8_t blk[16];
		int16_t pcm[28];
		psxdec_adpcm_state_t st_spu = { 0, 0 };
		int64_t blocks = 0;
		ok = true;
		while (ok && !psxavenc_is_cancelled()) {
			ssize_t r = read(dup_in, blk, 16);
			if (r < 16) break;
			uint8_t flags = 0;
			psxdec_spu_decode_block(&st_spu, blk, pcm, &flags);
			ok = push_audio_s16(&mux, pcm, 28, err);
			pos += 16; blocks++;
			if ((blocks % 128) == 0) report_conv_progress(on_progress, user_data, pos, file_size, blocks, blocks, conv_monotonic_sec() - t0, "converting");
			if (flags == PSX_AUDIO_SPU_LOOP_TRAP) break;
		}
	} else if (fmt == FORMAT_SPUI || fmt == FORMAT_VAGI) {
		int ilv = (probe.interleave > 0) ? probe.interleave : (opts->fallback_interleave > 0 ? opts->fallback_interleave : 2048);
		int ch = src_ch;
		int64_t header_skip = 0;
		if (fmt == FORMAT_VAGI) {
			header_skip = ((0x30 + 2047) & ~2047);
			if (header_skip > file_size) header_skip = 0x30;
		}
		lseek(dup_in, (off_t)header_skip, SEEK_SET);
		int chunk_size = ilv * ch;
		uint8_t *chunk = malloc((size_t)chunk_size);
		int blocks_per_ch = ilv / 16;
		int16_t *pcm = malloc((size_t)blocks_per_ch * 28 * (size_t)ch * sizeof(int16_t));
		psxdec_adpcm_state_t states[2] = { {0,0}, {0,0} };
		ok = (chunk && pcm);
		int64_t pos = header_skip, chunks = 0;
		while (ok && !psxavenc_is_cancelled()) {
			ssize_t r = read(dup_in, chunk, (size_t)chunk_size);
			if (r < chunk_size) break;
			bool end_trap = false;
			for (int b = 0; b < blocks_per_ch; b++) {
				for (int c = 0; c < ch && c < 2; c++) {
					int16_t tmp[28];
					uint8_t fl = 0;
					psxdec_spu_decode_block(&states[c], chunk + c * ilv + b * 16, tmp, &fl);
					for (int s = 0; s < 28; s++) pcm[(b * 28 + s) * ch + c] = tmp[s];
					if (fl == PSX_AUDIO_SPU_LOOP_TRAP) end_trap = true;
				}
			}
			ok = push_audio_s16(&mux, pcm, blocks_per_ch * 28, err);
			pos += chunk_size; chunks++;
			if ((chunks % 16) == 0) report_conv_progress(on_progress, user_data, pos, file_size, chunks, chunks, conv_monotonic_sec() - t0, "converting");
			if (end_trap) break;
		}
		free(chunk);
		free(pcm);
	} else if (fmt == FORMAT_SBS) {
		int align = opts->fallback_sbs_align > 0 ? opts->fallback_sbs_align : 65536;
		uint8_t *bs = malloc((size_t)align);
		size_t y_sz = (size_t)src_w * (size_t)src_h;
		uint8_t *y = malloc(y_sz);
		uint8_t *u = malloc(y_sz / 4);
		uint8_t *v = malloc(y_sz / 4);
		ok = (bs && y && u && v);
		lseek(dup_in, 0, SEEK_SET);
		int64_t pos = 0, frames = 0;
		char derr[128] = {0};
		while (ok && !psxavenc_is_cancelled()) {
			ssize_t r = read(dup_in, bs, (size_t)align);
			if (r < align) break;
			int bv = 0;
			if (psxdec_mdec_decode_bs_to_yuv420p(bs, (size_t)align, src_w, src_h, y, src_w, u, src_w / 2, v, src_w / 2, &bv, derr, sizeof(derr))) {
				ok = push_video_yuv420p(&mux, y, u, v, src_w, src_w / 2, src_w / 2, err);
			}
			pos += align; frames++;
			report_conv_progress(on_progress, user_data, pos, file_size, frames, frames, conv_monotonic_sec() - t0, "converting");
		}
		free(bs); free(y); free(u); free(v);
	} else {
		/* STR / STRCD / STRV / XA / XACD */
		int sector_size = (fmt == FORMAT_STRV) ? 2048 : ((fmt == FORMAT_XACD || fmt == FORMAT_STRCD) ? 2352 : 2336);
		bool has_sync = (sector_size == 2352);
		int str_offset = (sector_size == 2352) ? 24 : ((sector_size == 2336) ? 8 : 0);

		uint8_t sec[2352];
		int16_t pcm[4032 * 2];
		psxdec_xa_state_t xa_st;
		memset(&xa_st, 0, sizeof(xa_st));

		uint8_t *bs_acc = NULL;
		size_t bs_acc_cap = 0;
		int cur_chunk_count = 0;
		int cur_bytes_used = 0;
		int cur_w = src_w, cur_h = src_h;
		int cur_chunks_got = 0;

		size_t y_sz = (size_t)src_w * (size_t)src_h;
		uint8_t *y = calloc(1, y_sz);
		uint8_t *u = calloc(1, y_sz / 4);
		uint8_t *v = calloc(1, y_sz / 4);
		ok = (y && u && v);

		lseek(dup_in, 0, SEEK_SET);
		int64_t pos = 0, s_idx = 0, v_frames = 0;
		char derr[128] = {0};

		while (ok && !psxavenc_is_cancelled()) {
			ssize_t r = read(dup_in, sec, (size_t)sector_size);
			if (r < sector_size) break;
			pos += r; s_idx++;

			if (sector_size >= 2336) {
				const uint8_t *sub = has_sync ? (sec + 16) : sec;
				if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
					if (want_a && (opts->selected_xa_channel < 0 || (sub[1] & 0x1F) == opts->selected_xa_channel)) {
						bool stereo = (sub[3] & 1) != 0;
						int bps = (sub[3] & 16) ? 8 : 4;
						const uint8_t *payload = has_sync ? (sec + 24) : (sec + 8);
						int nf = psxdec_xa_decode_payload(&xa_st, payload, 2304, stereo, bps, pcm, 4032);
						ok = push_audio_s16(&mux, pcm, nf, err);
					}
					continue;
				}
			}

			if (want_v && (fmt == FORMAT_STR || fmt == FORMAT_STRCD || fmt == FORMAT_STRV)) {
				const uint8_t *sh = sec + str_offset;
				if (sh[0] == 0x60 && sh[1] == 0x01) {
					uint16_t type_id = le16(sh + 2);
					if (opts->selected_str_id >= 0 && type_id != (uint16_t)opts->selected_str_id)
						continue;
					uint16_t cidx = le16(sh + 4);
					uint16_t ccnt = le16(sh + 6);
					uint32_t bytes_used = le32(sh + 12);
					int fw = (int)le16(sh + 16);
					int fh = (int)le16(sh + 18);
					if (ccnt == 0 || ccnt > 256) continue;

					if (cidx == 0) {
						size_t need = (size_t)ccnt * 2016;
						if (need > bs_acc_cap) {
							uint8_t *nb = realloc(bs_acc, need);
							if (!nb) { ok = false; break; }
							bs_acc = nb; bs_acc_cap = need;
						}
						cur_chunk_count = ccnt;
						cur_bytes_used = (int)bytes_used;
						cur_w = fw > 0 ? fw : src_w;
						cur_h = fh > 0 ? fh : src_h;
						cur_chunks_got = 0;
					}
					if (bs_acc && cidx < cur_chunk_count) {
						memcpy(bs_acc + (size_t)cidx * 2016, sh + 32, 2016);
						cur_chunks_got++;
						if (cur_chunks_got >= cur_chunk_count && cur_w == src_w && cur_h == src_h) {
							size_t len = (cur_bytes_used > 0 && (size_t)cur_bytes_used <= (size_t)cur_chunk_count * 2016)
								? (size_t)cur_bytes_used
								: (size_t)cur_chunk_count * 2016;
							int bv = 0;
							if (psxdec_mdec_decode_bs_to_yuv420p(bs_acc, len, cur_w, cur_h, y, cur_w, u, cur_w / 2, v, cur_w / 2, &bv, derr, sizeof(derr))) {
								ok = push_video_yuv420p(&mux, y, u, v, cur_w, cur_w / 2, cur_w / 2, err);
								v_frames++;
							}
						}
					}
				}
			}

			if ((s_idx % 24) == 0) {
				report_conv_progress(on_progress, user_data, pos, file_size, v_frames, s_idx, conv_monotonic_sec() - t0, "converting");
			}
		}
		free(bs_acc);
		free(y); free(u); free(v);
	}

	bool cancelled = psxavenc_is_cancelled();
	int64_t bytes_out = mux.pb_ctx ? mux.pb_ctx->bytes_written : 0;
	close_mux_output(&mux, ok && !cancelled, err);
	close(dup_in);

	if (cancelled) {
		psxavenc_error_set(err, PSXAVENC_CANCELLED, "convert", mux.v_frames_out, -1, 0, 0, "Conversion cancelled");
		return PSXAVENC_CANCELLED;
	}
	if (!ok) {
		return err->code != PSXAVENC_OK ? err->code : PSXAVENC_ENCODE_ERROR;
	}

	psxavenc_progress_t done;
	memset(&done, 0, sizeof(done));
	done.bytes_read = file_size;
	done.bytes_written = bytes_out;
	done.frames_written = mux.v_frames_out;
	done.elapsed_sec = conv_monotonic_sec() - t0;
	done.progress_percent = 100;
	snprintf(done.stage, sizeof(done.stage), "done");
	if (on_progress) on_progress(&done, user_data);
	if (out_stats) *out_stats = done;
	return PSXAVENC_OK;
}
