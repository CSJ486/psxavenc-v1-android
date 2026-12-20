/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#include "common.h"
#include "libpsxav.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef PSXAVENC_UPSTREAM_COMMIT
#define PSXAVENC_UPSTREAM_COMMIT "510b11ba44725037ce0b8ab043819fab6b16a33c"
#endif

#ifndef PSXAVENC_ABI
#define PSXAVENC_ABI "host"
#endif

static pthread_mutex_t g_job_mutex = PTHREAD_MUTEX_INITIALIZER;
static _Atomic bool g_cancel_requested = false;

static int64_t monotonic_us_now(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return 0;
	}
	return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000L);
}

static int round_up_16(int v)
{
	if (v <= 0) {
		return 0;
	}
	return (v + 15) & ~15;
}

const char *psxavenc_status_name(psxavenc_status_t status)
{
	switch (status) {
	case PSXAVENC_OK: return "OK";
	case PSXAVENC_CANCELLED: return "CANCELLED";
	case PSXAVENC_BUSY: return "BUSY";
	case PSXAVENC_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
	case PSXAVENC_INPUT_OPEN_FAILED: return "INPUT_OPEN_FAILED";
	case PSXAVENC_INPUT_UNSUPPORTED: return "INPUT_UNSUPPORTED";
	case PSXAVENC_NO_STREAM: return "NO_STREAM";
	case PSXAVENC_MULTIPLE_STREAMS: return "MULTIPLE_STREAMS";
	case PSXAVENC_FRAME_TOO_LARGE: return "FRAME_TOO_LARGE";
	case PSXAVENC_IO_ERROR: return "IO_ERROR";
	case PSXAVENC_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
	case PSXAVENC_INTERNAL: return "INTERNAL";
	default: return "UNKNOWN";
	}
}

void psxavenc_cancel(void)
{
	atomic_store(&g_cancel_requested, true);
}

bool psxavenc_is_cancelled(void)
{
	return atomic_load(&g_cancel_requested);
}

void psxavenc_reset_cancel(void)
{
	atomic_store(&g_cancel_requested, false);
}

const char *psxavenc_build_info(void)
{
	static char info[2048];
	static pthread_once_t once = PTHREAD_ONCE_INIT;
	/* Note: static buffer initialized once under pthread_mutex or pthread_once */
	const char *ff_ver = av_version_info();
	const char *ff_lic = avcodec_license();
	const char *ff_cfg = avcodec_configuration();
#ifdef __clang_version__
	const char *compiler = "Clang " __clang_version__;
#elif defined(__VERSION__)
	const char *compiler = "GCC/CC " __VERSION__;
#else
	const char *compiler = "Unknown compiler";
#endif
	(void)once;
	snprintf(
		info,
		sizeof(info),
		"ABI: %s\n"
		"Upstream commit: %s\n"
		"FFmpeg version: %s\n"
		"FFmpeg license: %s\n"
		"Compiler: %s\n"
		"FFmpeg configuration: %s",
		PSXAVENC_ABI,
		PSXAVENC_UPSTREAM_COMMIT,
		ff_ver ? ff_ver : "unknown",
		ff_lic ? ff_lic : "unknown",
		compiler,
		ff_cfg ? ff_cfg : "unknown"
	);
	return info;
}

