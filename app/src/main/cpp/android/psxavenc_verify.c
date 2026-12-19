/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#include "psxavenc_api.h"
#include "psxavenc_log.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Completely independent output verifier [V1][V2].
 * Does NOT include or call libpsxav, psxavenc/cdrom.c, or any encoder table.
 */

static uint32_t read_u32_le(const uint8_t *p)
{
	return ((uint32_t)p[0]) |
	       ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static uint16_t read_u16_le(const uint8_t *p)
{
	return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32_be(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) |
	       ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) |
	       ((uint32_t)p[3]);
}

static uint32_t independent_cdrom_edc(const uint8_t *data, size_t len)
{
	/* Independent CD-ROM reflected CRC-32 with polynomial 0xD8018001, init 0, no final XOR */
	uint32_t crc = 0;
	for (size_t i = 0; i < len; i++) {
		crc ^= (uint32_t)data[i];
		for (int bit = 0; bit < 8; bit++) {
			if (crc & 1u) {
				crc = (crc >> 1) ^ 0xD8018001u;
			} else {
				crc >>= 1;
			}
		}
	}
	return crc;
}

static bool is_valid_bcd(uint8_t b)
{
	return ((b >> 4) <= 9) && ((b & 0x0F) <= 9);
}

static void add_issue(psxavenc_verify_report_t *rep, int severity, int64_t sector_idx, int64_t byte_offset, const char *fmt, ...)
{
	if (severity >= 2) {
		rep->error_count++;
	} else {
		rep->warning_count++;
	}
	if (rep->issue_count < PSXAVENC_MAX_VERIFY_ISSUES) {
		psxavenc_verify_issue_t *iss = &rep->issues[rep->issue_count++];
		iss->severity = severity;
		iss->sector_index = sector_idx;
		iss->byte_offset = byte_offset;
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(iss->message, sizeof(iss->message), fmt, ap);
		va_end(ap);
	}
}

static bool read_exact(int fd, void *buf, size_t len)
{
	uint8_t *out = (uint8_t *)buf;
	size_t off = 0;
	while (off < len) {
		ssize_t r = read(fd, out + off, len - off);
		if (r <= 0) {
			return false;
		}
		off += (size_t)r;
	}
	return true;
}

