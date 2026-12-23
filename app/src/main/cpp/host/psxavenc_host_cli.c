#include "psxavenc_api.h"
#include "psxavenc_psxdec.h"
#include "args.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_format_name(const char *s) {
	if (strcmp(s, "xa") == 0) return FORMAT_XA;
	if (strcmp(s, "xacd") == 0) return FORMAT_XACD;
	if (strcmp(s, "spu") == 0) return FORMAT_SPU;
	if (strcmp(s, "vag") == 0) return FORMAT_VAG;
	if (strcmp(s, "spui") == 0) return FORMAT_SPUI;
	if (strcmp(s, "vagi") == 0) return FORMAT_VAGI;
	if (strcmp(s, "str") == 0) return FORMAT_STR;
	if (strcmp(s, "strcd") == 0) return FORMAT_STRCD;
	if (strcmp(s, "strspu") == 0) return FORMAT_STRSPU;
	if (strcmp(s, "strv") == 0) return FORMAT_STRV;
	if (strcmp(s, "sbs") == 0) return FORMAT_SBS;
	if (strcmp(s, "adp") == 0) return FORMAT_ADP;
	return -1;
}

static uint32_t fnv1a_32(const uint8_t *data, size_t len) {
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i++) {
		h ^= data[i];
		h *= 16777619u;
	}
	return h;
}