static void evaluate_format_support(psxavenc_probe_t *probe)
{
	int decoded_audio = 0;
	int decoded_video = 0;
	char first_bad_audio[64] = {0};
	char first_bad_video[64] = {0};

	for (int i = 0; i < probe->num_streams; i++) {
		const psxavenc_stream_info_t *s = &probe->streams[i];
		if (s->type == 1) {
			if (s->decoder_available) {
				decoded_audio++;
			} else if (first_bad_audio[0] == '\0') {
				snprintf(first_bad_audio, sizeof(first_bad_audio), "%s", s->codec_name);
			}
		} else if (s->type == 2) {
			if (s->decoder_available) {
				decoded_video++;
			} else if (first_bad_video[0] == '\0') {
				snprintf(first_bad_video, sizeof(first_bad_video), "%s", s->codec_name);
			}
		}
	}

	for (int fmt = 0; fmt < 9; fmt++) {
		bool is_str = (fmt == FORMAT_STR2 || fmt == FORMAT_STR2CD);
		bool is_sbs = (fmt == FORMAT_SBS2);
		bool audio_req = !is_str && !is_sbs;
		bool video_req = is_str || is_sbs;

		bool ok = true;
		char *reason = probe->format_reason[fmt];
		reason[0] = '\0';

		if (video_req) {
			if (probe->video_stream_count == 0) {
				ok = false;
				snprintf(reason, sizeof(probe->format_reason[fmt]), "Input file has no video track");
			} else if (decoded_video == 0 && first_bad_video[0] != '\0') {
				ok = false;
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Unsupported input video codec: %s", first_bad_video);
			} else if (probe->video_stream_count > 1) {
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Input has %d video tracks; select a specific video track or default single track will reject",
				         probe->video_stream_count);
			}
		}

		if (ok && audio_req) {
			if (probe->audio_stream_count == 0) {
				ok = false;
				snprintf(reason, sizeof(probe->format_reason[fmt]), "Input file has no audio track");
			} else if (decoded_audio == 0 && first_bad_audio[0] != '\0') {
				ok = false;
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Unsupported input audio codec: %s", first_bad_audio);
			} else if (probe->audio_stream_count > 1) {
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Input has %d audio tracks; select a specific audio track",
				         probe->audio_stream_count);
			}
		}

		if (ok && is_str && probe->audio_stream_count > 0) {
			if (decoded_audio == 0 && first_bad_audio[0] != '\0') {
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Warning: audio codec '%s' is not supported by built decoders", first_bad_audio);
			} else if (probe->audio_stream_count > 1) {
				snprintf(reason, sizeof(probe->format_reason[fmt]),
				         "Input has %d audio tracks; choose an audio stream index",
				         probe->audio_stream_count);
			}
		}

		if (ok && reason[0] == '\0') {
			if (is_str && probe->audio_stream_count == 0) {
				snprintf(reason, sizeof(probe->format_reason[fmt]), "Compatible (video-only input)");
			} else {
				snprintf(reason, sizeof(probe->format_reason[fmt]), "Compatible");
			}
		}

		probe->format_supported[fmt] = ok;
	}
}

psxavenc_status_t psxavenc_probe(int in_fd, const char *name_hint, psxavenc_probe_t *out, psxavenc_error_t *err)
{
	if (out == NULL || in_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "probe", -1, -1, 0, 0,
		                   "Invalid descriptor or output pointer passed to probe");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out, 0, sizeof(*out));
	out->duration_us = -1;

	AVFormatContext *fmt = NULL;
	psxavenc_avio_fd_ctx_t *avio_ctx = NULL;
	psxavenc_status_t st = psxavenc_avio_open_fd(in_fd, name_hint, &fmt, &avio_ctx, err);
	if (st != PSXAVENC_OK) {
		psxavenc_avio_close_fd(&fmt, &avio_ctx);
		return st;
	}

	if (fmt->iformat != NULL && fmt->iformat->name != NULL) {
		snprintf(out->container_name, sizeof(out->container_name), "%s", fmt->iformat->name);
	} else {
		snprintf(out->container_name, sizeof(out->container_name), "unknown");
	}

	if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
		out->duration_us = (int64_t)((double)fmt->duration * (1000000.0 / (double)AV_TIME_BASE));
	}

	unsigned int total = fmt->nb_streams;
	unsigned int limit = total > PSXAVENC_MAX_STREAMS ? PSXAVENC_MAX_STREAMS : total;
	out->num_streams = (int)limit;

	for (unsigned int i = 0; i < total; i++) {
		AVStream *stream = fmt->streams[i];
		enum AVMediaType mt = stream->codecpar->codec_type;
		int mapped_type = 0;
		if (mt == AVMEDIA_TYPE_AUDIO) {
			mapped_type = 1;
			out->audio_stream_count++;
		} else if (mt == AVMEDIA_TYPE_VIDEO) {
			mapped_type = 2;
			out->video_stream_count++;
		}

		if (i < limit) {
			psxavenc_stream_info_t *dst = &out->streams[i];
			memset(dst, 0, sizeof(*dst));
			dst->index = (int)i;
			dst->type = mapped_type;
			const char *cname = avcodec_get_name(stream->codecpar->codec_id);
			snprintf(dst->codec_name, sizeof(dst->codec_name), "%s", cname ? cname : "unknown");
			dst->decoder_available = (avcodec_find_decoder(stream->codecpar->codec_id) != NULL);
			dst->width = stream->codecpar->width;
			dst->height = stream->codecpar->height;

			AVRational fr = av_guess_frame_rate(fmt, stream, NULL);
			dst->fps_num = fr.num;
			dst->fps_den = fr.den;
			dst->sample_rate = stream->codecpar->sample_rate;
			dst->channels = stream->codecpar->ch_layout.nb_channels;
			if (stream->duration != AV_NOPTS_VALUE && stream->time_base.den > 0) {
				dst->duration_us = av_rescale_q(stream->duration, stream->time_base, (AVRational){1, 1000000});
			} else {
				dst->duration_us = -1;
			}
			dst->nb_frames = stream->nb_frames;
		}
	}

	evaluate_format_support(out);
	psxavenc_avio_close_fd(&fmt, &avio_ctx);
	return PSXAVENC_OK;
}

