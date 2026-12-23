/*
 * ANDROID-PORT: Altered from John-Spier/psxavenc-adp (d014a2f322238f31ae46304f37f6dc69241372a6).
 * Preserves original encode_file_* entry points and adds checked *_ext variants
 * with fwrite/fseek/malloc error checks, cancellation, progress hooks, NULL-safe
 * output filenames for VAG headers, and clean rejection of unimplemented STRSPU.
 */
/*
psxavenc: MDEC video + SPU/XA-ADPCM audio encoder frontend

Copyright (c) 2019, 2020 Adrian "asie" Siekierka
Copyright (c) 2019 Ben "GreaseMonkey" Russell
Copyright (c) 2023, 2025 spicyjpeg

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
*/

#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libpsxav.h>
#include "args.h"
#include "decoding.h"
#include "filefmt.h"
#include "mdec.h"

#define VAG_HEADER_SIZE 0x30
#define ADP_AIFF_HEADER_SIZE 54

static void set_fmt_error(encode_hooks_t *hooks, const char *fmt, ...) {
	va_list ap;
	char msg[512];
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	if (hooks && hooks->error_buf && hooks->error_buf_size > 0) {
		snprintf(hooks->error_buf, hooks->error_buf_size, "%s", msg);
	} else {
		fprintf(stderr, "%s\n", msg);
	}
}

static bool check_cancel(encode_hooks_t *hooks) {
	if (hooks && hooks->is_cancelled && hooks->is_cancelled(hooks->user_data)) {
		hooks->cancelled = true;
		return true;
	}
	return false;
}

static psx_audio_xa_settings_t args_to_libpsxav_xa_audio(const args_t *args) {
	psx_audio_xa_settings_t settings;
	settings.bits_per_sample = args->audio_bit_depth;
	settings.frequency = args->audio_frequency;
	settings.stereo = (args->audio_channels == 2);
	settings.file_number = args->audio_xa_file;
	settings.channel_number = args->audio_xa_channel;

	if (args->format == FORMAT_XACD || args->format == FORMAT_STRCD)
		settings.format = PSX_AUDIO_XA_FORMAT_XACD;
	else if (args->format == FORMAT_ADP)
		settings.format = PSX_AUDIO_XA_FORMAT_ADP;
	else
		settings.format = PSX_AUDIO_XA_FORMAT_XA;

	return settings;
}

static void init_sector_buffer_video(const args_t *args, uint8_t *sector, int lba) {
	psx_cdrom_sector_xa_subheader_t *subheader = NULL;

	if (args->format == FORMAT_STRCD) {
		psx_cdrom_init_sector((psx_cdrom_sector_t *)sector, lba, PSX_CDROM_SECTOR_TYPE_MODE2_FORM1);
		subheader = ((psx_cdrom_sector_t *)sector)->mode2.subheader;
	} else if (args->format == FORMAT_STR) {
		memset(sector, 0, 2336);
		subheader = (psx_cdrom_sector_xa_subheader_t *)sector;
	}

	if (subheader != NULL) {
		subheader->file = (uint8_t)args->audio_xa_file;
		subheader->channel = (uint8_t)(args->audio_xa_channel & PSX_CDROM_SECTOR_XA_CHANNEL_MASK);
		subheader->submode = PSX_CDROM_SECTOR_XA_SUBMODE_DATA | PSX_CDROM_SECTOR_XA_SUBMODE_RT;
		subheader->coding = 0;

		memcpy(subheader + 1, subheader, sizeof(psx_cdrom_sector_xa_subheader_t));
	}
}