static int cmd_encode(int argc, char **argv) {
	if (argc < 5) {
		fprintf(stderr, "Usage: %s encode <format> <input> <output> [width height fps rate ch]\n", argv[0]);
		return 2;
	}
	int fmt = parse_format_name(argv[2]);
	if (fmt < 0) {
		fprintf(stderr, "Unknown format: %s\n", argv[2]);
		return 2;
	}
	const char *in_path = argv[3];
	const char *out_path = argv[4];

	psxavenc_options_t opts;
	psxavenc_default_options(fmt, &opts);
	if (argc >= 7) {
		opts.video_width = atoi(argv[5]);
		opts.video_height = atoi(argv[6]);
	}
	if (argc >= 8) opts.fps_num = atoi(argv[7]);
	if (argc >= 9) opts.audio_frequency = atoi(argv[8]);
	if (argc >= 10) opts.audio_channels = atoi(argv[9]);
	opts.xa_file = 1;
	opts.xa_channel = 0;

	int in_fd = open(in_path, O_RDONLY);
	if (in_fd < 0) { perror("open input"); return 1; }
	int out_fd = open(out_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (out_fd < 0) { perror("open output"); close(in_fd); return 1; }

	psxavenc_progress_t stats;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_run_fd(in_fd, out_fd, in_path, &opts, NULL, NULL, NULL, &stats, &err);
	close(in_fd);
	close(out_fd);

	if (st != PSXAVENC_OK) {
		fprintf(stderr, "ENCODE FAILED [%s]: %s\n", psxavenc_status_name(st), err.message);
		return 1;
	}
	printf("ENCODE OK: fmt=%s frames=%lld sectors=%lld bytes=%lld\n",
	       psxavenc_format_name(fmt),
	       (long long)stats.frames_written,
	       (long long)stats.sectors_written,
	       (long long)stats.bytes_written);
	return 0;
}

static int cmd_decode_verify(int argc, char **argv) {
	if (argc < 4) {
		fprintf(stderr, "Usage: %s decode-verify <format> <file> [width height align]\n", argv[0]);
		return 2;
	}
	int fmt = parse_format_name(argv[2]);
	if (fmt < 0) {
		fprintf(stderr, "Unknown format: %s\n", argv[2]);
		return 2;
	}
	const char *path = argv[3];
	int w_hint = (argc >= 5) ? atoi(argv[4]) : 0;
	int h_hint = (argc >= 6) ? atoi(argv[5]) : 0;
	int align_hint = (argc >= 7) ? atoi(argv[6]) : 0;

	int fd = open(path, O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }

	psxavenc_verify_t vrep;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_verify_fd(fd, fmt, w_hint, h_hint, align_hint, 1, &vrep, &err);
	if (st != PSXAVENC_OK || !vrep.passed) {
		fprintf(stderr, "Structure verify failed: %s (%s)\n", vrep.summary, err.message);
		close(fd);
		return 1;
	}

	psxavenc_psx_probe_t probe;
	st = psxavenc_probe_psx_fd(fd, fmt, 37800, 1, 2048, &probe, &err);
	if (st != PSXAVENC_OK) {
		fprintf(stderr, "Probe failed: %s\n", err.message);
		close(fd);
		return 1;
	}

	FILE *fp = fdopen(fd, "rb");
	if (!fp) { close(fd); return 1; }
	rewind(fp);

	int decoded_frames = 0;
	int distinct_hashes = 0;
	uint32_t prev_hash = 0;
	int64_t decoded_samples = 0;
	double sum_sq = 0.0;
	int zero_crossings = 0;
	int16_t prev_sample = 0;

	if (fmt == FORMAT_STR || fmt == FORMAT_STRCD || fmt == FORMAT_STRV || fmt == FORMAT_SBS) {
		int width = w_hint > 0 ? w_hint : probe.width;
		int height = h_hint > 0 ? h_hint : probe.height;
		if (width <= 0 || height <= 0) {
			fprintf(stderr, "Unknown video dimensions for %s\n", path);
			fclose(fp);
			return 1;
		}
		uint8_t *y = malloc((size_t)width * (size_t)height);
		uint8_t *u = malloc((size_t)(width / 2) * (size_t)(height / 2));
		uint8_t *v = malloc((size_t)(width / 2) * (size_t)(height / 2));
		if (!y || !u || !v) { free(y); free(u); free(v); fclose(fp); return 1; }

		if (fmt == FORMAT_SBS) {
			int align = align_hint > 0 ? align_hint : (probe.interleave > 0 ? probe.interleave : 65536);
			uint8_t *buf = malloc((size_t)align);
			while (fread(buf, 1, (size_t)align, fp) == (size_t)align) {
				int bsv = 0;
				char ebuf[128] = {0};
				if (!psxdec_mdec_decode_bs_to_yuv420p(buf, (size_t)align, width, height,
				                                      y, width, u, width / 2, v, width / 2,
				                                      &bsv, ebuf, sizeof(ebuf))) {
					fprintf(stderr, "MDEC decode failed: %s\n", ebuf);
					free(buf); free(y); free(u); free(v); fclose(fp);
					return 1;
				}
				uint32_t h = fnv1a_32(y, (size_t)width * (size_t)height);
				if (decoded_frames == 0 || h != prev_hash) distinct_hashes++;
				prev_hash = h;
				decoded_frames++;
			}
			free(buf);
		} else {
			int sector_size = (fmt == FORMAT_STRV) ? 2048 : ((fmt == FORMAT_STRCD) ? 2352 : 2336);
			int hdr_off = (sector_size == 2352) ? 24 : ((sector_size == 2336) ? 8 : 0);
			uint8_t sec[2352];
			uint8_t *frame_buf = NULL;
			size_t frame_cap = 0;
			int cur_frame_id = -1;
			int cur_chunks = 0;
			size_t cur_filled = 0;
			psxdec_xa_state_t xa_st;
			memset(&xa_st, 0, sizeof(xa_st));

			while (fread(sec, 1, (size_t)sector_size, fp) == (size_t)sector_size) {
				if (sector_size >= 2336) {
					const uint8_t *sub = (sector_size == 2352) ? (sec + 16) : sec;
					if (sub[2] & 0x04) {
						int16_t pcm[4032];
						bool stereo = (sub[3] & 1) != 0;
						int bps = (sub[3] & 16) ? 8 : 4;
						int nf = psxdec_xa_decode_payload(&xa_st, sec + hdr_off, 2304, stereo, bps, pcm, 2016);
						int ch = stereo ? 2 : 1;
						for (int i = 0; i < nf; i++) {
							int16_t s = pcm[i * ch];
							sum_sq += (double)s * (double)s;
							if ((prev_sample < 0 && s >= 0) || (prev_sample >= 0 && s < 0)) zero_crossings++;
							prev_sample = s;
						}
						decoded_samples += nf;
						continue;
					}
				}
				const uint8_t *sh = sec + hdr_off;
				if (sh[0] != 0x60 || sh[1] != 0x01) continue;
				int chunk_idx = (int)sh[4] | ((int)sh[5] << 8);
				int chunk_cnt = (int)sh[6] | ((int)sh[7] << 8);
				int frame_id = (int)sh[8] | ((int)sh[9] << 8);
				size_t bs_bytes = (size_t)sh[12] | ((size_t)sh[13] << 8) | ((size_t)sh[14] << 16) | ((size_t)sh[15] << 24);
				if (chunk_cnt <= 0 || bs_bytes > 512 * 1024) continue;
				size_t needed = (size_t)chunk_cnt * 2016u;
				if (needed > frame_cap) {
					frame_buf = realloc(frame_buf, needed);
					frame_cap = needed;
				}
				if (frame_id != cur_frame_id) {
					cur_frame_id = frame_id;
					cur_chunks = 0;
					cur_filled = 0;
				}
				if (chunk_idx >= 0 && chunk_idx < chunk_cnt) {
					memcpy(frame_buf + (size_t)chunk_idx * 2016u, sh + 32, 2016);
					cur_chunks++;
					cur_filled += 2016;
				}
				if (cur_chunks == chunk_cnt && cur_filled >= bs_bytes) {
					int bsv = 0;
					char ebuf[128] = {0};
					if (!psxdec_mdec_decode_bs_to_yuv420p(frame_buf, bs_bytes, width, height,
					                                      y, width, u, width / 2, v, width / 2,
					                                      &bsv, ebuf, sizeof(ebuf))) {
						fprintf(stderr, "MDEC frame %d decode failed: %s\n", frame_id, ebuf);
						free(frame_buf); free(y); free(u); free(v); fclose(fp);
						return 1;
					}
					uint32_t h = fnv1a_32(y, (size_t)width * (size_t)height);
					if (decoded_frames == 0 || h != prev_hash) distinct_hashes++;
					prev_hash = h;
					decoded_frames++;
					cur_frame_id = -1;
				}
			}
			free(frame_buf);
		}
		free(y); free(u); free(v);
		if (decoded_frames <= 0 || distinct_hashes < 2) {
			fprintf(stderr, "Video validation failed: frames=%d distinct=%d\n", decoded_frames, distinct_hashes);
			fclose(fp);
			return 1;
		}
	}

	if (fmt == FORMAT_XA || fmt == FORMAT_XACD || fmt == FORMAT_ADP) {
		psxdec_xa_state_t xa_st;
		memset(&xa_st, 0, sizeof(xa_st));
		int sector_size = (fmt == FORMAT_XACD) ? 2352 : ((fmt == FORMAT_XA) ? 2336 : 2324);
		int payload_off = (fmt == FORMAT_XACD) ? 24 : ((fmt == FORMAT_XA) ? 8 : 0);
		if (fmt == FORMAT_ADP) {
			uint8_t hdr[54];
			if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) { fclose(fp); return 1; }
		}
		uint8_t sec[2352];
		while (fread(sec, 1, (size_t)sector_size, fp) == (size_t)sector_size) {
			bool stereo = (probe.channels == 2);
			int bps = probe.bits_per_sample ? probe.bits_per_sample : 4;
			if (sector_size >= 2336) {
				const uint8_t *sub = (sector_size == 2352) ? (sec + 16) : sec;
				if (!(sub[2] & 0x04)) continue;
				stereo = (sub[3] & 1) != 0;
				bps = (sub[3] & 16) ? 8 : 4;
			}
			int16_t pcm[4032];
			int nf = psxdec_xa_decode_payload(&xa_st, sec + payload_off, 2304, stereo, bps, pcm, 2016);
			int ch = stereo ? 2 : 1;
			for (int i = 0; i < nf; i++) {
				int16_t s = pcm[i * ch];
				sum_sq += (double)s * (double)s;
				if ((prev_sample < 0 && s >= 0) || (prev_sample >= 0 && s < 0)) zero_crossings++;
				prev_sample = s;
			}
			decoded_samples += nf;
		}
	} else if (fmt == FORMAT_SPU || fmt == FORMAT_VAG) {
		if (fmt == FORMAT_VAG) {
			uint8_t hdr[0x30];
			if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) { fclose(fp); return 1; }
		}
		psxdec_adpcm_state_t st_spu = {0, 0};
		uint8_t blk[16];
		while (fread(blk, 1, 16, fp) == 16) {
			int16_t pcm[28];
			uint8_t flags = 0;
			int n = psxdec_spu_decode_block(&st_spu, blk, pcm, &flags);
			for (int i = 0; i < n; i++) {
				int16_t s = pcm[i];
				sum_sq += (double)s * (double)s;
				if ((prev_sample < 0 && s >= 0) || (prev_sample >= 0 && s < 0)) zero_crossings++;
				prev_sample = s;
			}
			decoded_samples += n;
			if (flags & 0x01) break;
		}
	}

	fclose(fp);
	double rms = decoded_samples > 0 ? sqrt(sum_sq / (double)decoded_samples) : 0.0;
	int rate = probe.sample_rate > 0 ? probe.sample_rate : 37800;
	double est_hz = decoded_samples > 0 ? ((double)zero_crossings * (double)rate) / (2.0 * (double)decoded_samples) : 0.0;
	if ((fmt == FORMAT_XA || fmt == FORMAT_XACD || fmt == FORMAT_ADP || fmt == FORMAT_SPU || fmt == FORMAT_VAG || fmt == FORMAT_STRCD) &&
	    (decoded_samples < 5000 || rms < 500.0 || est_hz < 300.0 || est_hz > 600.0)) {
		fprintf(stderr, "Audio validation failed: samples=%lld rms=%.1f est_hz=%.1f\n",
		        (long long)decoded_samples, rms, est_hz);
		return 1;
	}
	printf("DECODE VERIFY OK: fmt=%s frames=%d distinct=%d samples=%lld rms=%.1f est_hz=%.1f\n",
	       psxavenc_format_name(fmt), decoded_frames, distinct_hashes,
	       (long long)decoded_samples, rms, est_hz);
	return 0;
}