static void verify_cd_sectors(
	int fd,
	int64_t file_size,
	int format,
	const psxavenc_verify_params_t *params,
	psxavenc_verify_report_t *rep)
{
	const int sector_size = (format == 1 || format == 7) ? 2352 : 2336;
	const bool has_sync_header = (sector_size == 2352);
	const bool has_video = (format == 6 || format == 7);
	const uint8_t sync_expected[12] = {
		0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
		0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
	};

	if (file_size % sector_size != 0) {
		add_issue(rep, 2, -1, file_size,
		          "File size %lld is not a multiple of %d-byte sector size",
		          (long long)file_size, sector_size);
		return;
	}

	int64_t total_sectors = file_size / sector_size;
	rep->total_sectors = total_sectors;

	uint8_t sector[2352];
	uint8_t prev_sector[2352];
	bool has_prev = false;

	int64_t last_audio_sector = -1;
	int64_t audio_eof_count = 0;
	int64_t last_eof_sector = -1;

	/* STR frame tracking */
	bool in_frame = false;
	uint32_t current_frame_id = 0;
	uint16_t current_chunk_count = 0;
	uint16_t expected_next_chunk = 0;
	uint32_t last_complete_frame_id = 0;
	int ref_width = -1;
	int ref_height = -1;
	int duplicate_sector_count = 0;

	/* Compute audio interleave period when expected parameters are supplied */
	int xa_interleave = 0;
	int audio_samples_per_sector = 0;
	int eff_freq = (params && params->expected_frequency > 0) ? params->expected_frequency : 37800;
	int eff_ch = (params && params->expected_channels > 0) ? params->expected_channels : 2;
	int eff_bits = (params && params->expected_bits_per_sample > 0) ? params->expected_bits_per_sample : 4;
	int eff_speed = (params && params->expected_cd_speed > 0) ? params->expected_cd_speed : 2;

	/* Standard XA ADPCM words per 18 sound groups = 18*28*4=2016 (4-bit) or 1008 (8-bit) samples total per stereo/mono unit */
	audio_samples_per_sector = (eff_bits == 8) ? (1008 / (eff_ch == 2 ? 2 : 1)) : (2016 / (eff_ch == 2 ? 2 : 1));
	{
		int base = (eff_freq == 18900 ? 8 : 4) * (eff_bits == 8 ? 2 : 1) * (eff_ch == 2 ? 1 : 2);
		xa_interleave = base * eff_speed;
	}

	for (int64_t s = 0; s < total_sectors; s++) {
		int64_t offset = s * (int64_t)sector_size;
		if (!read_exact(fd, sector, (size_t)sector_size)) {
			add_issue(rep, 2, s, offset, "Failed to read sector %lld", (long long)s);
			break;
		}

		if (has_prev && memcmp(sector, prev_sector, (size_t)sector_size) == 0) {
			duplicate_sector_count++;
			add_issue(rep, 2, s, offset,
			          "Sector %lld is byte-identical to previous sector (stale buffer U7)",
			          (long long)s);
		}
		memcpy(prev_sector, sector, (size_t)sector_size);
		has_prev = true;

		if (has_sync_header) {
			if (memcmp(sector, sync_expected, 12) != 0) {
				add_issue(rep, 2, s, offset, "Bad sync pattern at sector %lld", (long long)s);
			}
			if (!is_valid_bcd(sector[0x00C]) || !is_valid_bcd(sector[0x00D]) || !is_valid_bcd(sector[0x00E])) {
				add_issue(rep, 2, s, offset + 0x00C, "Invalid BCD MSF header at sector %lld", (long long)s);
			}
			if (sector[0x00F] != 0x02) {
				add_issue(rep, 2, s, offset + 0x00F, "Mode byte is 0x%02X (expected 0x02)", sector[0x00F]);
			}
		}

		const uint8_t *sub = has_sync_header ? (sector + 0x010) : sector;
		const int sub_off = has_sync_header ? 0x010 : 0x000;
		bool subheader_equal = (memcmp(sub, sub + 4, 4) == 0);

		uint8_t file_num = sub[0];
		uint8_t chan_num = sub[1];
		uint8_t submode = sub[2];

		if (params && params->expected_file_number >= 0 && (int)file_num != params->expected_file_number) {
			add_issue(rep, 2, s, offset + sub_off,
			          "XA file number %u does not match expected %d", file_num, params->expected_file_number);
		}
		if (params && params->expected_channel_number >= 0 && (int)chan_num != params->expected_channel_number) {
			add_issue(rep, 2, s, offset + sub_off + 1,
			          "XA channel number %u does not match expected %d", chan_num, params->expected_channel_number);
		}

		bool is_audio_sec = (submode & 0x04u) != 0;
		bool is_data_sec = (submode & 0x08u) != 0;
		bool is_video_sec = ((submode & 0x02u) != 0) || (!is_audio_sec && has_video && is_data_sec);

		if (has_video && !params->time_proportional_audio && rep->audio_sectors + rep->video_sectors > 0 && xa_interleave > 0) {
			bool expected_audio_slot = (rep->audio_sectors > 0) && ((s % xa_interleave) == (xa_interleave - 1));
			if (expected_audio_slot && !is_audio_sec) {
				add_issue(rep, 2, s, offset + sub_off + 2,
				          "Expected audio sector at interleave slot %lld, found submode 0x%02X",
				          (long long)s, submode);
			}
		}

		if (is_audio_sec) {
			rep->audio_sectors++;
			last_audio_sector = s;
			if ((submode & 0x80u) != 0) {
				audio_eof_count++;
				last_eof_sector = s;
			}
			if (!subheader_equal) {
				add_issue(rep, 2, s, offset + sub_off,
				          "Audio subheader copies mismatch (%02X %02X %02X %02X vs %02X %02X %02X %02X)",
				          sub[0], sub[1], sub[2], sub[3], sub[4], sub[5], sub[6], sub[7]);
			}
			if (has_sync_header) {
				uint32_t actual_edc = read_u32_le(sector + 0x92C);
				uint32_t calc_edc = independent_cdrom_edc(sector + 0x010, 0x91C);
				if (actual_edc != calc_edc) {
					add_issue(rep, 2, s, offset + 0x92C,
					          "Form 2 audio EDC mismatch (got 0x%08X, expected 0x%08X)",
					          actual_edc, calc_edc);
				}
			}
		} else if (is_video_sec && has_video) {
			rep->video_sectors++;
			if (!subheader_equal) {
				add_issue(rep, 2, s, offset + sub_off, "Video subheader copies mismatch");
			}
			if (has_sync_header) {
				uint32_t actual_edc = read_u32_le(sector + 0x818);
				uint32_t calc_edc = independent_cdrom_edc(sector + 0x010, 0x808);
				if (actual_edc != calc_edc) {
					add_issue(rep, 2, s, offset + 0x818,
					          "Form 1 video EDC mismatch (got 0x%08X, expected 0x%08X)",
					          actual_edc, calc_edc);
				}
			}

			const uint8_t *str = sector + (has_sync_header ? 0x018 : 0x008);
			const int str_off = has_sync_header ? 0x018 : 0x008;
			if (str[0] != 0x60 || str[1] != 0x01 || str[2] != 0x01 || str[3] != 0x80) {
				add_issue(rep, 2, s, offset + str_off,
				          "Bad STR magic %02X %02X %02X %02X (expected 60 01 01 80)",
				          str[0], str[1], str[2], str[3]);
			} else {
				uint16_t chunk_idx = read_u16_le(str + 4);
				uint16_t chunk_cnt = read_u16_le(str + 6);
				uint32_t frame_id = read_u32_le(str + 8);
				uint32_t demux_size = read_u32_le(str + 0x0C);
				uint16_t w = read_u16_le(str + 0x10);
				uint16_t h = read_u16_le(str + 0x12);
				uint16_t qscale = read_u16_le(str + 0x18);
				uint16_t version = read_u16_le(str + 0x1A);

				if (chunk_cnt == 0 || chunk_idx >= chunk_cnt) {
					add_issue(rep, 2, s, offset + str_off + 4,
					          "Invalid STR chunk index %u / %u", chunk_idx, chunk_cnt);
				}
				if (demux_size == 0 || (demux_size % 4u) != 0 ||
				    demux_size > (uint32_t)chunk_cnt * 2016u ||
				    demux_size <= (uint32_t)(chunk_cnt - 1u) * 2016u) {
					add_issue(rep, 2, s, offset + str_off + 0x0C,
					          "Invalid STR demuxed frame size %u for %u chunks", demux_size, chunk_cnt);
				}
				if (str[0x16] != 0x00 || str[0x17] != 0x38 || version != 2 || qscale < 1 || qscale > 63) {
					add_issue(rep, 2, s, offset + str_off + 0x14,
					          "Invalid MDEC header copy in STR header (q=%u ver=%u)", qscale, version);
				}
				if (chunk_idx == 0) {
					if (memcmp(str + 0x14, str + 0x20, 8) != 0) {
						add_issue(rep, 2, s, offset + str_off + 0x14,
						          "MDEC header copy (+0x14) differs from frame payload bytes");
					}
				}
				if (ref_width < 0) {
					ref_width = (int)w;
					ref_height = (int)h;
					if (params && params->expected_width > 0 && params->expected_width != ref_width) {
						add_issue(rep, 2, s, offset + str_off + 0x10,
						          "Video width %d differs from planned %d", ref_width, params->expected_width);
					}
					if (params && params->expected_height > 0 && params->expected_height != ref_height) {
						add_issue(rep, 2, s, offset + str_off + 0x12,
						          "Video height %d differs from planned %d", ref_height, params->expected_height);
					}
				} else if ((int)w != ref_width || (int)h != ref_height) {
					add_issue(rep, 2, s, offset + str_off + 0x10,
					          "Frame resolution changed mid-stream (%ux%u vs %dx%d)",
					          w, h, ref_width, ref_height);
				}

				if (!in_frame) {
					if (chunk_idx != 0) {
						add_issue(rep, 2, s, offset + str_off + 4,
						          "Frame %u started at non-zero chunk %u", frame_id, chunk_idx);
					} else if (frame_id != last_complete_frame_id + 1u) {
						add_issue(rep, 2, s, offset + str_off + 8,
						          "Non-contiguous frame id %u (expected %u)",
						          frame_id, last_complete_frame_id + 1u);
					}
					in_frame = true;
					current_frame_id = frame_id;
					current_chunk_count = chunk_cnt;
					expected_next_chunk = 1;
					if (chunk_cnt == 1) {
						in_frame = false;
						last_complete_frame_id = frame_id;
						rep->frames_found++;
					}
				} else {
					if (frame_id != current_frame_id || chunk_idx != expected_next_chunk || chunk_cnt != current_chunk_count) {
						add_issue(rep, 2, s, offset + str_off + 4,
						          "Out-of-order chunk %u/%u for frame %u (expected %u/%u of frame %u)",
						          chunk_idx, chunk_cnt, frame_id, expected_next_chunk, current_chunk_count, current_frame_id);
						in_frame = false;
					} else {
						expected_next_chunk++;
						if (expected_next_chunk >= current_chunk_count) {
							in_frame = false;
							last_complete_frame_id = frame_id;
							rep->frames_found++;
						}
					}
				}
			}
		} else {
			rep->other_sectors++;
			add_issue(rep, 2, s, offset + sub_off, "Unexpected sector submode 0x%02X", submode);
		}
	}

	if (in_frame) {
		add_issue(rep, 2, total_sectors - 1, (total_sectors - 1) * sector_size,
		          "Incomplete frame %u at end of file (received %u of %u chunks)",
		          current_frame_id, expected_next_chunk, current_chunk_count);
	}

	if (rep->audio_sectors > 0) {
		if (audio_eof_count != 1 || last_eof_sector != last_audio_sector) {
			add_issue(rep, 2, last_eof_sector >= 0 ? last_eof_sector : last_audio_sector,
			          0, "Audio EOF flag count=%lld at sector %lld (expected 1 at final audio sector %lld)",
			          (long long)audio_eof_count, (long long)last_eof_sector, (long long)last_audio_sector);
		}
		rep->eof_flagged_audio_sectors = (int)audio_eof_count;
	}

	if (params && params->expected_frames_encoded >= 0 && has_video) {
		if (rep->frames_found != params->expected_frames_encoded) {
			add_issue(rep, 2, -1, 0,
			          "Verified frame count %d differs from encoder reported framesEncoded %d",
			          rep->frames_found, params->expected_frames_encoded);
		}
	}

	if (eff_freq > 0 && audio_samples_per_sector > 0) {
		rep->audio_coverage_sec = (double)(rep->audio_sectors * audio_samples_per_sector) / (double)eff_freq;
		rep->real_audio_end_sec = rep->audio_coverage_sec;
	}
	if (has_video && params && params->expected_fps_num > 0 && params->expected_fps_den > 0) {
		rep->video_duration_sec = (double)rep->frames_found * (double)params->expected_fps_den / (double)params->expected_fps_num;
		if (rep->audio_sectors > 0) {
			double sector_dur = (double)audio_samples_per_sector / (double)eff_freq;
			double frame_dur = (double)params->expected_fps_den / (double)params->expected_fps_num;
			double diff = rep->audio_coverage_sec - rep->video_duration_sec;
			if (diff < 0) diff = -diff;
			if (diff > sector_dur && diff > frame_dur) {
				add_issue(rep, 1, -1, 0,
				          "Audio covers %.2f s of %.2f s of video (U8 behavior)",
				          rep->audio_coverage_sec, rep->video_duration_sec);
			}
		}
	}
	(void)duplicate_sector_count;
}