static void write_vag_header(const args_t *args, const char *output_name, int size_per_channel, uint8_t *header) {
	memset(header, 0, VAG_HEADER_SIZE);

	header[0x00] = 'V';
	header[0x01] = 'A';
	header[0x02] = 'G';
	header[0x03] = (args->format == FORMAT_VAGI) ? 'i' : 'p';

	// Version (big endian)
	header[0x04] = 0x00;
	header[0x05] = 0x00;
	header[0x06] = 0x00;
	header[0x07] = 0x20;

	// Interleave (little endian)
	if (args->format == FORMAT_VAGI) {
		header[0x08] = (uint8_t)args->audio_interleave;
		header[0x09] = (uint8_t)(args->audio_interleave >> 8);
		header[0x0A] = (uint8_t)(args->audio_interleave >> 16);
		header[0x0B] = (uint8_t)(args->audio_interleave >> 24);
	}

	// Length of data for each channel (big endian)
	header[0x0C] = (uint8_t)(size_per_channel >> 24);
	header[0x0D] = (uint8_t)(size_per_channel >> 16);
	header[0x0E] = (uint8_t)(size_per_channel >> 8);
	header[0x0F] = (uint8_t)size_per_channel;

	// Sample rate (big endian)
	header[0x10] = (uint8_t)(args->audio_frequency >> 24);
	header[0x11] = (uint8_t)(args->audio_frequency >> 16);
	header[0x12] = (uint8_t)(args->audio_frequency >> 8);
	header[0x13] = (uint8_t)args->audio_frequency;

	// Loop point in bytes (big endian, non-standard)
	if (args->format == FORMAT_VAGI && args->audio_loop_point >= 0) {
		int loop_start_block = (int)(((int64_t)args->audio_loop_point * args->audio_frequency) /
			((int64_t)PSX_AUDIO_SPU_SAMPLES_PER_BLOCK * 1000));
		if (!(args->flags & FLAG_SPU_NO_LEADING_DUMMY))
			loop_start_block++;
		int loop_point = loop_start_block * PSX_AUDIO_SPU_BLOCK_SIZE;
		header[0x14] = (uint8_t)(loop_point >> 24);
		header[0x15] = (uint8_t)(loop_point >> 16);
		header[0x16] = (uint8_t)(loop_point >> 8);
		header[0x17] = (uint8_t)loop_point;
	}

	// Number of channels (non-standard)
	header[0x1E] = (uint8_t)args->audio_channels;

	// Filename (NULL-safe for Android FD output)
	const char *name = output_name ? output_name : (args->output_file ? args->output_file : "audio.vag");
	int name_offset = (int)strlen(name);
	while (name_offset > 0 && name[name_offset - 1] != '/' && name[name_offset - 1] != '\\') {
		name_offset--;
	}
	strncpy((char *)(header + 0x20), &name[name_offset], 16);
}

static void encode_ieee_extended(uint8_t *out, uint32_t freq) {
	if (freq == 0) {
		memset(out, 0, 10);
		return;
	}
	uint32_t f = freq;
	int exponent = 0;
	while (f < 0x80000000u) {
		f <<= 1;
		exponent--;
	}
	exponent += 31;
	int biased_exp = exponent + 0x3FFF;
	out[0] = (uint8_t)(biased_exp >> 8);
	out[1] = (uint8_t)(biased_exp);
	out[2] = (uint8_t)(f >> 24);
	out[3] = (uint8_t)(f >> 16);
	out[4] = (uint8_t)(f >> 8);
	out[5] = (uint8_t)(f);
	out[6] = 0;
	out[7] = 0;
	out[8] = 0;
	out[9] = 0;
}

static bool write_adp_header(
	const args_t *args, FILE *output,
	uint32_t total_sample_frames, uint32_t apcm_data_size,
	encode_hooks_t *hooks
) {
	uint8_t header[ADP_AIFF_HEADER_SIZE];
	uint32_t apcm_chunk_size = 8 + apcm_data_size;
	uint32_t form_size = 4 + 8 + 18 + 8 + apcm_chunk_size;

	memset(header, 0, ADP_AIFF_HEADER_SIZE);

	header[0] = 'F'; header[1] = 'O'; header[2] = 'R'; header[3] = 'M';
	header[4] = (uint8_t)(form_size >> 24);
	header[5] = (uint8_t)(form_size >> 16);
	header[6] = (uint8_t)(form_size >> 8);
	header[7] = (uint8_t)(form_size);

	header[8] = 'A'; header[9] = 'I'; header[10] = 'F'; header[11] = 'F';

	header[12] = 'C'; header[13] = 'O'; header[14] = 'M'; header[15] = 'M';
	header[16] = 0; header[17] = 0; header[18] = 0; header[19] = 18;
	header[20] = (uint8_t)(args->audio_channels >> 8);
	header[21] = (uint8_t)(args->audio_channels);
	header[22] = (uint8_t)(total_sample_frames >> 24);
	header[23] = (uint8_t)(total_sample_frames >> 16);
	header[24] = (uint8_t)(total_sample_frames >> 8);
	header[25] = (uint8_t)(total_sample_frames);
	header[26] = (uint8_t)(args->audio_bit_depth >> 8);
	header[27] = (uint8_t)(args->audio_bit_depth);
	encode_ieee_extended(header + 28, (uint32_t)args->audio_frequency);

	header[38] = 'A'; header[39] = 'P'; header[40] = 'C'; header[41] = 'M';
	header[42] = (uint8_t)(apcm_chunk_size >> 24);
	header[43] = (uint8_t)(apcm_chunk_size >> 16);
	header[44] = (uint8_t)(apcm_chunk_size >> 8);
	header[45] = (uint8_t)(apcm_chunk_size);
	// header[46..49] reserved = 0
	header[50] = (uint8_t)(2324 >> 24);
	header[51] = (uint8_t)(2324 >> 16);
	header[52] = (uint8_t)(2324 >> 8);
	header[53] = (uint8_t)(2324);

	if (fseek(output, 0, SEEK_SET) != 0) {
		set_fmt_error(hooks, "Failed to seek output file for ADP header");
		return false;
	}
	if (fwrite(header, ADP_AIFF_HEADER_SIZE, 1, output) != 1) {
		set_fmt_error(hooks, "Failed to write ADP header");
		return false;
	}
	return true;
}

