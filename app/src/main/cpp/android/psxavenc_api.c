#include "psxavenc_api.h"
#include "psxavenc_avio.h"
#include "psxavenc_log.h"
#include "args.h"
#include "decoding.h"
#include "filefmt.h"
#include "libpsxav.h"

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/version.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct {
	psxavenc_progress_cb on_progress;
	psxavenc_log_cb on_log;
	void *user_data;
	double duration_sec;
	time_t start_time;
	psxavenc_progress_t last_progress;
} run_bridge_t;

static double monotonic_sec(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
	}
	return (double)time(NULL);
}

static bool bridge_is_cancelled(void *ud) {
	(void)ud;
	return psxavenc_is_cancelled();
}

static void bridge_on_log(int level, const char *msg, void *ud) {
	run_bridge_t *b = (run_bridge_t *)ud;
	if (b && b->on_log) {
		b->on_log(level, msg, b->user_data);
	}
}

static void bridge_on_progress(int64_t current_units, int64_t sectors_or_blocks,
                               double media_sec, double avg_qscale, void *ud) {
	run_bridge_t *b = (run_bridge_t *)ud;
	if (!b) return;
	b->last_progress.frames_written = current_units;
	b->last_progress.sectors_written = sectors_or_blocks;
	b->last_progress.media_sec = media_sec;
	b->last_progress.avg_qscale = avg_qscale;
	b->last_progress.total_duration_sec = b->duration_sec;
	if (b->duration_sec > 0.05) {
		int pct = (int)((media_sec / b->duration_sec) * 100.0);
		if (pct < 0) pct = 0;
		if (pct > 99) pct = 99;
		b->last_progress.progress_percent = pct;
	} else {
		b->last_progress.progress_percent = -1;
	}
	snprintf(b->last_progress.stage, sizeof(b->last_progress.stage), "encoding");
	if (b->on_progress) {
		b->on_progress(&b->last_progress, b->user_data);
	}
}

static void copy_opts_to_args(const psxavenc_options_t *opts, args_t *args) {
	memset(args, 0, sizeof(*args));
	args->flags = opts->flags;
	args->format = (format_t)opts->format;
	args->input_file = NULL;
	args->output_file = opts->output_name[0] ? opts->output_name : NULL;
	args->swresample_options = opts->swresample_options[0] ? opts->swresample_options : NULL;
	args->swscale_options = opts->swscale_options[0] ? opts->swscale_options : NULL;
	args->audio_frequency = opts->audio_frequency;
	args->audio_channels = opts->audio_channels;
	args->audio_bit_depth = opts->audio_bit_depth;
	args->audio_xa_file = opts->xa_file;
	args->audio_xa_channel = opts->xa_channel;
	args->audio_interleave = opts->audio_interleave;
	args->audio_loop_point = opts->audio_loop_ms;
	args->video_codec = (bs_codec_t)opts->bs_codec;
	args->video_width = opts->video_width;
	args->video_height = opts->video_height;
	args->str_fps_num = opts->fps_num;
	args->str_fps_den = opts->fps_den;
	args->str_cd_speed = opts->cd_speed;
	args->str_video_id = opts->str_video_id;
	args->str_audio_id = opts->str_audio_id;
	args->alignment = opts->alignment > 0 ? opts->alignment : 16;
}