static void verify_sbs2(int fd, int64_t file_size, const psxavenc_verify_params_t *params, psxavenc_verify_report_t *rep)
{
	int frame_size = (params && params->expected_alignment > 0) ? params->expected_alignment : 2048;
	if (frame_size < 256) {
		add_issue(rep, 2, -1, 0, "Invalid expected SBS2 frame size %d", frame_size);
		return;
	}
	if (file_size % frame_size != 0) {
		add_issue(rep, 2, -1, file_size,
		          "File size %lld is not a multiple of SBS2 frame size %d",
		          (long long)file_size, frame_size);
		return;
	}
	int64_t count = file_size / frame_size;
	rep->total_sectors = count;
	rep->video_sectors = count;

	uint8_t *buf = malloc((size_t)frame_size);
	if (buf == NULL) {
		add_issue(rep, 2, -1, 0, "Out of memory allocating SBS2 frame verification buffer");
		return;
	}

	for (int64_t i = 0; i < count; i++) {
		int64_t off = i * frame_size;
		if (!read_exact(fd, buf, (size_t)frame_size)) {
			add_issue(rep, 2, i, off, "Failed reading SBS2 frame %lld", (long long)i);
			break;
		}
		uint16_t blocks = read_u16_le(buf);
		uint16_t magic = read_u16_le(buf + 2);
		uint16_t qscale = read_u16_le(buf + 4);
		uint16_t version = read_u16_le(buf + 6);
		if (blocks == 0 || magic != 0x3800 || version != 2 || qscale < 1 || qscale > 63) {
			add_issue(rep, 2, i, off,
			          "Invalid BS v2 header at frame %lld (blocks=%u magic=0x%04X q=%u ver=%u)",
			          (long long)i, blocks, magic, qscale, version);
		} else {
			rep->frames_found++;
		}
	}
	free(buf);

	if (params && params->expected_frames_encoded >= 0 && rep->frames_found != params->expected_frames_encoded) {
		add_issue(rep, 2, -1, 0,
		          "Verified SBS2 frame count %d differs from encoder reported framesEncoded %d",
		          rep->frames_found, params->expected_frames_encoded);
	}
	if (params && params->expected_fps_num > 0 && params->expected_fps_den > 0) {
		rep->video_duration_sec = (double)rep->frames_found * (double)params->expected_fps_den / (double)params->expected_fps_num;
	}
}