bool encode_file_xa_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	psx_audio_xa_settings_t xa_settings = args_to_libpsxav_xa_audio(args);
	int audio_samples_per_sector = (int)psx_audio_xa_get_samples_per_sector(xa_settings);
	psx_audio_encoder_state_t audio_state;
	memset(&audio_state, 0, sizeof(audio_state));

	int sector_count = 0;
	int64_t total_samples = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; ensure_av_data_ext(decoder, audio_samples_per_sector * args->audio_channels, 0, cancel_fn, ud); sector_count++) {
		if (check_cancel(hooks)) return false;

		int samples_length = decoder->audio_sample_count / args->audio_channels;
		if (samples_length > audio_samples_per_sector)
			samples_length = audio_samples_per_sector;

		uint8_t sector[PSX_CDROM_SECTOR_SIZE];
		int length = psx_audio_xa_encode(
			xa_settings,
			&audio_state,
			decoder->audio_samples,
			samples_length,
			sector_count,
			sector
		);

		if (decoder->end_of_input)
			psx_audio_xa_encode_finalize(xa_settings, sector, length);

		retire_av_data(decoder, samples_length * args->audio_channels, 0);
		if (fwrite(sector, (size_t)length, 1, output) != 1) {
			set_fmt_error(hooks, "Write error encoding XA sector %d", sector_count);
			return false;
		}
		total_samples += samples_length;

		if (hooks && hooks->on_progress && (sector_count % 8 == 0)) {
			hooks->on_progress(
				sector_count + 1,
				sector_count + 1,
				(double)total_samples / (double)args->audio_frequency,
				0.0,
				hooks->user_data
			);
		}
	}

	if (decoder->cancelled || check_cancel(hooks)) return false;
	if (decoder->error_occurred) {
		set_fmt_error(hooks, "Error decoding input audio stream");
		return false;
	}
	if (hooks) {
		hooks->frames_or_blocks_written = sector_count;
		hooks->sectors_written = sector_count;
	}
	return true;
}

