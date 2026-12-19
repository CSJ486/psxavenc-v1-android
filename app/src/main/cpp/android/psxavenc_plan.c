/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#include "psxavenc_api.h"
#include "psxavenc_log.h"
#include "libpsxav.h"

#include <stdio.h>
#include <string.h>

static const char *k_format_names[9] = {
	"xa", "xacd",
	"spu", "spui",
	"vag", "vagi",
	"str2", "str2cd",
	"sbs2"
};

static int round_up_16(int v)
{
	if (v <= 0) {
		return 0;
	}
	return (v + 15) & ~15;
}

static void append_shell_quoted(char *dst, size_t dst_cap, const char *arg)
{
	if (dst == NULL || dst_cap == 0 || arg == NULL) {
		return;
	}
	size_t len = strlen(dst);
	if (len + 2 >= dst_cap) {
		return;
	}
	if (len > 0) {
		dst[len++] = ' ';
		dst[len] = '\0';
	}

	bool needs_quote = (arg[0] == '\0');
	for (const char *p = arg; *p != '\0'; p++) {
		char c = *p;
		if (!((c >= 'a' && c <= 'z') ||
		      (c >= 'A' && c <= 'Z') ||
		      (c >= '0' && c <= '9') ||
		      c == '_' || c == '-' || c == '.' || c == '/' || c == ':' || c == '=' || c == ',')) {
			needs_quote = true;
			break;
		}
	}

	if (!needs_quote) {
		snprintf(dst + len, dst_cap - len, "%s", arg);
		return;
	}

	if (len + 2 < dst_cap) {
		dst[len++] = '\'';
		for (const char *p = arg; *p != '\0'; p++) {
			if (*p == '\'') {
				if (len + 4 >= dst_cap) {
					break;
				}
				memcpy(dst + len, "'\\''", 4);
				len += 4;
			} else {
				if (len + 2 >= dst_cap) {
					break;
				}
				dst[len++] = *p;
			}
		}
		if (len + 1 < dst_cap) {
			dst[len++] = '\'';
		}
		dst[len] = '\0';
	}
}

void psxavenc_options_init_defaults(psxavenc_options_t *opt)
{
	if (opt == NULL) {
		return;
	}
	memset(opt, 0, sizeof(*opt));
	opt->format = 7; /* str2cd */
	opt->file_number = 0;
	opt->channel_number = 0;
	opt->frequency = PSX_AUDIO_XA_FREQ_DOUBLE;
	opt->bits_per_sample = 4;
	opt->channels = 1;
	opt->loop = false;
	opt->interleave = 0;
	opt->alignment = 2048;
	opt->video_width = 320;
	opt->video_height = 240;
	opt->ignore_aspect_ratio = false;
	opt->video_fps_num = 15;
	opt->video_fps_den = 1;
	opt->cd_speed = 2;
	opt->quiet = false;
	opt->time_proportional_audio = false;
	opt->audio_stream_index = -1;
	opt->video_stream_index = -1;
	opt->decoded_queue_cap_bytes = PSXAVENC_DEFAULT_QUEUE_CAP_BYTES;
}

void psxavenc_verify_params_init_defaults(
	psxavenc_verify_params_t *params,
	const psxavenc_options_t *opt_or_null,
	const psxavenc_plan_t *plan_or_null)
{
	if (params == NULL) {
		return;
	}
	memset(params, 0, sizeof(*params));
	params->expected_width = -1;
	params->expected_height = -1;
	params->expected_fps_num = 15;
	params->expected_fps_den = 1;
	params->expected_frequency = -1;
	params->expected_channels = -1;
	params->expected_bits_per_sample = -1;
	params->expected_file_number = -1;
	params->expected_channel_number = -1;
	params->expected_cd_speed = -1;
	params->expected_alignment = -1;
	params->expected_interleave = -1;
	params->expected_loop = false;
	params->expected_frames_encoded = -1;
	params->time_proportional_audio = false;

	if (opt_or_null != NULL) {
		params->expected_file_number = opt_or_null->file_number;
		params->expected_channel_number = opt_or_null->channel_number;
		params->expected_cd_speed = opt_or_null->cd_speed;
		params->expected_alignment = opt_or_null->alignment;
		params->expected_loop = opt_or_null->loop;
		params->expected_bits_per_sample = opt_or_null->bits_per_sample;
		params->time_proportional_audio = opt_or_null->time_proportional_audio;
	}
	if (plan_or_null != NULL) {
		params->expected_width = plan_or_null->final_width;
		params->expected_height = plan_or_null->final_height;
		params->expected_fps_num = plan_or_null->fps_num;
		params->expected_fps_den = plan_or_null->fps_den;
		params->expected_frequency = plan_or_null->effective_frequency;
		params->expected_channels = plan_or_null->effective_channels;
		params->expected_interleave = plan_or_null->rounded_interleave;
	}
}