static void verify_spu_vag(int fd, int64_t file_size, int format, const psxavenc_verify_params_t *params, psxavenc_verify_report_t *rep)
{
	rep->structure_check_only = true;
	const bool is_interleaved = (format == 3 || format == 5);
	const bool has_vag_header = (format == 4 || format == 5);
	int align = (params && params->expected_alignment > 0) ? params->expected_alignment : 2048;
	int header_size = 0;

	if (has_vag_header) {
		header_size = is_interleaved ? (((48 + align - 1) / align) * align) : 48;
		if (file_size < header_size) {
			add_issue(rep, 2, -1, 0, "File smaller than VAG header (%d bytes)", header_size);
			return;
		}
		uint8_t hdr[48];
		if (!read_exact(fd, hdr, 48)) {
			add_issue(rep, 2, -1, 0, "Failed reading VAG header");
			return;
		}
		if (hdr[0] != 'V' || hdr[1] != 'A' || hdr[2] != 'G' ||
		    hdr[3] != (is_interleaved ? 'i' : 'p')) {
			add_issue(rep, 2, 0, 0, "Invalid VAG magic bytes");
		}
		if (read_u32_be(hdr + 4) != 0x20u) {
			add_issue(rep, 1, 0, 4, "Unexpected VAG version field 0x%08X", read_u32_be(hdr + 4));
		}
		if (lseek(fd, (off_t)header_size, SEEK_SET) < 0) {
			add_issue(rep, 2, 0, 0, "Failed seeking past VAG header");
			return;
		}
	}

	int64_t payload_bytes = file_size - header_size;
	if (payload_bytes < 0 || (payload_bytes % 16) != 0) {
		add_issue(rep, 2, -1, header_size,
		          "SPU/VAG payload size %lld is not a multiple of 16-byte ADPCM block",
		          (long long)payload_bytes);
		return;
	}

	int64_t blocks = payload_bytes / 16;
	rep->total_sectors = blocks;
	rep->audio_sectors = blocks;

	uint8_t blk[16];
	int loop_end_count = 0;
	int loop_repeat_count = 0;
	for (int64_t b = 0; b < blocks; b++) {
		if (!read_exact(fd, blk, 16)) {
			add_issue(rep, 2, b, header_size + b * 16, "Short read at SPU block %lld", (long long)b);
			break;
		}
		uint8_t flags = blk[1];
		if ((flags & ~0x07u) != 0) {
			add_issue(rep, 2, b, header_size + b * 16 + 1,
			          "Invalid SPU flag byte 0x%02X at block %lld", flags, (long long)b);
		}
		if (flags & 0x01u) loop_end_count++;
		if (flags & 0x02u) loop_repeat_count++;
	}

	if (params && params->expected_loop && loop_repeat_count == 0 && blocks > 0) {
		add_issue(rep, 1, -1, header_size, "Loop option (-L) enabled but no loop repeat flag found");
	}
	if (!is_interleaved && blocks > 0 && loop_end_count == 0 && loop_repeat_count == 0) {
		add_issue(rep, 1, blocks - 1, file_size - 15, "Final SPU block lacks end/loop flag");
	}
}

