#include "psxavenc_api.h"
#include "psxavenc_log.h"
#include "args.h"
#include "libpsxav.h"

#include <stdio.h>
#include <string.h>

const char *psxavenc_format_name(int format) {
	switch (format) {
		case FORMAT_XA: return "xa";
		case FORMAT_XACD: return "xacd";
		case FORMAT_SPU: return "spu";
		case FORMAT_VAG: return "vag";
		case FORMAT_SPUI: return "spui";
		case FORMAT_VAGI: return "vagi";
		case FORMAT_STR: return "str";
		case FORMAT_STRCD: return "strcd";
		case FORMAT_STRSPU: return "strspu";
		case FORMAT_STRV: return "strv";
		case FORMAT_SBS: return "sbs";
		case FORMAT_ADP: return "adp";
		default: return "unknown";
	}
}

const char *psxavenc_bs_codec_name(int bs_codec) {
	switch (bs_codec) {
		case BS_CODEC_V2: return "v2";
		case BS_CODEC_V3: return "v3";
		case BS_CODEC_V3DC: return "v3dc";
		default: return "unknown";
	}
}

int psxavenc_format_is_supported(int format) {
	if (format == FORMAT_STRSPU) {
		return 0; // Unimplemented upstream (assert(false) in filefmt.c)
	}
	return (format >= FORMAT_XA && format <= FORMAT_ADP) ? 1 : 0;
}

void psxavenc_default_options(int format, psxavenc_options_t *opts) {
	if (!opts) return;
	memset(opts, 0, sizeof(*opts));
	opts->format = format;
	opts->bs_codec = BS_CODEC_V2;
	opts->audio_frequency = (format == FORMAT_SPU || format == FORMAT_VAG || format == FORMAT_SPUI || format == FORMAT_VAGI) ? 44100 : 37800;
	opts->audio_channels = (format == FORMAT_SPU || format == FORMAT_VAG) ? 1 : 2;
	opts->audio_bit_depth = 4;
	opts->xa_file = 1;
	opts->xa_channel = 0;
	opts->audio_interleave = (format == FORMAT_SPUI || format == FORMAT_VAGI) ? 2048 : 0;
	opts->audio_loop_ms = -1;
	opts->video_width = 320;
	opts->video_height = 240;
	opts->fps_num = 15;
	opts->fps_den = 1;
	opts->cd_speed = 2;
	opts->str_video_id = 0x8001;
	opts->str_audio_id = 0;
	opts->alignment = (format == FORMAT_SBS) ? 65536 : ((format == FORMAT_SPUI || format == FORMAT_VAGI) ? 2048 : 16);
	opts->flags = FLAG_QUIET | FLAG_HIDE_PROGRESS;
	opts->preferred_audio_stream = -1;
	opts->preferred_video_stream = -1;
	snprintf(opts->output_name, sizeof(opts->output_name), "output.%s", psxavenc_format_name(format));
}

void psxavenc_default_convert_options(psxavenc_convert_options_t *opts) {
	if (!opts) return;
	memset(opts, 0, sizeof(*opts));
	opts->psx_format = -1;
	snprintf(opts->output_container, sizeof(opts->output_container), "mp4");
	snprintf(opts->video_codec, sizeof(opts->video_codec), "mpeg4");
	snprintf(opts->audio_codec, sizeof(opts->audio_codec), "aac");
	opts->extract_mode = 0;
	opts->target_fps_den = 1;
	opts->quality_level = 5;
	opts->audio_bitrate_kbps = 128;
	opts->video_bitrate_kbps = 0;
	opts->selected_xa_channel = -1;
	opts->selected_str_id = -1;
	opts->fallback_sample_rate = 44100;
	opts->fallback_channels = 2;
	opts->fallback_interleave = 2048;
	opts->fallback_width = 320;
	opts->fallback_height = 240;
	opts->fallback_sbs_align = 65536;
	snprintf(opts->output_name, sizeof(opts->output_name), "converted.mp4");
}

static bool is_video_format(int format) {
	return format == FORMAT_STR || format == FORMAT_STRCD || format == FORMAT_STRV || format == FORMAT_SBS || format == FORMAT_STRSPU;
}

static bool is_audio_format(int format) {
	return format == FORMAT_XA || format == FORMAT_XACD || format == FORMAT_ADP ||
	       format == FORMAT_SPU || format == FORMAT_VAG || format == FORMAT_SPUI || format == FORMAT_VAGI ||
	       format == FORMAT_STR || format == FORMAT_STRCD;
}