psxavenc_status_t psxavenc_probe_fd(int in_fd, const char *name_hint, psxavenc_probe_t *out_probe,
                                    psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	if (!out_probe || in_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "probe", -1, -1, EINVAL, 0, "Invalid probe arguments");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out_probe, 0, sizeof(*out_probe));
	out_probe->video_stream_index = -1;
	out_probe->audio_stream_index = -1;
	out_probe->loop_point_ms = -1;

	AVFormatContext *fmt = NULL;
	psxavenc_avio_fd_ctx_t *avio_ctx = NULL;
	psxavenc_status_t st = psxavenc_avio_open_fd(in_fd, name_hint, &fmt, &avio_ctx, err);
	if (st != PSXAVENC_OK) {
		return st;
	}

	if (fmt->iformat && fmt->iformat->name) {
		snprintf(out_probe->container, sizeof(out_probe->container), "%s", fmt->iformat->name);
	}
	if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
		out_probe->duration_sec = (double)fmt->duration / (double)AV_TIME_BASE;
	}
	out_probe->bit_rate = fmt->bit_rate;
	out_probe->stream_count = (int)fmt->nb_streams;

	for (unsigned int i = 0; i < fmt->nb_streams; i++) {
		AVStream *s = fmt->streams[i];
		AVCodecParameters *cp = s->codecpar;
		if (cp->codec_type == AVMEDIA_TYPE_VIDEO && !out_probe->has_video) {
			out_probe->has_video = 1;
			out_probe->video_stream_index = (int)i;
			out_probe->width = cp->width;
			out_probe->height = cp->height;
			const char *cname = avcodec_get_name(cp->codec_id);
			snprintf(out_probe->video_codec, sizeof(out_probe->video_codec), "%s", cname ? cname : "unknown");
			AVRational r = s->avg_frame_rate;
			if (r.num <= 0 || r.den <= 0) r = s->r_frame_rate;
			out_probe->fps_num = r.num > 0 ? r.num : 0;
			out_probe->fps_den = r.den > 0 ? r.den : 1;
		} else if (cp->codec_type == AVMEDIA_TYPE_AUDIO && !out_probe->has_audio) {
			out_probe->has_audio = 1;
			out_probe->audio_stream_index = (int)i;
			const char *cname = avcodec_get_name(cp->codec_id);
			snprintf(out_probe->audio_codec, sizeof(out_probe->audio_codec), "%s", cname ? cname : "unknown");
			out_probe->sample_rate = cp->sample_rate;
			out_probe->channels = cp->ch_layout.nb_channels;
			out_probe->audio_bit_rate = cp->bit_rate;
		}
	}

	AVDictionaryEntry *loop_tag = av_dict_get(fmt->metadata, "loop_start", NULL, 0);
	if (loop_tag && loop_tag->value) {
		out_probe->loop_point_ms = (int)((strtoll(loop_tag->value, NULL, 10) * 1000) / AV_TIME_BASE);
	}

	psxavenc_avio_close_fd(&fmt, &avio_ctx);
	return PSXAVENC_OK;
}