void psxavenc_compute_video_dimensions(
	int src_width,
	int src_height,
	int box_width,
	int box_height,
	bool ignore_aspect_ratio,
	int *out_width,
	int *out_height)
{
	int w = round_up_16(box_width);
	int h = round_up_16(box_height);
	if (w < 16) {
		w = 16;
	}
	if (h < 16) {
		h = 16;
	}

	if (!ignore_aspect_ratio && src_width > 0 && src_height > 0) {
		double src_ratio = (double)src_width / (double)src_height;
		double dst_ratio = (double)w / (double)h;
		if (src_ratio < dst_ratio) {
			w = (int)((double)h * src_ratio + 15.0) & ~15;
		} else {
			h = (int)((double)w / src_ratio + 15.0) & ~15;
		}
		if (w < 16) {
			w = 16;
		}
		if (h < 16) {
			h = 16;
		}
	}

	if (out_width != NULL) {
		*out_width = w;
	}
	if (out_height != NULL) {
		*out_height = h;
	}
}

static const psxavenc_stream_info_t *find_active_video_stream(
	const psxavenc_options_t *opt,
	const psxavenc_probe_t *probe)
{
	if (probe == NULL) {
		return NULL;
	}
	if (opt != NULL && opt->video_stream_index >= 0) {
		for (int i = 0; i < probe->num_streams; i++) {
			if (probe->streams[i].index == opt->video_stream_index &&
			    probe->streams[i].type == 2) {
				return &probe->streams[i];
			}
		}
		return NULL;
	}
	for (int i = 0; i < probe->num_streams; i++) {
		if (probe->streams[i].type == 2) {
			return &probe->streams[i];
		}
	}
	return NULL;
}

static const psxavenc_stream_info_t *find_active_audio_stream(
	const psxavenc_options_t *opt,
	const psxavenc_probe_t *probe)
{
	if (probe == NULL) {
		return NULL;
	}
	if (opt != NULL && opt->audio_stream_index >= 0) {
		for (int i = 0; i < probe->num_streams; i++) {
			if (probe->streams[i].index == opt->audio_stream_index &&
			    probe->streams[i].type == 1) {
				return &probe->streams[i];
			}
		}
		return NULL;
	}
	for (int i = 0; i < probe->num_streams; i++) {
		if (probe->streams[i].type == 1) {
			return &probe->streams[i];
		}
	}
	return NULL;
}