bool encode_file_spu_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	psx_audio_encoder_channel_state_t audio_state;
	memset(&audio_state, 0, sizeof(audio_state));

	if (args->format == FORMAT_VAG) {
		if (fseek(output, VAG_HEADER_SIZE, SEEK_SET) != 0) {
			set_fmt_error(hooks, "Failed to reserve VAG header");
			return false;
		}
	}

	uint8_t block[PSX_AUDIO_SPU_BLOCK_SIZE];
	int block_count = 0;

	if (!(args->flags & FLAG_SPU_NO_LEADING_DUMMY)) {
		memset(block, 0, PSX_AUDIO_SPU_BLOCK_SIZE);
		if (fwrite(block, PSX_AUDIO_SPU_BLOCK_SIZE, 1, output) != 1) {
			set_fmt_error(hooks, "Failed to write leading SPU silent block");
			return false;
		}
		block_count++;
	}

	int loop_start_block = -1;
	if (args->audio_loop_point >= 0) {
		loop_start_block = block_count + (int)(((int64_t)args->audio_loop_point * args->audio_frequency) /
			((int64_t)PSX_AUDIO_SPU_SAMPLES_PER_BLOCK * 1000));
	}

	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; ensure_av_data_ext(decoder, PSX_AUDIO_SPU_SAMPLES_PER_BLOCK, 0, cancel_fn, ud); block_count++) {
		if (check_cancel(hooks)) return false;

		int samples_length = decoder->audio_sample_count;
		if (samples_length > PSX_AUDIO_SPU_SAMPLES_PER_BLOCK)
			samples_length = PSX_AUDIO_SPU_SAMPLES_PER_BLOCK;

		int length = psx_audio_spu_encode(&audio_state, decoder->audio_samples, samples_length, 1, block);

		if (block_count == loop_start_block)
			block[1] |= PSX_AUDIO_SPU_LOOP_START;
		if ((args->flags & FLAG_SPU_ENABLE_LOOP) && decoder->end_of_input)
			block[1] |= PSX_AUDIO_SPU_LOOP_REPEAT;

		retire_av_data(decoder, samples_length, 0);
		if (fwrite(block, (size_t)length, 1, output) != 1) {
			set_fmt_error(hooks, "Write error encoding SPU block %d", block_count);
			return false;
		}

		if (hooks && hooks->on_progress && (block_count % 64 == 0)) {
			hooks->on_progress(
				block_count + 1,
				block_count + 1,
				(double)(block_count * PSX_AUDIO_SPU_SAMPLES_PER_BLOCK) / (double)args->audio_frequency,
				0.0,
				hooks->user_data
			);
		}
	}

	if (decoder->cancelled || check_cancel(hooks)) return false;
	if (decoder->error_occurred) {
		set_fmt_error(hooks, "Error decoding input audio stream");
		return false;
	}

	if (!(args->flags & FLAG_SPU_ENABLE_LOOP)) {
		memset(block, 0, PSX_AUDIO_SPU_BLOCK_SIZE);
		block[1] = PSX_AUDIO_SPU_LOOP_TRAP;
		if (fwrite(block, PSX_AUDIO_SPU_BLOCK_SIZE, 1, output) != 1) {
			set_fmt_error(hooks, "Failed to write trailing SPU trap block");
			return false;
		}
		block_count++;
	}

	if (args->alignment > 0) {
		int overflow = (block_count * PSX_AUDIO_SPU_BLOCK_SIZE) % args->alignment;
		if (overflow) {
			for (int i = 0; i < (args->alignment - overflow); i++) {
				if (fputc(0, output) == EOF) {
					set_fmt_error(hooks, "Failed to pad SPU output");
					return false;
				}
			}
		}
	}

	if (args->format == FORMAT_VAG) {
		uint8_t header[VAG_HEADER_SIZE];
		write_vag_header(args, hooks ? hooks->output_name : NULL, block_count * PSX_AUDIO_SPU_BLOCK_SIZE, header);
		if (fseek(output, 0, SEEK_SET) != 0 || fwrite(header, VAG_HEADER_SIZE, 1, output) != 1) {
			set_fmt_error(hooks, "Failed to write VAG header");
			return false;
		}
	}

	if (hooks) {
		hooks->frames_or_blocks_written = block_count;
		hooks->sectors_written = block_count;
	}
	return true;
}