static int cmd_convert(int argc, char **argv) {
	if (argc < 6) {
		fprintf(stderr, "Usage: %s convert <psx_fmt> <input> <out_container> <output> [vcodec acodec]\n", argv[0]);
		return 2;
	}
	int fmt = parse_format_name(argv[2]);
	const char *in_path = argv[3];
	const char *container = argv[4];
	const char *out_path = argv[5];

	psxavenc_convert_options_t copts;
	psxavenc_default_convert_options(&copts);
	copts.psx_format = fmt;
	snprintf(copts.output_container, sizeof(copts.output_container), "%s", container);
	if (strcmp(container, "wav") == 0) {
		copts.extract_mode = 2;
		snprintf(copts.audio_codec, sizeof(copts.audio_codec), "pcm_s16le");
	} else {
		snprintf(copts.video_codec, sizeof(copts.video_codec), "%s", (argc >= 7) ? argv[6] : "mpeg4");
		snprintf(copts.audio_codec, sizeof(copts.audio_codec), "%s", (argc >= 8) ? argv[7] : "aac");
		if (fmt == FORMAT_STRV || fmt == FORMAT_SBS) {
			copts.extract_mode = 1;
		}
	}
	copts.fallback_width = 160;
	copts.fallback_height = 128;
	copts.fallback_sample_rate = 37800;

	int in_fd = open(in_path, O_RDONLY);
	if (in_fd < 0) { perror("open in"); return 1; }
	int out_fd = open(out_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (out_fd < 0) { perror("open out"); close(in_fd); return 1; }

	psxavenc_progress_t stats;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_convert_fd(in_fd, out_fd, &copts, NULL, NULL, NULL, &stats, &err);
	close(in_fd);
	close(out_fd);
	if (st != PSXAVENC_OK) {
		fprintf(stderr, "CONVERT FAILED [%s]: %s\n", psxavenc_status_name(st), err.message);
		return 1;
	}
	printf("CONVERT OK: %s -> %s (bytes=%lld)\n", in_path, out_path, (long long)stats.bytes_written);
	return 0;
}

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "Usage: %s <encode|decode-verify|convert> ...\n", argv[0]);
		return 2;
	}
	if (strcmp(argv[1], "encode") == 0) return cmd_encode(argc, argv);
	if (strcmp(argv[1], "decode-verify") == 0) return cmd_decode_verify(argc, argv);
	if (strcmp(argv[1], "convert") == 0) return cmd_convert(argc, argv);
	fprintf(stderr, "Unknown subcommand: %s\n", argv[1]);
	return 2;
}