psxavenc_status_t psxavenc_run_fd(int in_fd, int out_fd, const char *name_hint,
                                  const psxavenc_options_t *opts,
                                  psxavenc_progress_cb on_progress,
                                  psxavenc_log_cb on_log,
                                  void *user_data,
                                  psxavenc_progress_t *out_stats,
                                  psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	psxavenc_reset_cancel();

	if (!opts || in_fd < 0 || out_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "run", -1, -1, EINVAL, 0, "Invalid encode arguments");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (opts->format == FORMAT_STRSPU) {
		psxavenc_error_set(err, PSXAVENC_UNSUPPORTED_FEATURE, "run", -1, -1, 0, 0,
		                   "STRSPU is not implemented in upstream John-Spier/psxavenc-adp");
		return PSXAVENC_UNSUPPORTED_FEATURE;
	}

	psxavenc_plan_t plan;
	psxavenc_status_t pst = psxavenc_compute_plan(opts, 1, 1, &plan, err);
	if (pst != PSXAVENC_OK) {
		return pst;
	}

	double t0 = monotonic_sec();

	int dup_in = dup(in_fd);
	if (dup_in < 0) {
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "open_in", -1, -1, errno, 0, "dup(in_fd) failed");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}
	int dup_out = dup(out_fd);
	if (dup_out < 0) {
		int e = errno;
		close(dup_in);
		psxavenc_error_set(err, PSXAVENC_OUTPUT_OPEN_FAILED, "open_out", -1, -1, e, 0, "dup(out_fd) failed");
		return PSXAVENC_OUTPUT_OPEN_FAILED;
	}

	// Open read-only AVIO context via custom fd wrapper
	AVFormatContext *probe_fmt = NULL;
	psxavenc_avio_fd_ctx_t *avio_ctx = NULL;
	pst = psxavenc_avio_open_fd(dup_in, name_hint, &probe_fmt, &avio_ctx, err);
	close(dup_in);
	if (pst != PSXAVENC_OK) {
		close(dup_out);
		return pst;
	}

	// Extract custom AVIOContext to hand into psxavenc-adp decoder_t cleanly.
	AVIOContext *custom_pb = probe_fmt->pb;
	double duration_sec = (probe_fmt->duration != AV_NOPTS_VALUE && probe_fmt->duration > 0)
		? (double)probe_fmt->duration / (double)AV_TIME_BASE
		: 0.0;
	probe_fmt->pb = NULL;
	avformat_close_input(&probe_fmt);
	if (avio_seek(custom_pb, 0, SEEK_SET) < 0) {
		av_freep(&custom_pb->buffer);
		avio_context_free(&custom_pb);
		if (avio_ctx) {
			if (avio_ctx->dup_fd >= 0) close(avio_ctx->dup_fd);
			free(avio_ctx);
		}
		close(dup_out);
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "seek", -1, -1, 0, 0, "Failed to rewind custom input stream");
		return PSXAVENC_IO_ERROR;
	}

	if (ftruncate(dup_out, 0) < 0) {
		// Non-fatal
	}
	lseek(dup_out, 0, SEEK_SET);
	FILE *out_fp = fdopen(dup_out, "wb+");
	if (!out_fp) {
		int e = errno;
		close(dup_out);
		av_freep(&custom_pb->buffer);
		avio_context_free(&custom_pb);
		if (avio_ctx) {
			if (avio_ctx->dup_fd >= 0) close(avio_ctx->dup_fd);
			free(avio_ctx);
		}
		psxavenc_error_set(err, PSXAVENC_OUTPUT_OPEN_FAILED, "fdopen", -1, -1, e, 0, "fdopen(out_fd) failed");
		return PSXAVENC_OUTPUT_OPEN_FAILED;
	}

	args_t args;
	copy_opts_to_args(opts, &args);

	int dec_flags = 0;
	switch (args.format) {
		case FORMAT_XA:
		case FORMAT_XACD:
		case FORMAT_ADP:
		case FORMAT_SPU:
		case FORMAT_VAG:
		case FORMAT_SPUI:
		case FORMAT_VAGI:
			dec_flags = DECODER_USE_AUDIO | DECODER_AUDIO_REQUIRED;
			break;
		case FORMAT_STR:
		case FORMAT_STRCD:
			dec_flags = DECODER_USE_VIDEO | DECODER_VIDEO_REQUIRED | DECODER_USE_AUDIO;
			break;
		case FORMAT_STRV:
		case FORMAT_SBS:
			dec_flags = DECODER_USE_VIDEO | DECODER_VIDEO_REQUIRED;
			break;
		default:
			break;
	}

	run_bridge_t bridge;
	memset(&bridge, 0, sizeof(bridge));
	bridge.on_progress = on_progress;
	bridge.on_log = on_log;
	bridge.user_data = user_data;
	bridge.duration_sec = duration_sec;

	char dec_err[512] = {0};
	decoder_open_opts_t dopts;
	memset(&dopts, 0, sizeof(dopts));
	dopts.custom_pb = custom_pb;
	dopts.preferred_audio_stream = opts->preferred_audio_stream;
	dopts.preferred_video_stream = opts->preferred_video_stream;
	dopts.is_cancelled = bridge_is_cancelled;
	dopts.on_log = bridge_on_log;
	dopts.user_data = &bridge;
	dopts.error_buf = dec_err;
	dopts.error_buf_size = sizeof(dec_err);

	decoder_t decoder;
	if (!open_av_data_ext(&decoder, &args, dec_flags, &dopts)) {
		fclose(out_fp);
		av_freep(&custom_pb->buffer);
		avio_context_free(&custom_pb);
		if (avio_ctx) {
			if (avio_ctx->dup_fd >= 0) close(avio_ctx->dup_fd);
			free(avio_ctx);
		}
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "decode_open", -1, -1, 0, 0,
		                   "%s", dec_err[0] ? dec_err : "Failed to open decoder");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}

	if (!(args.flags & FLAG_OVERRIDE_LOOP_POINT) &&
	    (args.format == FORMAT_SPU || args.format == FORMAT_VAG || args.format == FORMAT_SPUI || args.format == FORMAT_VAGI)) {
		int detected = get_av_loop_point(&decoder, &args);
		if (detected >= 0) {
			args.audio_loop_point = detected;
		}
	}

	encode_hooks_t hooks;
	memset(&hooks, 0, sizeof(hooks));
	hooks.is_cancelled = bridge_is_cancelled;
	hooks.on_progress = bridge_on_progress;
	hooks.user_data = &bridge;
	hooks.output_name = opts->output_name[0] ? opts->output_name : "output";
	char enc_err[512] = {0};
	hooks.error_buf = enc_err;
	hooks.error_buf_size = sizeof(enc_err);

	psxavenc_log_msg(0, on_log, user_data, "Encoding %s (%s)", psxavenc_format_name(args.format), plan.equivalent_cmdline);

	bool ok = false;
	switch (args.format) {
		case FORMAT_XA:
		case FORMAT_XACD:
			ok = encode_file_xa_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_ADP:
			ok = encode_file_adp_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_SPU:
		case FORMAT_VAG:
			ok = encode_file_spu_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_SPUI:
		case FORMAT_VAGI:
			ok = encode_file_spui_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_STR:
		case FORMAT_STRCD:
			ok = encode_file_str_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_STRV:
			ok = encode_file_strv_ext(&args, &decoder, out_fp, &hooks);
			break;
		case FORMAT_SBS:
			ok = encode_file_sbs_ext(&args, &decoder, out_fp, &hooks);
			break;
		default:
			ok = false;
			snprintf(enc_err, sizeof(enc_err), "Unsupported format: %d", (int)args.format);
			break;
	}

	int flush_rc = fflush(out_fp);
	long out_bytes = 0;
	if (fseek(out_fp, 0, SEEK_END) == 0) {
		out_bytes = ftell(out_fp);
	}
	fclose(out_fp);
	close_av_data(&decoder);

	av_freep(&custom_pb->buffer);
	avio_context_free(&custom_pb);
	if (avio_ctx) {
		if (avio_ctx->dup_fd >= 0) close(avio_ctx->dup_fd);
		free(avio_ctx);
	}

	if (hooks.cancelled || psxavenc_is_cancelled()) {
		psxavenc_error_set(err, PSXAVENC_CANCELLED, "encode", hooks.frames_or_blocks_written, hooks.sectors_written, 0, 0,
		                   "Encoding cancelled by user");
		return PSXAVENC_CANCELLED;
	}
	if (!ok || flush_rc != 0) {
		psxavenc_error_set(err, PSXAVENC_ENCODE_ERROR, "encode", hooks.frames_or_blocks_written, hooks.sectors_written,
		                   (flush_rc != 0) ? errno : 0, 0,
		                   "%s", enc_err[0] ? enc_err : "Encoding failed");
		return PSXAVENC_ENCODE_ERROR;
	}

	psxavenc_progress_t final_stats;
	memset(&final_stats, 0, sizeof(final_stats));
	final_stats.bytes_written = out_bytes > 0 ? out_bytes : 0;
	final_stats.frames_written = hooks.frames_or_blocks_written;
	final_stats.sectors_written = hooks.sectors_written;
	final_stats.avg_qscale = hooks.avg_qscale;
	final_stats.elapsed_sec = monotonic_sec() - t0;
	final_stats.media_sec = bridge.last_progress.media_sec;
	final_stats.total_duration_sec = duration_sec;
	final_stats.progress_percent = 100;
	snprintf(final_stats.stage, sizeof(final_stats.stage), "done");

	if (on_progress) on_progress(&final_stats, user_data);
	if (out_stats) *out_stats = final_stats;
	return PSXAVENC_OK;
}