bool encode_file_spui_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	int audio_samples_per_chunk = (args->audio_interleave / PSX_AUDIO_SPU_BLOCK_SIZE) * PSX_AUDIO_SPU_SAMPLES_PER_BLOCK;
	if (audio_samples_per_chunk <= 0) {
		set_fmt_error(hooks, "Invalid SPU interleave size: %d", args->audio_interleave);
		return false;
	}

	int alignment = (args->alignment > 0) ? args->alignment : 16;
	int chunk_size = args->audio_interleave * args->audio_channels + alignment - 1;
	chunk_size -= chunk_size % alignment;

	int header_size = VAG_HEADER_SIZE + alignment - 1;
	header_size -= header_size % alignment;

	if (args->format == FORMAT_VAGI) {
		if (fseek(output, header_size, SEEK_SET) != 0) {
			set_fmt_error(hooks, "Failed to reserve VAGI header");
			return false;
		}
	}

	psx_audio_encoder_channel_state_t *audio_state = calloc((size_t)args->audio_channels, sizeof(*audio_state));
	uint8_t *chunk = malloc((size_t)chunk_size);
	if (!audio_state || !chunk) {
		free(audio_state);
		free(chunk);
		set_fmt_error(hooks, "Out of memory allocating SPUI buffers");
		return false;
	}

	int chunk_count = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; ensure_av_data_ext(decoder, audio_samples_per_chunk * args->audio_channels, 0, cancel_fn, ud); chunk_count++) {
		if (check_cancel(hooks)) {
			free(audio_state);
			free(chunk);
			return false;
		}

		int samples_length = decoder->audio_sample_count / args->audio_channels;
		if (samples_length > audio_samples_per_chunk)
			samples_length = audio_samples_per_chunk;

		memset(chunk, 0, (size_t)chunk_size);
		uint8_t *chunk_ptr = chunk;

		if (chunk_count == 0 && !(args->flags & FLAG_SPU_NO_LEADING_DUMMY)) {
			chunk_ptr += PSX_AUDIO_SPU_BLOCK_SIZE;
			if (samples_length >= PSX_AUDIO_SPU_SAMPLES_PER_BLOCK) {
				samples_length -= PSX_AUDIO_SPU_SAMPLES_PER_BLOCK;
			} else {
				samples_length = 0;
			}
		}

		if (samples_length > 0) {
			for (int ch = 0; ch < args->audio_channels; ch++, chunk_ptr += args->audio_interleave) {
				int length = psx_audio_spu_encode(
					audio_state + ch,
					decoder->audio_samples + ch,
					samples_length,
					args->audio_channels,
					chunk_ptr
				);

				if (length > 0) {
					uint8_t *last_block = chunk_ptr + length - PSX_AUDIO_SPU_BLOCK_SIZE;
					if ((args->flags & FLAG_SPU_ENABLE_LOOP) || (decoder->end_of_input && args->audio_loop_point >= 0)) {
						last_block[1] = PSX_AUDIO_SPU_LOOP_REPEAT;
					} else if (decoder->end_of_input) {
						memset(last_block, 0, PSX_AUDIO_SPU_BLOCK_SIZE);
						last_block[1] = PSX_AUDIO_SPU_LOOP_TRAP;
					}
				}
			}
			retire_av_data(decoder, samples_length * args->audio_channels, 0);
		}

		if (fwrite(chunk, (size_t)chunk_size, 1, output) != 1) {
			free(audio_state);
			free(chunk);
			set_fmt_error(hooks, "Write error encoding SPUI chunk %d", chunk_count);
			return false;
		}

		if (hooks && hooks->on_progress && (chunk_count % 8 == 0)) {
			hooks->on_progress(
				chunk_count + 1,
				chunk_count + 1,
				(double)((int64_t)(chunk_count + 1) * audio_samples_per_chunk) / (double)args->audio_frequency,
				0.0,
				hooks->user_data
			);
		}
	}

	free(audio_state);
	free(chunk);

	if (decoder->cancelled || check_cancel(hooks)) return false;
	if (decoder->error_occurred) {
		set_fmt_error(hooks, "Error decoding input audio stream");
		return false;
	}

	if (args->format == FORMAT_VAGI) {
		uint8_t *header = calloc(1, (size_t)header_size);
		if (!header) {
			set_fmt_error(hooks, "Out of memory allocating VAGI header");
			return false;
		}
		write_vag_header(args, hooks ? hooks->output_name : NULL, chunk_count * args->audio_interleave, header);
		if (fseek(output, 0, SEEK_SET) != 0 || fwrite(header, (size_t)header_size, 1, output) != 1) {
			free(header);
			set_fmt_error(hooks, "Failed to write VAGI header");
			return false;
		}
		free(header);
	}

	if (hooks) {
		hooks->frames_or_blocks_written = chunk_count;
		hooks->sectors_written = chunk_count;
	}
	return true;
}

