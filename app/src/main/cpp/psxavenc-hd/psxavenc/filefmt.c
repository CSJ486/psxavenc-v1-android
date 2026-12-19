/*
 * ANDROID-PORT: Altered for Android port of ggieggie/psxavenc-hd.
 * This is NOT the original upstream source; changes are marked with
 * "// ANDROID-PORT:" comments (fixes U1, U2, U3, U4, U5, U6, U7, U20, N2, N3, N6, N7, N8, N15, N16, N19, N22, N24).
 */
/*
psxavenc: MDEC video + SPU/XA-ADPCM audio encoder frontend

Copyright (c) 2019, 2020 Adrian "asie" Siekierka
Copyright (c) 2019 Ben "GreaseMonkey" Russell
Copyright (c) 2023 spicyjpeg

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

#include "common.h"
#include "libpsxav.h"
#include <errno.h>

// ANDROID-PORT: Monotonic microsecond clock and throttled progress callback [N7]
static int64_t get_monotonic_us(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
	{
		return 0;
	}
	return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000L);
}

void psxavenc_emit_progress(settings_t *settings, int stage, bool force)
{
	if (settings == NULL)
	{
		return;
	}
	int64_t now_us = get_monotonic_us();
	if (settings->start_monotonic_us == 0)
	{
		settings->start_monotonic_us = now_us;
	}
	if (!force && settings->last_progress_us > 0 && (now_us - settings->last_progress_us) < 100000LL)
	{
		return;
	}
	settings->last_progress_us = now_us;

	if (settings->hooks != NULL && settings->hooks->on_progress != NULL)
	{
		psxavenc_progress_t p;
		memset(&p, 0, sizeof(p));
		p.stage = stage;
		p.media_time_us = settings->last_media_time_us;
		p.duration_us = settings->container_duration_us;
		p.frames_decoded = settings->frames_decoded;
		p.frames_dropped = settings->frames_dropped;
		p.frames_duplicated = settings->frames_duplicated;
		p.frames_encoded = settings->frames_encoded;
		p.sectors_written = settings->sectors_written;
		p.bytes_written = settings->bytes_written;
		p.avg_quant_scale = settings->state_vid.frame_index > 0
			? (double)settings->state_vid.quant_scale_sum / (double)settings->state_vid.frame_index
			: 0.0;
		p.elapsed_us = now_us - settings->start_monotonic_us;
		settings->hooks->on_progress(&p, settings->hooks->user_data);
	}
}

// ANDROID-PORT: Checked fwrite / fseek helpers [U6][N2][N3]
static bool checked_fwrite(const void *ptr, size_t size, size_t count, FILE *output,
                           settings_t *settings, const char *stage, int sector_idx)
{
	if (size == 0 || count == 0)
	{
		return true;
	}
	clearerr(output);
	size_t written = fwrite(ptr, size, count, output);
	if (written != count)
	{
		int e = errno ? errno : EIO;
		settings->abort_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(settings->err, PSXAVENC_IO_ERROR, stage,
		                   settings->state_vid.frame_index, sector_idx, e, 0,
		                   "Write failed at sector %d (%s)", sector_idx, strerror(e));
		return false;
	}
	settings->bytes_written += (int64_t)(size * count);
	return true;
}

static bool checked_fseek(FILE *output, long offset, int whence,
                          settings_t *settings, const char *stage, int sector_idx)
{
	if (fseek(output, offset, whence) != 0)
	{
		int e = errno ? errno : EIO;
		settings->abort_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(settings->err, PSXAVENC_IO_ERROR, stage,
		                   settings->state_vid.frame_index, sector_idx, e, 0,
		                   "Seek failed (%s)", strerror(e));
		return false;
	}
	return true;
}

// ANDROID-PORT: Finalize only the true last audio sector via seek-back + Form 2 EDC recompute [U3][N22]
static bool finalize_last_audio_sector(settings_t *settings, FILE *output, psx_audio_xa_settings_t xa_settings, int sector_size)
{
	if (!settings->has_last_audio_sector || settings->last_audio_sector_offset < 0)
	{
		return true;
	}
	long end_pos = ftell(output);
	if (end_pos < 0)
	{
		int e = errno ? errno : EIO;
		settings->abort_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(settings->err, PSXAVENC_IO_ERROR, "finalize_audio_eof", -1, -1, e, 0,
		                   "ftell failed (%s)", strerror(e));
		return false;
	}
	if (!checked_fseek(output, settings->last_audio_sector_offset, SEEK_SET, settings, "finalize_audio_eof", -1))
	{
		return false;
	}
	uint8_t sec[2352];
	if (fread(sec, (size_t)sector_size, 1, output) != 1)
	{
		int e = errno ? errno : EIO;
		settings->abort_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(settings->err, PSXAVENC_IO_ERROR, "finalize_audio_eof", -1, -1, e, 0,
		                   "Failed reading last audio sector for EOF flag (%s)", strerror(e));
		return false;
	}
	psx_audio_xa_encode_finalize(xa_settings, sec, sector_size);
	if (!checked_fseek(output, settings->last_audio_sector_offset, SEEK_SET, settings, "finalize_audio_eof", -1))
	{
		return false;
	}
	if (fwrite(sec, (size_t)sector_size, 1, output) != 1)
	{
		int e = errno ? errno : EIO;
		settings->abort_status = PSXAVENC_IO_ERROR;
		psxavenc_error_set(settings->err, PSXAVENC_IO_ERROR, "finalize_audio_eof", -1, -1, e, 0,
		                   "Failed rewriting last audio sector (%s)", strerror(e));
		return false;
	}
	if (!checked_fseek(output, end_pos, SEEK_SET, settings, "finalize_audio_eof", -1))
	{
		return false;
	}
	return true;
}

static time_t get_elapsed_time(settings_t *settings)
{
	if (!settings->show_progress)
	{
		return 0;
	}
	time_t t = time(NULL) - settings->start_time;
	if (t <= settings->last_progress_update)
	{
		return 0;
	}
	settings->last_progress_update = t;
	return t;
}

static psx_audio_xa_settings_t settings_to_libpsxav_xa_audio(settings_t *settings)
{
	psx_audio_xa_settings_t new_settings;
	new_settings.bits_per_sample = settings->bits_per_sample;
	new_settings.frequency = settings->frequency;
	new_settings.stereo = settings->channels == 2;
	new_settings.file_number = settings->file_number;
	new_settings.channel_number = settings->channel_number;

	switch (settings->format)
	{
	case FORMAT_XA:
	case FORMAT_STR2:
		new_settings.format = PSX_AUDIO_XA_FORMAT_XA;
		break;
	default:
		new_settings.format = PSX_AUDIO_XA_FORMAT_XACD;
		break;
	}

	return new_settings;
}

void write_vag_header(int size_per_channel, uint8_t *header, settings_t *settings)
{
	header[0x00] = 'V';
	header[0x01] = 'A';
	header[0x02] = 'G';
	header[0x03] = settings->interleave ? 'i' : 'p';

	header[0x04] = 0x00;
	header[0x05] = 0x00;
	header[0x06] = 0x00;
	header[0x07] = 0x20;

	header[0x08] = (uint8_t)settings->interleave;
	header[0x09] = (uint8_t)(settings->interleave >> 8);
	header[0x0a] = (uint8_t)(settings->interleave >> 16);
	header[0x0b] = (uint8_t)(settings->interleave >> 24);

	header[0x0c] = (uint8_t)(size_per_channel >> 24);
	header[0x0d] = (uint8_t)(size_per_channel >> 16);
	header[0x0e] = (uint8_t)(size_per_channel >> 8);
	header[0x0f] = (uint8_t)size_per_channel;

	header[0x10] = (uint8_t)(settings->frequency >> 24);
	header[0x11] = (uint8_t)(settings->frequency >> 16);
	header[0x12] = (uint8_t)(settings->frequency >> 8);
	header[0x13] = (uint8_t)settings->frequency;

	header[0x1e] = (uint8_t)settings->channels;
	header[0x1f] = 0x00;

	memset(header + 0x20, 0, 16);
}

void encode_file_spu(settings_t *settings, FILE *output)
{
	psx_audio_encoder_channel_state_t audio_state;
	int audio_samples_per_block = psx_audio_spu_get_samples_per_block();
	int block_size = psx_audio_spu_get_buffer_size_per_block();
	uint8_t buffer[16];
	int block_count;

	memset(&audio_state, 0, sizeof(psx_audio_encoder_channel_state_t));

	if (settings->format == FORMAT_VAG)
	{
		if (!checked_fseek(output, 48, SEEK_SET, settings, "spu_header_seek", 0))
		{
			return;
		}
	}

	for (block_count = 0; ensure_av_data(settings, audio_samples_per_block, 0); block_count++)
	{
		if (psxavenc_is_cancelled())
		{
			settings->abort_status = PSXAVENC_CANCELLED;
			psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_spu", -1, block_count, 0, 0, "Cancelled by user");
			return;
		}
		int samples_length = settings->audio_sample_count;
		if (samples_length > audio_samples_per_block)
			samples_length = audio_samples_per_block;

		int length = psx_audio_spu_encode(&audio_state, settings->audio_samples, samples_length, 1, buffer);
		if (!retire_av_data(settings, samples_length, 0))
		{
			return;
		}
		if (settings->end_of_input && settings->audio_sample_count == 0)
		{
			buffer[1] |= settings->loop ? PSX_AUDIO_SPU_LOOP_REPEAT : PSX_AUDIO_SPU_LOOP_END;
		}

		if (!checked_fwrite(buffer, (size_t)length, 1, output, settings, "encode_spu", block_count))
		{
			return;
		}
		settings->sectors_written += 1;
		settings->audio_sectors_written += 1;
		psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);

		time_t t = get_elapsed_time(settings);
		if (t && settings->cli_mode)
		{
			fprintf(stderr, "\rBlock: %6d | Encoding speed: %5.2fx",
							block_count,
							(double)(block_count * audio_samples_per_block) / (double)(settings->frequency * t));
		}
	}
	if (settings->abort_status != PSXAVENC_OK)
	{
		return;
	}

	if (settings->format == FORMAT_VAG)
	{
		uint8_t header[48];
		memset(header, 0, 48);
		write_vag_header(block_count * block_size, header, settings);
		if (!checked_fseek(output, 0, SEEK_SET, settings, "spu_header", 0))
		{
			return;
		}
		if (!checked_fwrite(header, 48, 1, output, settings, "spu_header", 0))
		{
			return;
		}
	}
	psxavenc_emit_progress(settings, PSXAVENC_STAGE_FINALIZING, true);
}

void encode_file_spu_interleaved(settings_t *settings, FILE *output)
{
	int audio_state_size = sizeof(psx_audio_encoder_channel_state_t) * settings->channels;

	int buffer_size = settings->interleave + settings->alignment - 1;
	buffer_size -= buffer_size % settings->alignment;
	int header_size = 48 + settings->alignment - 1;
	header_size -= header_size % settings->alignment;

	psx_audio_encoder_channel_state_t *audio_state = malloc((size_t)audio_state_size);
	uint8_t *buffer = malloc((size_t)buffer_size);
	// ANDROID-PORT: Check malloc results [U6][N2]
	if (audio_state == NULL || buffer == NULL)
	{
		free(audio_state);
		free(buffer);
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "encode_spui", -1, -1, ENOMEM, 0,
		                   "Failed to allocate interleaved SPU buffers");
		return;
	}

	int audio_samples_per_block = psx_audio_spu_get_samples_per_block();
	int block_size = psx_audio_spu_get_buffer_size_per_block();
	int audio_samples_per_chunk = settings->interleave / block_size * audio_samples_per_block;
	int chunk_count;

	memset(audio_state, 0, (size_t)audio_state_size);

	if (settings->format == FORMAT_VAGI)
	{
		if (!checked_fseek(output, header_size, SEEK_SET, settings, "spui_header_seek", 0))
		{
			goto cleanup;
		}
	}

	for (chunk_count = 0; ensure_av_data(settings, audio_samples_per_chunk * settings->channels, 0); chunk_count++)
	{
		if (psxavenc_is_cancelled())
		{
			settings->abort_status = PSXAVENC_CANCELLED;
			psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_spui", -1, chunk_count, 0, 0, "Cancelled by user");
			goto cleanup;
		}
		int samples_length = settings->audio_sample_count / settings->channels;
		if (samples_length > audio_samples_per_chunk)
			samples_length = audio_samples_per_chunk;

		bool is_final_chunk = settings->end_of_input && ((settings->audio_sample_count - samples_length * settings->channels) <= 0);
		for (int ch = 0; ch < settings->channels; ch++)
		{
			memset(buffer, 0, (size_t)buffer_size);
			int length = psx_audio_spu_encode(audio_state + ch, settings->audio_samples + ch, samples_length, settings->channels, buffer);
			if (length)
			{
				if (settings->loop)
				{
					buffer[length - block_size + 1] |= PSX_AUDIO_SPU_LOOP_REPEAT;
				}
				if (is_final_chunk)
				{
					buffer[length - block_size + 1] |= PSX_AUDIO_SPU_LOOP_END;
				}
			}

			if (!checked_fwrite(buffer, (size_t)buffer_size, 1, output, settings, "encode_spui", chunk_count))
			{
				goto cleanup;
			}
			settings->sectors_written += 1;
			settings->audio_sectors_written += 1;
			psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);

			time_t t = get_elapsed_time(settings);
			if (t && settings->cli_mode)
			{
				fprintf(stderr, "\rChunk: %6d | Encoding speed: %5.2fx",
								chunk_count,
								(double)(chunk_count * audio_samples_per_chunk) / (double)(settings->frequency * t));
			}
		}

		if (!retire_av_data(settings, samples_length * settings->channels, 0))
		{
			goto cleanup;
		}
	}
	if (settings->abort_status != PSXAVENC_OK)
	{
		goto cleanup;
	}

	if (settings->format == FORMAT_VAGI)
	{
		uint8_t *header = malloc((size_t)header_size);
		if (header == NULL)
		{
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "spui_header", -1, -1, ENOMEM, 0,
			                   "Failed to allocate VAGI header");
			goto cleanup;
		}
		memset(header, 0, (size_t)header_size);
		write_vag_header(chunk_count * settings->interleave, header, settings);
		if (!checked_fseek(output, 0, SEEK_SET, settings, "spui_header", 0) ||
		    !checked_fwrite(header, (size_t)header_size, 1, output, settings, "spui_header", 0))
		{
			free(header);
			goto cleanup;
		}
		free(header);
	}
	psxavenc_emit_progress(settings, PSXAVENC_STAGE_FINALIZING, true);

cleanup:
	free(audio_state);
	free(buffer);
}

void encode_file_xa(settings_t *settings, FILE *output)
{
	psx_audio_xa_settings_t xa_settings = settings_to_libpsxav_xa_audio(settings);
	psx_audio_encoder_state_t audio_state;
	int audio_samples_per_sector = psx_audio_xa_get_samples_per_sector(xa_settings);
	int sector_size = (int)psx_audio_xa_get_buffer_size_per_sector(xa_settings);
	uint8_t buffer[2352];

	memset(&audio_state, 0, sizeof(psx_audio_encoder_state_t));
	settings->has_last_audio_sector = false;
	settings->last_audio_sector_offset = -1;

	for (int j = 0; ensure_av_data(settings, audio_samples_per_sector * settings->channels, 0); j++)
	{
		if (psxavenc_is_cancelled())
		{
			settings->abort_status = PSXAVENC_CANCELLED;
			psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_xa", -1, j, 0, 0, "Cancelled by user");
			return;
		}
		int samples_length = settings->audio_sample_count / settings->channels;
		if (samples_length > audio_samples_per_sector)
			samples_length = audio_samples_per_sector;
		int length = psx_audio_xa_encode(xa_settings, &audio_state, settings->audio_samples, samples_length, buffer);

		if (settings->format == FORMAT_XACD)
		{
			int t = j + 75 * 2;
			buffer[0x00C] = ((t / 75 / 60) % 10) | (((t / 75 / 60) / 10) << 4);
			buffer[0x00D] = (((t / 75) % 60) % 10) | ((((t / 75) % 60) / 10) << 4);
			buffer[0x00E] = ((t % 75) % 10) | (((t % 75) / 10) << 4);
		}

		if (!retire_av_data(settings, samples_length * settings->channels, 0))
		{
			return;
		}
		long pos = ftell(output);
		if (pos >= 0 && length == sector_size)
		{
			settings->last_audio_sector_offset = pos;
			settings->has_last_audio_sector = true;
		}
		if (!checked_fwrite(buffer, (size_t)length, 1, output, settings, "encode_xa", j))
		{
			return;
		}
		settings->sectors_written += 1;
		settings->audio_sectors_written += 1;
		psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);

		time_t t = get_elapsed_time(settings);
		if (t && settings->cli_mode)
		{
			fprintf(stderr, "\rLBA: %6d | Encoding speed: %5.2fx",
							j,
							(double)(j * audio_samples_per_sector) / (double)(settings->frequency * t));
		}
	}
	if (settings->abort_status != PSXAVENC_OK)
	{
		return;
	}
	// ANDROID-PORT: Flag only the true final audio sector after the loop [U3][N22]
	if (!finalize_last_audio_sector(settings, output, xa_settings, sector_size))
	{
		return;
	}
	psxavenc_emit_progress(settings, PSXAVENC_STAGE_FINALIZING, true);
}

// ANDROID-PORT: Helper for writing a single STR audio sector with silent-sector fallback [U2][U3][U7][N16][N22]
static bool write_str_audio_sector(settings_t *settings, FILE *output, psx_audio_xa_settings_t xa_settings,
                                   psx_audio_encoder_state_t *audio_state, int audio_samples_per_sector,
                                   int sector_size, int sector_idx)
{
	uint8_t buffer[2352];
	int samples_length = settings->audio_sample_count / settings->channels;
	if (samples_length > audio_samples_per_sector)
	{
		samples_length = audio_samples_per_sector;
	}

	int length = 0;
	if (samples_length > 0)
	{
		length = psx_audio_xa_encode(xa_settings, audio_state,
		                             settings->audio_samples, samples_length, buffer);
		if (!retire_av_data(settings, samples_length * settings->channels, 0))
		{
			return false;
		}
	}
	else
	{
		// ANDROID-PORT: Audio exhausted while video continues -> encode silent sector instead of stale buffer [U7][N16]
		size_t silence_samples = (size_t)audio_samples_per_sector * (size_t)settings->channels;
		int16_t *silence = calloc(silence_samples > 0 ? silence_samples : 1u, sizeof(int16_t));
		if (silence == NULL)
		{
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "encode_str_audio",
			                   settings->state_vid.frame_index, sector_idx, ENOMEM, 0,
			                   "Failed to allocate silent audio sector buffer");
			return false;
		}
		length = psx_audio_xa_encode(xa_settings, audio_state, silence, audio_samples_per_sector, buffer);
		free(silence);
	}

	if (length != sector_size)
	{
		settings->abort_status = PSXAVENC_INTERNAL;
		psxavenc_error_set(settings->err, PSXAVENC_INTERNAL, "encode_str_audio",
		                   settings->state_vid.frame_index, sector_idx, 0, 0,
		                   "Unexpected audio sector length %d (expected %d)", length, sector_size);
		return false;
	}

	if (settings->format == FORMAT_STR2CD)
	{
		int t = sector_idx + 75 * 2;
		buffer[0x00C] = (uint8_t)(((t / 75 / 60) % 10) | (((t / 75 / 60) / 10) << 4));
		buffer[0x00D] = (uint8_t)((((t / 75) % 60) % 10) | ((((t / 75) % 60) / 10) << 4));
		buffer[0x00E] = (uint8_t)(((t % 75) % 10) | (((t % 75) / 10) << 4));
		// ANDROID-PORT: Do NOT call calculate_edc_data() on Form 2 audio sectors [U2][N15]
	}

	long pos = ftell(output);
	if (pos >= 0)
	{
		settings->last_audio_sector_offset = pos;
		settings->has_last_audio_sector = true;
	}
	if (!checked_fwrite(buffer, (size_t)sector_size, 1, output, settings, "encode_str_audio", sector_idx))
	{
		return false;
	}
	settings->sectors_written += 1;
	settings->audio_sectors_written += 1;
	return true;
}

// ANDROID-PORT: Helper for writing a single STR video sector with U1/U4/U5/N15 fixes
static bool write_str_video_sector(settings_t *settings, FILE *output, int sector_size, int sector_idx)
{
	uint8_t buffer[2352];
	init_sector_buffer_video(buffer, settings);

	if (settings->state_vid.frame_data_offset >= settings->state_vid.bytes_used)
	{
		settings->state_vid.frame_index++;
		if (!encode_frame_bs_checked(settings->video_frames, settings))
		{
			return false;
		}
		settings->state_vid.frame_data_offset = 0;
	}

	size_t remaining = 0;
	if (settings->state_vid.bytes_used > settings->state_vid.frame_data_offset)
	{
		remaining = (size_t)(settings->state_vid.bytes_used - settings->state_vid.frame_data_offset);
	}
	if (remaining > 2016)
	{
		remaining = 2016;
	}

	// ANDROID-PORT: Clear only the 32-byte STR header at headerOffset, preserving sync/MSF/mode/subheader for STR2CD [U1][N15]
	int headerOffset = (settings->format == FORMAT_STR2CD) ? 0x018 : 0x008;
	memset(buffer + headerOffset, 0, 32);

	int chunk_index = (int)(settings->state_vid.frame_data_offset / 2016);
	int chunk_count = (settings->state_vid.bytes_used + 2015) / 2016;
	if (chunk_count > 65535)
	{
		psxavenc_log_emit(PSXAVENC_LOG_ERROR,
		                  "Error: chunk_count (%d) exceeds 65535 on frame %d; frame is too large! Use a smaller -s resolution.",
		                  chunk_count, settings->state_vid.frame_index);
		settings->abort_status = PSXAVENC_FRAME_TOO_LARGE;
		psxavenc_error_set(settings->err, PSXAVENC_FRAME_TOO_LARGE, "encode_str_video",
		                   settings->state_vid.frame_index, sector_idx, 0, 0,
		                   "Frame %d chunk_count (%d) exceeds 65535; choose a smaller -s resolution",
		                   settings->state_vid.frame_index, chunk_count);
		return false;
	}

	// STRv2 signature
	buffer[headerOffset + 0] = 0x60;
	buffer[headerOffset + 1] = 0x01;

	// Chunk type = MDEC data
	buffer[headerOffset + 2] = 0x01;
	buffer[headerOffset + 3] = 0x80;

	// Chunk index / chunk count
	buffer[headerOffset + 4] = (uint8_t)(chunk_index & 0xFF);
	buffer[headerOffset + 5] = (uint8_t)((chunk_index >> 8) & 0xFF);
	buffer[headerOffset + 6] = (uint8_t)(chunk_count & 0xFF);
	buffer[headerOffset + 7] = (uint8_t)((chunk_count >> 8) & 0xFF);

	// Frame index (32-bit LE)
	int fi = settings->state_vid.frame_index;
	buffer[headerOffset + 8] = (uint8_t)(fi & 0xFF);
	buffer[headerOffset + 9] = (uint8_t)((fi >> 8) & 0xFF);
	buffer[headerOffset + 10] = (uint8_t)((fi >> 16) & 0xFF);
	buffer[headerOffset + 11] = (uint8_t)((fi >> 24) & 0xFF);

	// ANDROID-PORT: Write demuxed frame size (+0x0C) and 8-byte BS header copy (+0x14..+0x1B) [U4][N15]
	uint32_t demuxed_bytes = (uint32_t)settings->state_vid.bytes_used;
	buffer[headerOffset + 0x0C] = (uint8_t)(demuxed_bytes & 0xFFu);
	buffer[headerOffset + 0x0D] = (uint8_t)((demuxed_bytes >> 8) & 0xFFu);
	buffer[headerOffset + 0x0E] = (uint8_t)((demuxed_bytes >> 16) & 0xFFu);
	buffer[headerOffset + 0x0F] = (uint8_t)((demuxed_bytes >> 24) & 0xFFu);
	memcpy(buffer + headerOffset + 0x14, settings->state_vid.frame_output, 8);

	// Width / Height
	buffer[headerOffset + 0x10] = (uint8_t)(settings->video_width & 0xFF);
	buffer[headerOffset + 0x11] = (uint8_t)((settings->video_width >> 8) & 0xFF);
	buffer[headerOffset + 0x12] = (uint8_t)(settings->video_height & 0xFF);
	buffer[headerOffset + 0x13] = (uint8_t)((settings->video_height >> 8) & 0xFF);

	if (remaining > 0)
	{
		memcpy(
			buffer + headerOffset + 0x20,
			settings->state_vid.frame_output + settings->state_vid.frame_data_offset,
			remaining);
	}
	if (remaining < 2016)
	{
		memset(buffer + headerOffset + 0x20 + remaining, 0, 2016 - remaining);
	}

	settings->state_vid.frame_data_offset += (int)remaining;

	if (settings->format == FORMAT_STR2CD)
	{
		int t = sector_idx + 75 * 2;
		buffer[0x00C] = (uint8_t)(((t / 75 / 60) % 10) | (((t / 75 / 60) / 10) << 4));
		buffer[0x00D] = (uint8_t)((((t / 75) % 60) % 10) | ((((t / 75) % 60) / 10) << 4));
		buffer[0x00E] = (uint8_t)(((t % 75) % 10) | (((t % 75) / 10) << 4));
		calculate_edc_data(buffer);
	}

	if (!checked_fwrite(buffer, (size_t)sector_size, 1, output, settings, "encode_str_video", sector_idx))
	{
		return false;
	}
	settings->sectors_written += 1;
	settings->video_sectors_written += 1;
	return true;
}

void encode_file_str(settings_t *settings, FILE *output)
{
	psx_audio_xa_settings_t xa_settings = settings_to_libpsxav_xa_audio(settings);
	psx_audio_encoder_state_t audio_state;
	int sector_size = (int)psx_audio_xa_get_buffer_size_per_sector(xa_settings);
	int audio_samples_per_sector;

	int interleave;
	int video_sectors_per_block;
	if (settings->decoder_state_av.audio_stream)
	{
		audio_samples_per_sector = (int)psx_audio_xa_get_samples_per_sector(xa_settings);
		interleave = (int)psx_audio_xa_get_sector_interleave(xa_settings) * settings->cd_speed;
		video_sectors_per_block = interleave - 1;
	}
	else
	{
		audio_samples_per_sector = 0;
		interleave = 1;
		video_sectors_per_block = 1;
	}

	if (!settings->quiet)
	{
		if (settings->time_proportional_audio && settings->decoder_state_av.audio_stream)
		{
			psxavenc_log_emit(PSXAVENC_LOG_INFO, "Interleave: time-proportional audio scheduling (N19)");
		}
		else
		{
			psxavenc_log_emit(PSXAVENC_LOG_INFO, "Interleave: %d/%d audio, %d/%d video",
			                  interleave - video_sectors_per_block, interleave, video_sectors_per_block, interleave);
		}
	}

	memset(&audio_state, 0, sizeof(psx_audio_encoder_state_t));
	settings->has_last_audio_sector = false;
	settings->last_audio_sector_offset = -1;

	const size_t BIG_FRAME_BUFFER_SIZE = 10 * 1024 * 1024;
	settings->state_vid.frame_output = (uint8_t *)malloc(BIG_FRAME_BUFFER_SIZE);
	if (!settings->state_vid.frame_output)
	{
		psxavenc_log_emit(PSXAVENC_LOG_ERROR, "Failed to allocate large frame buffer.");
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "encode_str_alloc", -1, -1, ENOMEM, 0,
		                   "Failed to allocate 10 MB MDEC frame buffer");
		return;
	}

	settings->state_vid.frame_index = 0;
	settings->state_vid.frame_data_offset = 0;
	settings->state_vid.frame_max_size = (int)BIG_FRAME_BUFFER_SIZE;
	settings->state_vid.frame_block_base_overflow = 0;
	settings->state_vid.frame_block_overflow_num = 0;
	settings->state_vid.frame_block_overflow_den = 1;
	settings->state_vid.quant_scale_sum = 0;
	settings->state_vid.bytes_used = 0;

	int j = 0;

	if (settings->time_proportional_audio && settings->decoder_state_av.audio_stream)
	{
		// ANDROID-PORT: Optional time-proportional audio scheduling [N19]
		while (1)
		{
			if (psxavenc_is_cancelled())
			{
				settings->abort_status = PSXAVENC_CANCELLED;
				psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_str", settings->state_vid.frame_index, j, 0, 0,
				                   "Cancelled by user");
				goto cleanup;
			}
			if (!ensure_av_data(settings, 0, 1))
			{
				if (settings->abort_status != PSXAVENC_OK)
				{
					goto cleanup;
				}
				if (settings->end_of_input && settings->video_frame_count < 1 &&
				    settings->state_vid.frame_data_offset >= settings->state_vid.bytes_used)
				{
					break;
				}
			}

			if (settings->video_frame_count >= 1 || settings->state_vid.frame_data_offset < settings->state_vid.bytes_used)
			{
				do
				{
					if (!write_str_video_sector(settings, output, sector_size, j))
					{
						goto cleanup;
					}
					j++;
					psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);
				} while (settings->state_vid.frame_data_offset < settings->state_vid.bytes_used);
			}

			double video_time_sec = (double)settings->frames_encoded * (double)settings->video_fps_den / (double)settings->video_fps_num;
			double audio_sec_per_sector = (double)audio_samples_per_sector / (double)settings->frequency;
			while ((double)(settings->audio_sectors_written + 1) * audio_sec_per_sector <= video_time_sec + 1e-9)
			{
				if (!ensure_av_data(settings, audio_samples_per_sector * settings->channels, 0))
				{
					if (settings->abort_status != PSXAVENC_OK)
					{
						goto cleanup;
					}
				}
				if (settings->audio_sample_count < 1 && settings->end_of_input)
				{
					break;
				}
				if (!write_str_audio_sector(settings, output, xa_settings, &audio_state,
				                            audio_samples_per_sector, sector_size, j))
				{
					goto cleanup;
				}
				j++;
				psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);
			}

			if (settings->end_of_input && settings->video_frame_count < 1 &&
			    settings->state_vid.frame_data_offset >= settings->state_vid.bytes_used)
			{
				break;
			}
		}
	}
	else
	{
		while (1)
		{
			if (psxavenc_is_cancelled())
			{
				settings->abort_status = PSXAVENC_CANCELLED;
				psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_str", settings->state_vid.frame_index, j, 0, 0,
				                   "Cancelled by user");
				goto cleanup;
			}

			// ANDROID-PORT: Patch D & F - fall back to video-only ensure_av_data when audio runs out and check video_frame_count < 1 [U20][N24]
			if (!ensure_av_data(settings, audio_samples_per_sector * settings->channels, 1))
			{
				if (settings->abort_status != PSXAVENC_OK)
				{
					goto cleanup;
				}
				if (!ensure_av_data(settings, 0, 1))
				{
					if (settings->abort_status != PSXAVENC_OK)
					{
						goto cleanup;
					}
					if (settings->end_of_input && settings->video_frame_count < 1 &&
					    settings->state_vid.frame_data_offset >= settings->state_vid.bytes_used)
					{
						break;
					}
				}
			}

			if ((j % interleave) < video_sectors_per_block)
			{
				if (!write_str_video_sector(settings, output, sector_size, j))
				{
					goto cleanup;
				}
			}
			else
			{
				if (!write_str_audio_sector(settings, output, xa_settings, &audio_state,
				                            audio_samples_per_sector, sector_size, j))
				{
					goto cleanup;
				}
			}

			j++;
			psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);

			// ANDROID-PORT: Require video_frame_count < 1 before exiting loop [U20][N24]
			if (settings->end_of_input && settings->video_frame_count < 1 &&
			    (settings->state_vid.frame_data_offset >= settings->state_vid.bytes_used))
			{
				break;
			}

			time_t t = get_elapsed_time(settings);
			if (t && settings->cli_mode)
			{
				double avg_q = 0.0;
				if (settings->state_vid.frame_index > 0)
				{
					avg_q = (double)settings->state_vid.quant_scale_sum / (double)settings->state_vid.frame_index;
				}

				fprintf(stderr,
								"\rFrame: %4d | LBA: %6d | Avg. q. scale: %5.2f | Encoding speed: %5.2fx",
								settings->state_vid.frame_index,
								j,
								avg_q,
								(double)(settings->state_vid.frame_index * settings->video_fps_den) / (double)(t * settings->video_fps_num));
			}
		}
	}

	// ANDROID-PORT: Flag only the true final audio sector after the loop [U3][N22]
	if (!finalize_last_audio_sector(settings, output, xa_settings, sector_size))
	{
		goto cleanup;
	}
	psxavenc_emit_progress(settings, PSXAVENC_STAGE_FINALIZING, true);

cleanup:
	free(settings->state_vid.frame_output);
	settings->state_vid.frame_output = NULL;

	if (settings->show_progress && settings->cli_mode && settings->abort_status == PSXAVENC_OK)
	{
		fprintf(stderr, "\nDone.\n");
	}
}

void encode_file_sbs(settings_t *settings, FILE *output)
{
	settings->state_vid.frame_output = malloc((size_t)settings->alignment);
	if (!settings->state_vid.frame_output)
	{
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "encode_sbs", -1, -1, ENOMEM, 0,
		                   "Failed to allocate SBS2 frame buffer");
		return;
	}
	settings->state_vid.frame_data_offset = 0;
	settings->state_vid.frame_max_size = settings->alignment;
	settings->state_vid.quant_scale_sum = 0;

	for (int j = 0; ensure_av_data(settings, 0, 1); j++)
	{
		if (psxavenc_is_cancelled())
		{
			settings->abort_status = PSXAVENC_CANCELLED;
			psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "encode_sbs", j, j, 0, 0, "Cancelled by user");
			break;
		}
		settings->state_vid.frame_index = j + 1;
		if (!encode_frame_bs_checked(settings->video_frames, settings))
		{
			break;
		}
		if (!checked_fwrite(settings->state_vid.frame_output, (size_t)settings->alignment, 1, output, settings, "encode_sbs", j))
		{
			break;
		}
		settings->sectors_written += 1;
		settings->video_sectors_written += 1;
		psxavenc_emit_progress(settings, PSXAVENC_STAGE_ENCODING, false);

		time_t t = get_elapsed_time(settings);
		if (t && settings->cli_mode && j > 0)
		{
			fprintf(stderr, "\rFrame: %4d | Avg. q. scale: %5.2f | Encoding speed: %5.2fx",
							j,
							(double)settings->state_vid.quant_scale_sum / (double)j,
							(double)(j * settings->video_fps_den) / (double)(t * settings->video_fps_num));
		}
	}

	if (settings->abort_status == PSXAVENC_OK)
	{
		psxavenc_emit_progress(settings, PSXAVENC_STAGE_FINALIZING, true);
	}
	free(settings->state_vid.frame_output);
	settings->state_vid.frame_output = NULL;
}