static bool has_encoder(const char *name) {
	return avcodec_find_encoder_by_name(name) != NULL;
}

static bool has_muxer(const char *name) {
	return av_guess_format(name, NULL, NULL) != NULL;
}

void psxavenc_get_build_info_json(char *out_buf, size_t out_size) {
	if (!out_buf || out_size == 0) return;
	snprintf(out_buf, out_size,
	         "{"
	         "\"upstreamRepo\":\"John-Spier/psxavenc-adp\","
	         "\"upstreamCommit\":\"%s\","
	         "\"upstreamTag\":\"0.3.2\","
	         "\"abi\":\"%s\","
	         "\"ffmpegVersion\":\"%s\","
	         "\"libavformat\":\"%u.%u.%u\","
	         "\"libavcodec\":\"%u.%u.%u\","
	         "\"libavutil\":\"%u.%u.%u\","
	         "\"libswresample\":\"%u.%u.%u\","
	         "\"libswscale\":\"%u.%u.%u\","
	         "\"strspuSupported\":false,"
	         "\"adpSupported\":true,"
	         "\"strvSupported\":true,"
	         "\"bsCodecs\":[\"v2\",\"v3\",\"v3dc\"],"
	         "\"license\":\"zlib (psxavenc-adp) + LGPLv2.1+ (FFmpeg 8.0.1)\""
	         "}",
	         PSXAVENC_UPSTREAM_COMMIT,
	         PSXAVENC_ABI,
	         av_version_info(),
	         AV_VERSION_MAJOR(avformat_version()), AV_VERSION_MINOR(avformat_version()), AV_VERSION_MICRO(avformat_version()),
	         AV_VERSION_MAJOR(avcodec_version()), AV_VERSION_MINOR(avcodec_version()), AV_VERSION_MICRO(avcodec_version()),
	         AV_VERSION_MAJOR(avutil_version()), AV_VERSION_MINOR(avutil_version()), AV_VERSION_MICRO(avutil_version()),
	         AV_VERSION_MAJOR(swresample_version()), AV_VERSION_MINOR(swresample_version()), AV_VERSION_MICRO(swresample_version()),
	         AV_VERSION_MAJOR(swscale_version()), AV_VERSION_MINOR(swscale_version()), AV_VERSION_MICRO(swscale_version()));
}