bool encode_file_str_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	psx_audio_xa_settings_t xa_settings = args_to_libpsxav_xa_audio(args);
	int sector_size = (int)psx_audio_xa_get_buffer_size_per_sector(xa_settings);

	int interleave;
	int audio_samples_per_sector;
	int video_sectors_per_block;

	if (decoder->state.audio_stream != NULL) {
		interleave = (int)psx_audio_xa_get_sector_interleave(xa_settings) * args->str_cd_speed;
		audio_samples_per_sector = (int)psx_audio_xa_get_samples_per_sector(xa_settings);
		video_sectors_per_block = interleave - 1;
	} else {
		interleave = 1;
		audio_samples_per_sector = 0;
		video_sectors_per_block = 1;
	}

	psx_audio_encoder_state_t audio_state;
	memset(&audio_state, 0, sizeof(audio_state));

	mdec_encoder_t encoder;
	memset(&encoder, 0, sizeof(encoder));
	if (!init_mdec_encoder(&encoder, args->video_codec, decoder->video_width, decoder->video_height)) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Failed to initialize MDEC encoder");
		return false;
	}

	encoder.state.frame_block_base_overflow = (75 * args->str_cd_speed) * video_sectors_per_block * args->str_fps_den;
	encoder.state.frame_block_overflow_den = interleave * args->str_fps_num;
	double frame_size = (double)encoder.state.frame_block_base_overflow / (double)encoder.state.frame_block_overflow_den;

	int ceil_sectors = (int)ceil(frame_size);
	if (ceil_sectors < 1) ceil_sectors = 1;
	encoder.state.frame_output = malloc((size_t)2016 * (size_t)ceil_sectors);
	if (!encoder.state.frame_output) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Out of memory allocating STR frame buffer");
		return false;
	}

	encoder.state.frame_index = 0;
	encoder.state.frame_data_offset = 0;
	encoder.state.frame_max_size = 0;
	encoder.state.frame_block_overflow_num = 0;
	encoder.state.quant_scale_sum = 0;

	int frames_needed = (frame_size > 0.0) ? (int)ceil((double)video_sectors_per_block / frame_size) : 2;
	if (frames_needed < 2)
		frames_needed = 2;

	int sector_count = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; !decoder->end_of_input || encoder.state.frame_data_offset < encoder.state.frame_max_size; sector_count++) {
		if (check_cancel(hooks)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			return false;
		}

		ensure_av_data_ext(decoder, audio_samples_per_sector * args->audio_channels, frames_needed, cancel_fn, ud);
		if (decoder->cancelled || check_cancel(hooks)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			return false;
		}
		if (decoder->error_occurred) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "Error decoding input media");
			return false;
		}
		if (decoder->video_frame_count == 0 && encoder.state.frame_data_offset >= encoder.state.frame_max_size) {
			break;
		}

		uint8_t sector[PSX_CDROM_SECTOR_SIZE];
		memset(sector, 0, sizeof(sector));
		bool is_video_sector;

		if (audio_samples_per_sector == 0)
			is_video_sector = true;
		else if (args->flags & FLAG_STR_TRAILING_AUDIO)
			is_video_sector = (sector_count % interleave) < video_sectors_per_block;
		else
			is_video_sector = (sector_count % interleave) > 0;

		if (is_video_sector) {
			if (decoder->video_frame_count == 0 && encoder.state.frame_data_offset >= encoder.state.frame_max_size)
				break;
			init_sector_buffer_video(args, sector, sector_count);
			bool ok = true;
			int frames_used = encode_sector_str_checked(
				&encoder,
				args->format,
				(uint16_t)args->str_video_id,
				decoder->video_frames,
				sector,
				&ok
			);
			if (!ok) {
				free(encoder.state.frame_output);
				destroy_mdec_encoder(&encoder);
				set_fmt_error(hooks, "MDEC frame %d exceeded target sector budget", encoder.state.frame_index);
				return false;
			}
			if (args->format == FORMAT_STRCD) {
				psx_cdrom_calculate_checksums((psx_cdrom_sector_t *)sector, PSX_CDROM_SECTOR_TYPE_MODE2_FORM1);
			}
			retire_av_data(decoder, 0, frames_used);
		} else {
			int samples_length = decoder->audio_sample_count / args->audio_channels;
			if (samples_length > audio_samples_per_sector)
				samples_length = audio_samples_per_sector;

			if (!samples_length)
				video_sectors_per_block++;

			int length = psx_audio_xa_encode(
				xa_settings,
				&audio_state,
				decoder->audio_samples,
				samples_length,
				sector_count,
				sector
			);
			if (decoder->end_of_input)
				psx_audio_xa_encode_finalize(xa_settings, sector, length);

			retire_av_data(decoder, samples_length * args->audio_channels, 0);
		}

		if (fwrite(sector, (size_t)sector_size, 1, output) != 1) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "Write error encoding STR sector %d", sector_count);
			return false;
		}

		if (hooks && hooks->on_progress && (sector_count % 16 == 0)) {
			double avg_q = (encoder.state.frame_index > 0)
				? (double)encoder.state.quant_scale_sum / (double)encoder.state.frame_index
				: 0.0;
			double media_sec = (double)encoder.state.frame_index * (double)args->str_fps_den / (double)args->str_fps_num;
			hooks->on_progress(encoder.state.frame_index, sector_count + 1, media_sec, avg_q, hooks->user_data);
		}
	}

	if (hooks) {
		hooks->frames_or_blocks_written = encoder.state.frame_index;
		hooks->sectors_written = sector_count;
		hooks->avg_qscale = (encoder.state.frame_index > 0)
			? (double)encoder.state.quant_scale_sum / (double)encoder.state.frame_index
			: 0.0;
	}

	free(encoder.state.frame_output);
	destroy_mdec_encoder(&encoder);
	return true;
}