psxavenc_status_t psxavenc_validate(
	const psxavenc_options_t *opt,
	const psxavenc_probe_t *probe_or_null,
	psxavenc_plan_t *out,
	psxavenc_error_t *err)
{
	if (opt == NULL) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Options pointer must not be NULL");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	if (out != NULL) {
		memset(out, 0, sizeof(*out));
	}

	if (opt->format < 0 || opt->format >= 9) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid format");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	const int fmt = opt->format;
	const bool is_xa = (fmt == 0 || fmt == 1);
	const bool is_spu_mono = (fmt == 2 || fmt == 4);
	const bool is_spu_interleaved = (fmt == 3 || fmt == 5);
	const bool is_spu_any = is_spu_mono || is_spu_interleaved;
	const bool is_str = (fmt == 6 || fmt == 7);
	const bool is_sbs = (fmt == 8);
	const bool uses_xa = is_xa || is_str;
	const bool uses_audio = !is_sbs;
	const bool uses_video = is_str || is_sbs;

	if (opt->file_number < 0 || opt->file_number > 0xFF) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid file number: %d (must be between 0 and 255)", opt->file_number);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (opt->channel_number < 0 || opt->channel_number > 0x1F) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid channel number: %d (must be between 0 and 31)", opt->channel_number);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (uses_audio) {
		if (uses_xa) {
			if (opt->frequency != PSX_AUDIO_XA_FREQ_SINGLE && opt->frequency != PSX_AUDIO_XA_FREQ_DOUBLE) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid sample rate: %d Hz (must be 18900 or 37800 Hz)", opt->frequency);
				return PSXAVENC_INVALID_ARGUMENT;
			}
			if (opt->bits_per_sample != 4 && opt->bits_per_sample != 8) {
				/* ANDROID-PORT: Fixed upstream U18 bug that printed frequency instead of bits_per_sample [U18] */
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid bit depth: %d (must be 4 or 8)", opt->bits_per_sample);
				return PSXAVENC_INVALID_ARGUMENT;
			}
			if (opt->channels < 1 || opt->channels > 2) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid number of channels: %d (must be 1 or 2)", opt->channels);
				return PSXAVENC_INVALID_ARGUMENT;
			}
		} else if (is_spu_any) {
			/* ANDROID-PORT: Require positive frequency for SPU/VAG to prevent division by zero [N9] */
			if (opt->frequency <= 0) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid sample rate: %d Hz (must be greater than 0)", opt->frequency);
				return PSXAVENC_INVALID_ARGUMENT;
			}
			if (opt->bits_per_sample != 4) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid bit depth: %d (must be 4 for SPU/VAG formats)", opt->bits_per_sample);
				return PSXAVENC_INVALID_ARGUMENT;
			}
			if (is_spu_mono && opt->channels != 1) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid number of channels: %d (must be 1 for mono SPU/VAG)", opt->channels);
				return PSXAVENC_INVALID_ARGUMENT;
			}
			if (is_spu_interleaved && (opt->channels < 1 || opt->channels > 24)) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
				                   "Invalid number of channels: %d (must be between 1 and 24)", opt->channels);
				return PSXAVENC_INVALID_ARGUMENT;
			}
		}
	}

	if (opt->loop && !is_spu_any) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Loop flag (-L) is valid for SPU/VAG formats only");
		return PSXAVENC_INVALID_ARGUMENT;
	}

	int rounded_interleave = round_up_16(opt->interleave);
	if (is_spu_interleaved && rounded_interleave < 16) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Interleave size (-i) must be at least 16 bytes for %s", k_format_names[fmt]);
		return PSXAVENC_INVALID_ARGUMENT;
	}
	if (is_spu_mono && opt->interleave > 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Interleave size (-i) cannot be specified for mono %s", k_format_names[fmt]);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (is_sbs && opt->alignment < 256) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid frame alignment/size: %d (must be at least 256 bytes for sbs2)", opt->alignment);
		return PSXAVENC_INVALID_ARGUMENT;
	}
	if (is_spu_interleaved && opt->alignment < 1) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid alignment: %d (must be at least 1 byte)", opt->alignment);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	int box_w = round_up_16(opt->video_width);
	int box_h = round_up_16(opt->video_height);
	if (uses_video) {
		if (box_w < 16 || box_w > 1280 || box_h < 16 || box_h > 768) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
			                   "Invalid video size: %dx%d (rounded width 16..1280, height 16..768)", box_w, box_h);
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opt->video_fps_den == 0) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
			                   "Invalid frame rate denominator: 0");
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opt->video_fps_den < 0 || opt->video_fps_num <= 0) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
			                   "Invalid frame rate: %d/%d", opt->video_fps_num, opt->video_fps_den);
			return PSXAVENC_INVALID_ARGUMENT;
		}
		int fps_int = opt->video_fps_num / opt->video_fps_den;
		if (fps_int < 1 || fps_int > 30) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
			                   "Invalid frame rate: %d/%d (integer part must be between 1 and 30)",
			                   opt->video_fps_num, opt->video_fps_den);
			return PSXAVENC_INVALID_ARGUMENT;
		}
	}

	if (is_str && opt->cd_speed != 1 && opt->cd_speed != 2) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "validate", -1, -1, 0, 0,
		                   "Invalid CD speed: %d (must be 1 or 2)", opt->cd_speed);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	if (probe_or_null != NULL) {
		if (!probe_or_null->format_supported[fmt]) {
			const char *reason = probe_or_null->format_reason[fmt][0]
				? probe_or_null->format_reason[fmt]
				: "Input streams are incompatible with the selected output format";
			psxavenc_status_t st = PSXAVENC_INPUT_UNSUPPORTED;
			if (strstr(reason, "no video") != NULL || strstr(reason, "no audio") != NULL) {
				st = PSXAVENC_NO_STREAM;
			} else if (strstr(reason, "single ") != NULL) {
				st = PSXAVENC_MULTIPLE_STREAMS;
			}
			psxavenc_error_set(err, st, "validate_probe", -1, -1, 0, 0, "%s", reason);
			return st;
		}
	}

	if (out != NULL) {
		int src_w = 0;
		int src_h = 0;
		const psxavenc_stream_info_t *vstream = find_active_video_stream(opt, probe_or_null);
		if (vstream != NULL) {
			src_w = vstream->width;
			src_h = vstream->height;
		}
		psxavenc_compute_video_dimensions(
			src_w, src_h,
			box_w > 0 ? box_w : 320,
			box_h > 0 ? box_h : 240,
			opt->ignore_aspect_ratio,
			&out->final_width,
			&out->final_height
		);
		out->rounded_interleave = is_spu_interleaved ? rounded_interleave : 0;
		out->effective_frequency = uses_audio ? opt->frequency : 0;
		out->effective_channels = uses_audio ? (is_spu_mono ? 1 : opt->channels) : 0;
		out->fps_num = uses_video ? opt->video_fps_num : 0;
		out->fps_den = uses_video ? opt->video_fps_den : 0;

		const psxavenc_stream_info_t *astream = find_active_audio_stream(opt, probe_or_null);
		if (is_sbs) {
			out->audio_interleave_num = 0;
			out->video_interleave_num = 1;
			out->interleave_den = 1;
			snprintf(out->interleave_label, sizeof(out->interleave_label), "video only");
		} else if (is_str) {
			bool has_audio = (probe_or_null == NULL) || (astream != NULL);
			if (!has_audio) {
				out->audio_interleave_num = 0;
				out->video_interleave_num = 1;
				out->interleave_den = 1;
				snprintf(out->interleave_label, sizeof(out->interleave_label), "video only");
			} else if (opt->time_proportional_audio) {
				out->audio_interleave_num = 0;
				out->video_interleave_num = 0;
				out->interleave_den = 0;
				snprintf(out->interleave_label, sizeof(out->interleave_label), "time-proportional (N19)");
			} else {
				psx_audio_xa_settings_t xas;
				memset(&xas, 0, sizeof(xas));
				xas.bits_per_sample = opt->bits_per_sample;
				xas.frequency = opt->frequency;
				xas.stereo = (opt->channels == 2);
				xas.format = (fmt == 6) ? PSX_AUDIO_XA_FORMAT_XA : PSX_AUDIO_XA_FORMAT_XACD;
				int den = (int)psx_audio_xa_get_sector_interleave(xas) * opt->cd_speed;
				if (den < 2) {
					den = 2;
				}
				out->audio_interleave_num = 1;
				out->video_interleave_num = den - 1;
				out->interleave_den = den;
				snprintf(out->interleave_label, sizeof(out->interleave_label),
				         "1/%d audio, %d/%d video", den, den - 1, den);
			}
		} else {
			out->audio_interleave_num = 1;
			out->video_interleave_num = 0;
			out->interleave_den = 1;
			snprintf(out->interleave_label, sizeof(out->interleave_label), "audio only");
		}

		char buf[64];
		out->equivalent_cmdline[0] = '\0';
		append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "psxavenc");
		append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-t");
		append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), k_format_names[fmt]);

		if (opt->quiet) {
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-q");
		}
		if (uses_xa) {
			snprintf(buf, sizeof(buf), "%d", opt->file_number);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-F");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			snprintf(buf, sizeof(buf), "%d", opt->channel_number);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-C");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			snprintf(buf, sizeof(buf), "%d", opt->bits_per_sample);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-b");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);
		}
		if (uses_audio) {
			snprintf(buf, sizeof(buf), "%d", opt->frequency);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-f");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			if (!is_spu_mono) {
				snprintf(buf, sizeof(buf), "%d", opt->channels);
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-c");
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);
			}
		}
		if (is_spu_any && opt->loop) {
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-L");
		}
		if (is_spu_interleaved) {
			snprintf(buf, sizeof(buf), "%d", rounded_interleave);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-i");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			snprintf(buf, sizeof(buf), "%d", opt->alignment);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-a");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);
		}
		if (uses_audio && opt->swresample_options[0] != '\0') {
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-R");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), opt->swresample_options);
		}
		if (uses_video) {
			snprintf(buf, sizeof(buf), "%dx%d", box_w, box_h);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-s");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			if (opt->ignore_aspect_ratio) {
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-I");
			}
			if (opt->video_fps_den == 1) {
				snprintf(buf, sizeof(buf), "%d", opt->video_fps_num);
			} else {
				snprintf(buf, sizeof(buf), "%d/%d", opt->video_fps_num, opt->video_fps_den);
			}
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-r");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);

			if (opt->swscale_options[0] != '\0') {
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-S");
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), opt->swscale_options);
			}
		}
		if (is_str) {
			snprintf(buf, sizeof(buf), "%d", opt->cd_speed);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-x");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);
			if (opt->time_proportional_audio) {
				append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-P");
			}
		}
		if (is_sbs) {
			snprintf(buf, sizeof(buf), "%d", opt->alignment);
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "-a");
			append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), buf);
		}
		append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "<input>");
		append_shell_quoted(out->equivalent_cmdline, sizeof(out->equivalent_cmdline), "<output>");
	}

	if (err != NULL) {
		memset(err, 0, sizeof(*err));
		err->frame_index = -1;
		err->sector_index = -1;
	}
	return PSXAVENC_OK;
}