void psxavenc_get_converter_caps_json(char *out_buf, size_t out_size) {
	if (!out_buf || out_size == 0) return;
	snprintf(out_buf, out_size,
	         "{"
	         "\"videoEncoders\":{"
	         "\"mpeg4\":%s,"
	         "\"mjpeg\":%s,"
	         "\"mpeg1video\":%s,"
	         "\"mpeg2video\":%s,"
	         "\"ffv1\":%s,"
	         "\"rawvideo\":%s,"
	         "\"png\":%s,"
	         "\"libx264\":%s,"
	         "\"libvpx\":%s,"
	         "\"libvpx-vp9\":%s"
	         "},"
	         "\"audioEncoders\":{"
	         "\"aac\":%s,"
	         "\"flac\":%s,"
	         "\"opus\":%s,"
	         "\"vorbis\":%s,"
	         "\"alac\":%s,"
	         "\"mp2\":%s,"
	         "\"pcm_s16le\":%s,"
	         "\"pcm_s16be\":%s,"
	         "\"libmp3lame\":%s,"
	         "\"libopus\":%s"
	         "},"
	         "\"muxers\":{"
	         "\"mp4\":%s,"
	         "\"matroska\":%s,"
	         "\"mov\":%s,"
	         "\"avi\":%s,"
	         "\"webm\":%s,"
	         "\"mpegts\":%s,"
	         "\"wav\":%s,"
	         "\"flac\":%s,"
	         "\"mp3\":%s,"
	         "\"adts\":%s,"
	         "\"ipod\":%s,"
	         "\"ogg\":%s,"
	         "\"opus\":%s,"
	         "\"aiff\":%s"
	         "}"
	         "}",
	         has_encoder("mpeg4") ? "true" : "false",
	         has_encoder("mjpeg") ? "true" : "false",
	         has_encoder("mpeg1video") ? "true" : "false",
	         has_encoder("mpeg2video") ? "true" : "false",
	         has_encoder("ffv1") ? "true" : "false",
	         has_encoder("rawvideo") ? "true" : "false",
	         has_encoder("png") ? "true" : "false",
	         has_encoder("libx264") ? "true" : "false",
	         has_encoder("libvpx") ? "true" : "false",
	         has_encoder("libvpx-vp9") ? "true" : "false",
	         has_encoder("aac") ? "true" : "false",
	         has_encoder("flac") ? "true" : "false",
	         has_encoder("opus") ? "true" : "false",
	         has_encoder("vorbis") ? "true" : "false",
	         has_encoder("alac") ? "true" : "false",
	         has_encoder("mp2") ? "true" : "false",
	         has_encoder("pcm_s16le") ? "true" : "false",
	         has_encoder("pcm_s16be") ? "true" : "false",
	         has_encoder("libmp3lame") ? "true" : "false",
	         has_encoder("libopus") ? "true" : "false",
	         has_muxer("mp4") ? "true" : "false",
	         has_muxer("matroska") ? "true" : "false",
	         has_muxer("mov") ? "true" : "false",
	         has_muxer("avi") ? "true" : "false",
	         has_muxer("webm") ? "true" : "false",
	         has_muxer("mpegts") ? "true" : "false",
	         has_muxer("wav") ? "true" : "false",
	         has_muxer("flac") ? "true" : "false",
	         has_muxer("mp3") ? "true" : "false",
	         has_muxer("adts") ? "true" : "false",
	         has_muxer("ipod") ? "true" : "false",
	         has_muxer("ogg") ? "true" : "false",
	         has_muxer("opus") ? "true" : "false",
	         has_muxer("aiff") ? "true" : "false");
}