bool encode_file_strv_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	if (args->format == FORMAT_STRSPU) {
		set_fmt_error(hooks, "STRSPU (STR + interleaved SPU audio) is not implemented in upstream psxavenc-adp");
		return false;
	}

	mdec_encoder_t encoder;
	memset(&encoder, 0, sizeof(encoder));
	if (!init_mdec_encoder(&encoder, args->video_codec, decoder->video_width, decoder->video_height)) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Failed to initialize MDEC encoder");
		return false;
	}

	encoder.state.frame_block_base_overflow = (75 * args->str_cd_speed) * args->str_fps_den;
	encoder.state.frame_block_overflow_den = args->str_fps_num;
	double frame_size = (double)encoder.state.frame_block_base_overflow / (double)encoder.state.frame_block_overflow_den;

	int ceil_sectors = (int)ceil(frame_size);
	if (ceil_sectors < 1) ceil_sectors = 1;
	encoder.state.frame_output = malloc((size_t)2016 * (size_t)ceil_sectors);
	if (!encoder.state.frame_output) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Out of memory allocating STRV frame buffer");
		return false;
	}

	encoder.state.frame_index = 0;
	encoder.state.frame_data_offset = 0;
	encoder.state.frame_max_size = 0;
	encoder.state.frame_block_overflow_num = 0;
	encoder.state.quant_scale_sum = 0;

	int frames_needed = (frame_size > 0.0) ? (int)ceil(1.0 / frame_size) : 2;
	if (frames_needed < 2)
		frames_needed = 2;

	int sector_count = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; !decoder->end_of_input || encoder.state.frame_data_offset < encoder.state.frame_max_size; sector_count++) {
		if (check_cancel(hooks)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			return false;
		}

		ensure_av_data_ext(decoder, 0, frames_needed, cancel_fn, ud);
		if (decoder->cancelled || check_cancel(hooks)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			return false;
		}
		if (decoder->error_occurred) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "Error decoding input video");
			return false;
		}
		if (decoder->video_frame_count == 0 && encoder.state.frame_data_offset >= encoder.state.frame_max_size)
			break;

		uint8_t sector[2048];
		memset(sector, 0, sizeof(sector));
		bool ok = true;
		int frames_used = encode_sector_str_checked(
			&encoder,
			args->format,
			(uint16_t)args->str_video_id,
			decoder->video_frames,
			sector,
			&ok
		);
		if (!ok) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "MDEC frame %d exceeded STRV sector budget", encoder.state.frame_index);
			return false;
		}
		retire_av_data(decoder, 0, frames_used);

		if (fwrite(sector, sizeof(sector), 1, output) != 1) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "Write error encoding STRV sector %d", sector_count);
			return false;
		}

		if (hooks && hooks->on_progress && (sector_count % 16 == 0)) {
			double avg_q = (encoder.state.frame_index > 0)
				? (double)encoder.state.quant_scale_sum / (double)encoder.state.frame_index
				: 0.0;
			double media_sec = (double)encoder.state.frame_index * (double)args->str_fps_den / (double)args->str_fps_num;
			hooks->on_progress(encoder.state.frame_index, sector_count + 1, media_sec, avg_q, hooks->user_data);
		}
	}

	if (hooks) {
		hooks->frames_or_blocks_written = encoder.state.frame_index;
		hooks->sectors_written = sector_count;
		hooks->avg_qscale = (encoder.state.frame_index > 0)
			? (double)encoder.state.quant_scale_sum / (double)encoder.state.frame_index
			: 0.0;
	}

	free(encoder.state.frame_output);
	destroy_mdec_encoder(&encoder);
	return true;
}

bool encode_file_sbs_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	mdec_encoder_t encoder;
	memset(&encoder, 0, sizeof(encoder));
	if (!init_mdec_encoder(&encoder, args->video_codec, decoder->video_width, decoder->video_height)) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Failed to initialize MDEC encoder");
		return false;
	}

	int slot_size = args->alignment;
	if (slot_size < 12) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Invalid SBS alignment/frame size: %d", slot_size);
		return false;
	}

	encoder.state.frame_output = malloc((size_t)slot_size);
	if (!encoder.state.frame_output) {
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Out of memory allocating SBS frame buffer");
		return false;
	}
	encoder.state.frame_data_offset = 0;
	encoder.state.frame_max_size = slot_size;
	encoder.state.quant_scale_sum = 0;

	int frame_count = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; ensure_av_data_ext(decoder, 0, 1, cancel_fn, ud); frame_count++) {
		if (check_cancel(hooks)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			return false;
		}
		if (!encode_frame_bs_checked(&encoder, decoder->video_frames)) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "SBS frame %d failed to fit in %d bytes", frame_count + 1, slot_size);
			return false;
		}

		retire_av_data(decoder, 0, 1);
		if (fwrite(encoder.state.frame_output, (size_t)slot_size, 1, output) != 1) {
			free(encoder.state.frame_output);
			destroy_mdec_encoder(&encoder);
			set_fmt_error(hooks, "Write error encoding SBS frame %d", frame_count);
			return false;
		}

		if (hooks && hooks->on_progress && (frame_count % 4 == 0)) {
			double avg_q = (frame_count >= 0) ? (double)encoder.state.quant_scale_sum / (double)(frame_count + 1) : 0.0;
			double media_sec = (double)(frame_count + 1) * (double)args->str_fps_den / (double)args->str_fps_num;
			hooks->on_progress(frame_count + 1, frame_count + 1, media_sec, avg_q, hooks->user_data);
		}
	}

	if (decoder->cancelled || check_cancel(hooks)) {
		free(encoder.state.frame_output);
		destroy_mdec_encoder(&encoder);
		return false;
	}
	if (decoder->error_occurred) {
		free(encoder.state.frame_output);
		destroy_mdec_encoder(&encoder);
		set_fmt_error(hooks, "Error decoding input video");
		return false;
	}

	if (hooks) {
		hooks->frames_or_blocks_written = frame_count;
		hooks->sectors_written = frame_count;
		hooks->avg_qscale = (frame_count > 0) ? (double)encoder.state.quant_scale_sum / (double)frame_count : 0.0;
	}

	free(encoder.state.frame_output);
	destroy_mdec_encoder(&encoder);
	return true;
}