psxavenc_status_t psxavenc_compute_plan(const psxavenc_options_t *opts, int has_video, int has_audio,
                                        psxavenc_plan_t *out_plan, psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	if (!opts || !out_plan) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "Null options or plan pointer");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out_plan, 0, sizeof(*out_plan));

	if (opts->format == FORMAT_STRSPU) {
		psxavenc_error_set(err, PSXAVENC_UNSUPPORTED_FEATURE, "plan", -1, -1, 0, 0,
		                   "STRSPU is unimplemented in upstream John-Spier/psxavenc-adp (use STRV for video-only)");
		return PSXAVENC_UNSUPPORTED_FEATURE;
	}
	if (opts->format < FORMAT_XA || opts->format > FORMAT_ADP) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "Invalid output format: %d", opts->format);
		return PSXAVENC_INVALID_ARGUMENT;
	}

	out_plan->format = opts->format;
	out_plan->bs_codec = opts->bs_codec;
	out_plan->supported = 1;
	out_plan->has_video = is_video_format(opts->format) ? (has_video ? 1 : 0) : 0;
	out_plan->has_audio = is_audio_format(opts->format) ? (has_audio ? 1 : 0) : 0;

	if (is_video_format(opts->format)) {
		if (opts->bs_codec < BS_CODEC_V2 || opts->bs_codec > BS_CODEC_V3DC) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "Invalid BS codec: %d", opts->bs_codec);
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->video_width < 16 || opts->video_width > 640 || (opts->video_width % 16) != 0 ||
		    opts->video_height < 16 || opts->video_height > 512 || (opts->video_height % 16) != 0) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0,
			                   "Video dimensions must be multiples of 16 in 16..640 x 16..512 (got %dx%d)",
			                   opts->video_width, opts->video_height);
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->fps_num < 1 || opts->fps_den < 1 || ((double)opts->fps_num / (double)opts->fps_den) > 60.0 ||
		    ((double)opts->fps_num / (double)opts->fps_den) < 1.0) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "FPS must be between 1 and 60");
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->cd_speed != 1 && opts->cd_speed != 2) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "CD speed must be 1 or 2");
			return PSXAVENC_INVALID_ARGUMENT;
		}
	}

	if (opts->format == FORMAT_XA || opts->format == FORMAT_XACD || opts->format == FORMAT_ADP ||
	    ((opts->format == FORMAT_STR || opts->format == FORMAT_STRCD) && has_audio)) {
		if (opts->audio_frequency != 18900 && opts->audio_frequency != 37800) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0,
			                   "XA/ADP sample rate must be 18900 or 37800 Hz (got %d)", opts->audio_frequency);
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->audio_channels != 1 && opts->audio_channels != 2) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "XA/ADP channels must be 1 or 2");
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->audio_bit_depth != 4 && opts->audio_bit_depth != 8) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "XA/ADP bit depth must be 4 or 8");
			return PSXAVENC_INVALID_ARGUMENT;
		}
	}

	if (opts->format == FORMAT_SPU || opts->format == FORMAT_VAG || opts->format == FORMAT_SPUI || opts->format == FORMAT_VAGI) {
		if (opts->audio_frequency < 1000 || opts->audio_frequency > 48000) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0, "SPU/VAG sample rate out of range");
			return PSXAVENC_INVALID_ARGUMENT;
		}
		if (opts->format == FORMAT_SPU || opts->format == FORMAT_VAG) {
			if (opts->audio_channels != 1) {
				psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0,
				                   "SPU/VAG must be mono (use SPUI/VAGI for multi-channel)");
				return PSXAVENC_INVALID_ARGUMENT;
			}
		} else if (opts->audio_interleave < 16 || (opts->audio_interleave % 16) != 0) {
			psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "plan", -1, -1, 0, 0,
			                   "SPUI/VAGI interleave must be a multiple of 16 bytes");
			return PSXAVENC_INVALID_ARGUMENT;
		}
	}

	out_plan->video_width = opts->video_width;
	out_plan->video_height = opts->video_height;
	out_plan->fps_num = opts->fps_num;
	out_plan->fps_den = opts->fps_den;
	out_plan->cd_speed = opts->cd_speed;
	out_plan->audio_frequency = opts->audio_frequency;
	out_plan->audio_channels = opts->audio_channels;
	out_plan->audio_bit_depth = opts->audio_bit_depth;
	out_plan->alignment = opts->alignment > 0 ? opts->alignment : 16;

	psx_audio_xa_settings_t xa;
	memset(&xa, 0, sizeof(xa));
	xa.frequency = opts->audio_frequency;
	xa.stereo = (opts->audio_channels == 2);
	xa.bits_per_sample = opts->audio_bit_depth;
	xa.file_number = opts->xa_file;
	xa.channel_number = opts->xa_channel;
	xa.format = (opts->format == FORMAT_XACD || opts->format == FORMAT_STRCD) ? PSX_AUDIO_XA_FORMAT_XACD :
	            (opts->format == FORMAT_ADP ? PSX_AUDIO_XA_FORMAT_ADP : PSX_AUDIO_XA_FORMAT_XA);

	switch (opts->format) {
		case FORMAT_XA: out_plan->sector_size = 2336; break;
		case FORMAT_XACD: out_plan->sector_size = 2352; break;
		case FORMAT_ADP: out_plan->sector_size = 2324; break;
		case FORMAT_STR: out_plan->sector_size = 2336; break;
		case FORMAT_STRCD: out_plan->sector_size = 2352; break;
		case FORMAT_STRV: out_plan->sector_size = 2048; break;
		case FORMAT_SBS: out_plan->sector_size = out_plan->alignment; break;
		default: out_plan->sector_size = 16; break;
	}

	if ((opts->format == FORMAT_STR || opts->format == FORMAT_STRCD) && has_audio) {
		int ilv = (int)psx_audio_xa_get_sector_interleave(xa) * opts->cd_speed;
		out_plan->interleave = ilv;
		out_plan->audio_sectors_per_block = 1;
		out_plan->video_sectors_per_block = ilv - 1;
		out_plan->frame_sector_budget = (double)(75 * opts->cd_speed * (ilv - 1) * opts->fps_den) /
		                                (double)(ilv * opts->fps_num);
	} else if (opts->format == FORMAT_STR || opts->format == FORMAT_STRCD || opts->format == FORMAT_STRV) {
		out_plan->interleave = 1;
		out_plan->audio_sectors_per_block = 0;
		out_plan->video_sectors_per_block = 1;
		out_plan->frame_sector_budget = (double)(75 * opts->cd_speed * opts->fps_den) / (double)opts->fps_num;
	} else if (opts->format == FORMAT_SPUI || opts->format == FORMAT_VAGI) {
		out_plan->interleave = opts->audio_interleave;
	}

	snprintf(out_plan->summary, sizeof(out_plan->summary),
	         "%s | %dB/sec | %s",
	         psxavenc_format_name(opts->format),
	         out_plan->sector_size,
	         is_video_format(opts->format) ? psxavenc_bs_codec_name(opts->bs_codec) : "ADPCM");

	// Equivalent upstream CLI command line
	char cmd[512];
	int pos = snprintf(cmd, sizeof(cmd), "psxavenc -t %s", psxavenc_format_name(opts->format));
	if (is_video_format(opts->format) && pos < (int)sizeof(cmd)) {
		pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -v %s -s %dx%d -r %d/%d -x %d",
		                psxavenc_bs_codec_name(opts->bs_codec),
		                opts->video_width, opts->video_height,
		                opts->fps_num, opts->fps_den, opts->cd_speed);
		if (opts->str_video_id != 0x8001 && pos < (int)sizeof(cmd)) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -T 0x%04X", opts->str_video_id);
		}
		if ((opts->flags & FLAG_STR_TRAILING_AUDIO) && pos < (int)sizeof(cmd)) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -X");
		}
	}
	if (is_audio_format(opts->format) && pos < (int)sizeof(cmd)) {
		pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -f %d -c %d",
		                opts->audio_frequency, opts->audio_channels);
		if (opts->format == FORMAT_XA || opts->format == FORMAT_XACD || opts->format == FORMAT_ADP ||
		    opts->format == FORMAT_STR || opts->format == FORMAT_STRCD) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -b %d", opts->audio_bit_depth);
		}
		if (opts->format == FORMAT_XA || opts->format == FORMAT_XACD ||
		    opts->format == FORMAT_STR || opts->format == FORMAT_STRCD) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -F %d -C %d", opts->xa_file, opts->xa_channel);
		}
		if ((opts->format == FORMAT_SPUI || opts->format == FORMAT_VAGI) && pos < (int)sizeof(cmd)) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -i %d", opts->audio_interleave);
		}
		if (opts->audio_loop_ms >= 0 && pos < (int)sizeof(cmd)) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -l %d", opts->audio_loop_ms);
		}
		if ((opts->flags & FLAG_SPU_NO_LEADING_DUMMY) && pos < (int)sizeof(cmd)) {
			pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -D");
		}
	}
	if (opts->alignment > 0 && opts->alignment != 16 && pos < (int)sizeof(cmd)) {
		pos += snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " -a %d", opts->alignment);
	}
	snprintf(cmd + pos, sizeof(cmd) - (size_t)pos, " input %s", opts->output_name[0] ? opts->output_name : "output");
	snprintf(out_plan->equivalent_cmdline, sizeof(out_plan->equivalent_cmdline), "%s", cmd);

	return PSXAVENC_OK;
}
