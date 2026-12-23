#include "psxavenc_api.h"
#include "psxavenc_log.h"
#include "args.h"
#include "libpsxav.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const uint8_t CD_SYNC[12] = {
	0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
};

static uint32_t read_be32(const uint8_t *p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t read_be16(const uint8_t *p) {
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t read_le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t read_le16(const uint8_t *p) {
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t decode_ieee_extended_approx(const uint8_t *p) {
	int exp = (((int)p[0] << 8) | p[1]) - 0x3FFF;
	uint32_t mant = read_be32(p + 2);
	if (mant == 0 || exp < 0 || exp > 31) return 0;
	return mant >> (31 - exp);
}

static uint32_t compute_edc(const uint8_t *data, size_t len) {
	uint32_t crc = 0;
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int b = 0; b < 8; b++) {
			if (crc & 1) crc = (crc >> 1) ^ 0xD8018001u;
			else crc >>= 1;
		}
	}
	return crc;
}

static void add_issue(psxavenc_verify_t *rep, int *issues_len, bool is_error,
                      int64_t offset, const char *code, const char *msg) {
	if (is_error) rep->error_count++;
	else rep->warning_count++;

	int cur = *issues_len;
	int rem = (int)sizeof(rep->issues_json) - cur - 4;
	if (rem < 64) return;

	if (cur <= 1) {
		cur += snprintf(rep->issues_json + cur, (size_t)rem,
		                "{\"severity\":\"%s\",\"offset\":%lld,\"code\":\"%s\",\"message\":\"%s\"}",
		                is_error ? "ERROR" : "WARN", (long long)offset, code, msg);
	} else {
		cur += snprintf(rep->issues_json + cur, (size_t)rem,
		                ",{\"severity\":\"%s\",\"offset\":%lld,\"code\":\"%s\",\"message\":\"%s\"}",
		                is_error ? "ERROR" : "WARN", (long long)offset, code, msg);
	}
	*issues_len = cur;
}

psxavenc_status_t psxavenc_verify_fd(int in_fd, int format, int width, int height,
                                     int alignment, int check_ecc,
                                     psxavenc_verify_t *out_report,
                                     psxavenc_error_t *err) {
	psxavenc_error_clear(err);
	if (!out_report || in_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INVALID_ARGUMENT, "verify", -1, -1, EINVAL, 0, "Invalid verify arguments");
		return PSXAVENC_INVALID_ARGUMENT;
	}
	memset(out_report, 0, sizeof(*out_report));
	snprintf(out_report->format_name, sizeof(out_report->format_name), "%s", psxavenc_format_name(format));
	int issues_len = snprintf(out_report->issues_json, sizeof(out_report->issues_json), "[");

	int dup_fd = dup(in_fd);
	if (dup_fd < 0) {
		psxavenc_error_set(err, PSXAVENC_INPUT_OPEN_FAILED, "verify", -1, -1, errno, 0, "dup() failed");
		return PSXAVENC_INPUT_OPEN_FAILED;
	}

	struct stat st;
	if (fstat(dup_fd, &st) != 0) {
		int e = errno;
		close(dup_fd);
		psxavenc_error_set(err, PSXAVENC_IO_ERROR, "verify", -1, -1, e, 0, "fstat() failed");
		return PSXAVENC_IO_ERROR;
	}
	out_report->file_size = (int64_t)st.st_size;
	lseek(dup_fd, 0, SEEK_SET);

	if (out_report->file_size <= 0) {
		add_issue(out_report, &issues_len, true, 0, "EMPTY_FILE", "File is empty");
		goto finish;
	}

	if (format == FORMAT_ADP) {
		uint8_t hdr[54];
		if (read(dup_fd, hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr)) {
			add_issue(out_report, &issues_len, true, 0, "TRUNC_ADP_HDR", "ADP file shorter than 54-byte AIFF header");
			goto finish;
		}
		if (memcmp(hdr, "FORM", 4) != 0 || memcmp(hdr + 8, "AIFF", 4) != 0 ||
		    memcmp(hdr + 12, "COMM", 4) != 0 || memcmp(hdr + 38, "APCM", 4) != 0) {
			add_issue(out_report, &issues_len, true, 0, "BAD_ADP_MAGIC", "Missing FORM/AIFF/COMM/APCM headers");
			goto finish;
		}
		out_report->channels = (int)read_be16(hdr + 20);
		out_report->bits_per_sample = (int)read_be16(hdr + 26);
		out_report->sample_rate = (int)decode_ieee_extended_approx(hdr + 28);
		uint32_t apcm_size = read_be32(hdr + 42);
		uint32_t block_size = read_be32(hdr + 50);
		if (block_size != 2324) {
			add_issue(out_report, &issues_len, true, 50, "BAD_ADP_BLOCK", "APCM block size is not 2324");
		}
		if (apcm_size < 8 || ((apcm_size - 8) % 2324) != 0) {
			add_issue(out_report, &issues_len, false, 42, "ADP_SIZE_ALIGN", "APCM data size not aligned to 2324 bytes");
		} else {
			out_report->total_sectors = (int64_t)((apcm_size - 8) / 2324);
			out_report->audio_sectors = out_report->total_sectors;
		}
		if (out_report->file_size != (int64_t)read_be32(hdr + 4) + 8) {
			add_issue(out_report, &issues_len, false, 4, "FORM_SIZE_MISMATCH", "FORM size field does not match file length");
		}
	} else if (format == FORMAT_VAG || format == FORMAT_VAGI) {
		uint8_t hdr[0x30];
		if (read(dup_fd, hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr)) {
			add_issue(out_report, &issues_len, true, 0, "TRUNC_VAG_HDR", "File shorter than 48-byte VAG header");
			goto finish;
		}
		const char *expected = (format == FORMAT_VAGI) ? "VAGi" : "VAGp";
		if (memcmp(hdr, expected, 4) != 0) {
			add_issue(out_report, &issues_len, true, 0, "BAD_VAG_MAGIC", "Header magic does not match expected VAGp/VAGi");
		}
		out_report->sample_rate = (int)read_be32(hdr + 0x10);
		out_report->channels = hdr[0x1E] ? hdr[0x1E] : 1;
		uint32_t data_len = read_be32(hdr + 0x0C);
		out_report->total_sectors = (int64_t)(data_len / 16);
		out_report->audio_sectors = out_report->total_sectors;
		if (out_report->sample_rate <= 0 || out_report->sample_rate > 48000) {
			add_issue(out_report, &issues_len, false, 0x10, "BAD_VAG_RATE", "Unusual VAG sample rate");
		}
	} else if (format == FORMAT_SPU || format == FORMAT_SPUI) {
		if ((out_report->file_size % 16) != 0) {
			add_issue(out_report, &issues_len, true, 0, "SPU_ALIGN", "SPU file size is not a multiple of 16 bytes");
		}
		out_report->total_sectors = out_report->file_size / 16;
		out_report->audio_sectors = out_report->total_sectors;
	} else if (format == FORMAT_SBS) {
		int align = alignment > 0 ? alignment : 65536;
		if ((out_report->file_size % align) != 0) {
			add_issue(out_report, &issues_len, false, 0, "SBS_ALIGN", "SBS file size is not a multiple of alignment");
		}
		int64_t frames = out_report->file_size / align;
		out_report->video_frames = frames;
		out_report->total_sectors = frames;
		uint8_t bs[8];
		for (int64_t i = 0; i < frames && i < 1024; i++) {
			lseek(dup_fd, i * align, SEEK_SET);
			if (read(dup_fd, bs, sizeof(bs)) != 8) break;
			if (bs[3] != 0x38 || (bs[6] != 0x02 && bs[6] != 0x03)) {
				add_issue(out_report, &issues_len, true, i * align, "BAD_BS_HDR", "Invalid BS v2/v3 header");
				break;
			}
			out_report->bs_version = bs[6];
		}
	} else if (format == FORMAT_XA || format == FORMAT_XACD || format == FORMAT_STR || format == FORMAT_STRCD || format == FORMAT_STRV) {
		int sector_size = (format == FORMAT_STRV) ? 2048 : ((format == FORMAT_XACD || format == FORMAT_STRCD) ? 2352 : 2336);
		bool has_sync = (sector_size == 2352);
		int str_offset = (sector_size == 2352) ? 24 : ((sector_size == 2336) ? 8 : 0);

		if ((out_report->file_size % sector_size) != 0) {
			add_issue(out_report, &issues_len, true, 0, "SECTOR_ALIGN", "File size not aligned to expected sector size");
		}
		int64_t nsec = out_report->file_size / sector_size;
		out_report->total_sectors = nsec;

		uint8_t sec[2352];
		for (int64_t i = 0; i < nsec; i++) {
			ssize_t r = read(dup_fd, sec, (size_t)sector_size);
			if (r != sector_size) break;

			if (has_sync && memcmp(sec, CD_SYNC, 12) != 0) {
				if (out_report->error_count < 8)
					add_issue(out_report, &issues_len, true, i * sector_size, "BAD_SYNC", "Missing CD-ROM sync pattern");
			}

			bool is_audio = false;
			if (sector_size >= 2336) {
				const uint8_t *sub = has_sync ? (sec + 16) : sec;
				if (memcmp(sub, sub + 4, 4) != 0 && out_report->warning_count < 8) {
					add_issue(out_report, &issues_len, false, i * sector_size, "SUBHDR_MISMATCH", "XA subheader copies differ");
				}
				if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
					is_audio = true;
					out_report->audio_sectors++;
					uint8_t coding = sub[3];
					out_report->channels = (coding & 1) ? 2 : 1;
					out_report->sample_rate = (coding & 4) ? 18900 : 37800;
					out_report->bits_per_sample = (coding & 16) ? 8 : 4;
					if (check_ecc && has_sync) {
						uint32_t expected_edc = compute_edc(sec + 16, 2332);
						uint32_t got_edc = read_le32(sec + 2348);
						if (got_edc != 0 && got_edc != expected_edc) {
							out_report->edc_errors++;
						}
					}
				} else if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_DATA) {
					if (check_ecc && has_sync) {
						uint32_t expected_edc = compute_edc(sec + 16, 2056);
						uint32_t got_edc = read_le32(sec + 2072);
						if (got_edc != expected_edc) {
							out_report->edc_errors++;
						}
					}
				}
			}

			if (!is_audio && (format == FORMAT_STR || format == FORMAT_STRCD || format == FORMAT_STRV)) {
				const uint8_t *sh = sec + str_offset;
				if (sh[0] == 0x60 && sh[1] == 0x01) {
					out_report->video_sectors++;
					uint16_t chunk_idx = read_le16(sh + 4);
					if (chunk_idx == 0) {
						out_report->video_frames++;
						out_report->width = (int)read_le16(sh + 16);
						out_report->height = (int)read_le16(sh + 18);
						out_report->bs_version = sh[20 + 6];
						if (width > 0 && out_report->width != width && out_report->warning_count < 8) {
							add_issue(out_report, &issues_len, false, i * sector_size, "WIDTH_DIFF", "STR width differs from expected");
						}
						if (height > 0 && out_report->height != height && out_report->warning_count < 8) {
							add_issue(out_report, &issues_len, false, i * sector_size, "HEIGHT_DIFF", "STR height differs from expected");
						}
					}
				}
			}
		}

		if (out_report->edc_errors > 0) {
			add_issue(out_report, &issues_len, true, 0, "EDC_ERRORS", "One or more sector EDC checksums failed");
		}
		if ((format == FORMAT_STR || format == FORMAT_STRCD || format == FORMAT_STRV) && out_report->video_frames == 0) {
			add_issue(out_report, &issues_len, true, 0, "NO_STR_FRAMES", "No valid 0x0160 STR video frames found");
		}
		if ((format == FORMAT_XA || format == FORMAT_XACD) && out_report->audio_sectors == 0) {
			add_issue(out_report, &issues_len, true, 0, "NO_XA_AUDIO", "No XA audio sectors found");
		}
	} else {
		add_issue(out_report, &issues_len, false, 0, "UNKNOWN_FMT", "Format not recognized for verification");
	}

finish:
	close(dup_fd);
	if (issues_len < (int)sizeof(out_report->issues_json) - 2) {
		out_report->issues_json[issues_len++] = ']';
		out_report->issues_json[issues_len] = '\0';
	} else {
		out_report->issues_json[sizeof(out_report->issues_json) - 2] = ']';
		out_report->issues_json[sizeof(out_report->issues_json) - 1] = '\0';
	}
	out_report->passed = (out_report->error_count == 0) ? 1 : 0;
	snprintf(out_report->summary, sizeof(out_report->summary),
	         "%s: %s (%lld sectors, %lld frames, %d errors, %d warnings)",
	         psxavenc_format_name(format),
	         out_report->passed ? "PASS" : "FAIL",
	         (long long)out_report->total_sectors,
	         (long long)out_report->video_frames,
	         out_report->error_count,
	         out_report->warning_count);
	return PSXAVENC_OK;
}