bool encode_file_adp_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks) {
	psx_audio_xa_settings_t xa_settings = args_to_libpsxav_xa_audio(args);
	int audio_samples_per_sector = (int)psx_audio_xa_get_samples_per_sector(xa_settings);
	int xa_sector_size = (int)psx_audio_xa_get_buffer_size_per_sector(xa_settings); // 2324

	psx_audio_encoder_state_t audio_state;
	memset(&audio_state, 0, sizeof(audio_state));

	if (fseek(output, ADP_AIFF_HEADER_SIZE, SEEK_SET) != 0) {
		set_fmt_error(hooks, "Failed to reserve ADP AIFF header");
		return false;
	}

	int sector_count = 0;
	uint32_t total_sample_frames = 0;
	bool (*cancel_fn)(void *) = hooks ? hooks->is_cancelled : NULL;
	void *ud = hooks ? hooks->user_data : NULL;

	for (; ensure_av_data_ext(decoder, audio_samples_per_sector * args->audio_channels, 0, cancel_fn, ud); sector_count++) {
		if (check_cancel(hooks)) return false;

		int samples_length = decoder->audio_sample_count / args->audio_channels;
		if (samples_length > audio_samples_per_sector)
			samples_length = audio_samples_per_sector;

		uint8_t sector[2324];
		int length = psx_audio_xa_encode(
			xa_settings,
			&audio_state,
			decoder->audio_samples,
			samples_length,
			0,
			sector
		);
		total_sample_frames += (uint32_t)samples_length;

		retire_av_data(decoder, samples_length * args->audio_channels, 0);
		if (fwrite(sector, (size_t)length, 1, output) != 1) {
			set_fmt_error(hooks, "Write error encoding ADP block %d", sector_count);
			return false;
		}

		if (hooks && hooks->on_progress && (sector_count % 8 == 0)) {
			hooks->on_progress(
				sector_count + 1,
				sector_count + 1,
				(double)total_sample_frames / (double)args->audio_frequency,
				0.0,
				hooks->user_data
			);
		}
	}

	if (decoder->cancelled || check_cancel(hooks)) return false;
	if (decoder->error_occurred) {
		set_fmt_error(hooks, "Error decoding input audio stream");
		return false;
	}

	uint32_t apcm_data_size = (uint32_t)sector_count * (uint32_t)xa_sector_size;
	if (!write_adp_header(args, output, total_sample_frames, apcm_data_size, hooks))
		return false;

	if (hooks) {
		hooks->frames_or_blocks_written = sector_count;
		hooks->sectors_written = sector_count;
	}
	return true;
}

void encode_file_xa(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_xa_ext(args, decoder, output, NULL);
}

void encode_file_spu(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_spu_ext(args, decoder, output, NULL);
}

void encode_file_spui(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_spui_ext(args, decoder, output, NULL);
}

void encode_file_str(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_str_ext(args, decoder, output, NULL);
}

void encode_file_strspu(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_strv_ext(args, decoder, output, NULL);
}

void encode_file_sbs(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_sbs_ext(args, decoder, output, NULL);
}

void encode_file_adp(const args_t *args, decoder_t *decoder, FILE *output) {
	(void)encode_file_adp_ext(args, decoder, output, NULL);
}