psxavenc_status_t psxavenc_run(
	const psxavenc_options_t *opt,
	int in_fd,
	const char *name_hint,
	int out_fd,
	const psxavenc_hooks_t *hooks,
	psxavenc_result_t *out,
	psxavenc_error_t *err)
{
	if (opt == NULL || in_fd < 0 || out_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "run", -1, -1, 0, 0,
		                   "Invalid options or file descriptors");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (pthread_mutex_trylock(&g_job_mutex) != 0) {
		psxavenc_error_set(err, PSXAVENC_BUSY, "lock", -1, -1, 0, 0,
		                   "Another encoding job is already running");
		return PSXAVENC_BUSY;
	}

	psxavenc_status_t final_status = PSXAVENC_OK;
	FILE *output = NULL;
	settings_t settings;
	memset(&settings, 0, sizeof(settings));

	psxavenc_reset_cancel();
	psxavenc_log_install(hooks ? hooks->on_log : NULL, hooks ? hooks->user_data : NULL, opt->quiet);

	psxavenc_plan_t plan;
	final_status = psxavenc_validate(opt, NULL, &plan, err);
	if (final_status != PSXAVENC_OK) {
		goto cleanup;
	}

	settings.quiet = opt->quiet;
	settings.show_progress = false;
	settings.cli_mode = false;
	settings.input_fd = in_fd;
	settings.name_hint = name_hint;
	settings.hooks = hooks;
	settings.err = err;
	settings.abort_status = PSXAVENC_OK;

	settings.format = opt->format;
	settings.file_number = opt->file_number;
	settings.channel_number = opt->channel_number;
	settings.cd_speed = opt->cd_speed;
	settings.channels = plan.effective_channels > 0 ? plan.effective_channels : opt->channels;
	settings.frequency = opt->frequency;
	settings.bits_per_sample = opt->bits_per_sample;
	settings.interleave = plan.rounded_interleave;
	settings.alignment = opt->alignment;
	settings.loop = opt->loop;

	settings.video_width = round_up_16(opt->video_width);
	settings.video_height = round_up_16(opt->video_height);
	settings.video_fps_num = opt->video_fps_num;
	settings.video_fps_den = opt->video_fps_den;
	settings.ignore_aspect_ratio = opt->ignore_aspect_ratio;
	settings.time_proportional_audio = opt->time_proportional_audio;
	settings.audio_stream_selection = opt->audio_stream_index;
	settings.video_stream_selection = opt->video_stream_index;
	settings.decoded_queue_cap_bytes = opt->decoded_queue_cap_bytes > 0
		? opt->decoded_queue_cap_bytes
		: (size_t)PSXAVENC_DEFAULT_QUEUE_CAP_BYTES;

	char swr_opts[256];
	char sws_opts[256];
	snprintf(swr_opts, sizeof(swr_opts), "%s", opt->swresample_options);
	snprintf(sws_opts, sizeof(sws_opts), "%s", opt->swscale_options);
	settings.swresample_options = swr_opts[0] ? swr_opts : NULL;
	settings.swscale_options = sws_opts[0] ? sws_opts : NULL;

	settings.start_monotonic_us = monotonic_us_now();
	settings.last_audio_sector_offset = -1;
	settings.has_last_audio_sector = false;
	settings.container_duration_us = -1;
	settings.container_frame_count = -1;

	psxavenc_emit_progress(&settings, PSXAVENC_STAGE_PROBING, true);

	bool has_audio = (settings.format != FORMAT_SBS2);
	bool has_video = (settings.format == FORMAT_STR2) ||
	                 (settings.format == FORMAT_STR2CD) ||
	                 (settings.format == FORMAT_SBS2);

	if (!open_av_data(name_hint ? name_hint : "input", &settings, has_audio, has_video, !has_video, has_video)) {
		final_status = (settings.abort_status != PSXAVENC_OK) ? settings.abort_status : PSXAVENC_INPUT_OPEN_FAILED;
		goto cleanup;
	}

	int dup_out_fd = dup(out_fd);
	if (dup_out_fd < 0) {
		int e = errno ? errno : EBADF;
		final_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "open_output", -1, -1, e, 0,
		                   "dup(out_fd) failed (%s)", strerror(e));
		goto cleanup;
	}
	output = fdopen(dup_out_fd, "w+b");
	if (output == NULL) {
		int e = errno ? errno : EIO;
		close(dup_out_fd);
		final_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "open_output", -1, -1, e, 0,
		                   "fdopen(out_fd) failed (%s)", strerror(e));
		goto cleanup;
	}

	psxavenc_emit_progress(&settings, PSXAVENC_STAGE_ENCODING, true);

	switch (settings.format) {
	case FORMAT_XA:
	case FORMAT_XACD:
		encode_file_xa(&settings, output);
		break;
	case FORMAT_SPU:
	case FORMAT_VAG:
		encode_file_spu(&settings, output);
		break;
	case FORMAT_SPUI:
	case FORMAT_VAGI:
		encode_file_spu_interleaved(&settings, output);
		break;
	case FORMAT_STR2:
	case FORMAT_STR2CD:
		encode_file_str(&settings, output);
		break;
	case FORMAT_SBS2:
		encode_file_sbs(&settings, output);
		break;
	default:
		settings.abort_status = PSXAVENC_INVALID_ARGUMENT;
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "dispatch", -1, -1, 0, 0, "Invalid format");
		break;
	}

	if (settings.abort_status != PSXAVENC_OK) {
		final_status = settings.abort_status;
		goto cleanup;
	}

	if (fflush(output) != 0) {
		int e = errno ? errno : EIO;
		final_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "fflush", -1, -1, e, 0,
		                   "fflush() failed (%s)", strerror(e));
		goto cleanup;
	}

	if (fsync(fileno(output)) != 0) {
		int e = errno ? errno : EIO;
		if (e != EINVAL && e != EROFS) {
			final_status = PSXAVENC_IO_ERROR;
			psxavenc_error_set(err, PSXAVENC_IO_ERROR, "fsync", -1, -1, e, 0,
			                   "fsync() failed (%s)", strerror(e));
			goto cleanup;
		}
	}

	if (fclose(output) != 0) {
		int e = errno ? errno : EIO;
		output = NULL;
		final_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "fclose", -1, -1, e, 0,
		                   "fclose() failed (%s)", strerror(e));
		goto cleanup;
	}
	output = NULL;

	/* ANDROID-PORT: Enforce N24 frame accounting invariant on video formats [N24] */
	if (has_video) {
		int expected = settings.frames_decoded - settings.frames_dropped + settings.frames_duplicated;
		if (expected != settings.frames_encoded) {
			final_status = PSXAVENC_INTERNAL;
			psxavenc_error_set(err, PSXAVENC_INTERNAL, "frame_accounting",
			                   settings.frames_encoded, -1, 0, 0,
			                   "Frame accounting mismatch: decoded(%d) - dropped(%d) + duplicated(%d) = %d != encoded(%d)",
			                   settings.frames_decoded, settings.frames_dropped,
			                   settings.frames_duplicated, expected, settings.frames_encoded);
			goto cleanup;
		}
	}

	if (out != NULL) {
		memset(out, 0, sizeof(*out));
		out->final_width = settings.video_width;
		out->final_height = settings.video_height;
		out->frames_decoded = settings.frames_decoded;
		out->frames_dropped = settings.frames_dropped;
		out->frames_duplicated = settings.frames_duplicated;
		out->frames_encoded = settings.frames_encoded;
		out->container_frame_count = settings.container_frame_count;
		out->sectors_written = settings.sectors_written;
		out->audio_sectors_written = settings.audio_sectors_written;
		out->video_sectors_written = settings.video_sectors_written;
		out->bytes_written = settings.bytes_written;
		out->avg_quant_scale = settings.state_vid.frame_index > 0
			? (double)settings.state_vid.quant_scale_sum / (double)settings.state_vid.frame_index
			: 0.0;
		out->elapsed_us = monotonic_us_now() - settings.start_monotonic_us;
	}

cleanup:
	if (output != NULL) {
		fclose(output);
		output = NULL;
	}
	close_av_data(&settings);
	psxavenc_log_uninstall();
	pthread_mutex_unlock(&g_job_mutex);
	return final_status;
}