psxavenc_status_t psxavenc_verify(
	int fd,
	int format,
	const psxavenc_verify_params_t *params,
	psxavenc_verify_report_t *out,
	psxavenc_error_t *err)
{
	if (fd < 0 || out == NULL || format < 0 || format >= 9) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "verify", -1, -1, 0, 0,
		                   "Invalid descriptor, format, or report pointer");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out, 0, sizeof(*out));

	struct stat st;
	if (fstat(fd, &st) != 0) {
		int e = errno ? errno : EBADF;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "verify_stat", -1, -1, e, 0,
		                   "fstat() failed (%s)", strerror(e));
		return PSXAVENC_IO_ERROR;
	}
	if (lseek(fd, 0, SEEK_SET) < 0) {
		int e = errno ? errno : ESPIPE;
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "verify_seek", -1, -1, e, 0,
		                   "lseek() failed (%s)", strerror(e));
		return PSXAVENC_IO_ERROR;
	}

	out->file_size_bytes = (int64_t)st.st_size;
	if (out->file_size_bytes <= 0) {
		add_issue(out, 2, -1, 0, "Output file is empty (0 bytes)");
		out->verdict = PSXAVENC_VERIFY_FAIL;
		return PSXAVENC_OK;
	}

	if (format == 0 || format == 1 || format == 6 || format == 7) {
		verify_cd_sectors(fd, out->file_size_bytes, format, params, out);
	} else if (format == 8) {
		verify_sbs2(fd, out->file_size_bytes, params, out);
	} else {
		verify_spu_vag(fd, out->file_size_bytes, format, params, out);
	}

	if (out->error_count > 0) {
		out->verdict = PSXAVENC_VERIFY_FAIL;
	} else if (out->warning_count > 0) {
		out->verdict = PSXAVENC_VERIFY_PASS_WITH_WARNINGS;
	} else {
		out->verdict = PSXAVENC_VERIFY_PASS;
	}
	return PSXAVENC_OK;
}
