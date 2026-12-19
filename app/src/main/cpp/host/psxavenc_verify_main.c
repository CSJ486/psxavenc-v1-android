/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#include "psxavenc_api.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *k_format_names[9] = {
	"xa", "xacd",
	"spu", "spui",
	"vag", "vagi",
	"str2", "str2cd",
	"sbs2"
};

static const char *verdict_name(int v)
{
	switch (v) {
	case PSXAVENC_VERIFY_PASS: return "PASS";
	case PSXAVENC_VERIFY_PASS_WITH_WARNINGS: return "PASS WITH WARNINGS";
	default: return "FAIL";
	}
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "Usage: %s <file> <xa|xacd|spu|spui|vag|vagi|str2|str2cd|sbs2> [expected_frames_encoded]\n", argv[0]);
		return 2;
	}

	int fmt = -1;
	for (int i = 0; i < 9; i++) {
		if (strcmp(argv[2], k_format_names[i]) == 0) {
			fmt = i;
			break;
		}
	}
	if (fmt < 0) {
		fprintf(stderr, "Invalid format: %s\n", argv[2]);
		return 2;
	}

	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "Failed to open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}

	psxavenc_verify_params_t params;
	psxavenc_verify_params_init_defaults(&params, NULL, NULL);
	if (argc >= 4) {
		params.expected_frames_encoded = atoi(argv[3]);
	}

	psxavenc_verify_report_t rep;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_verify(fd, fmt, &params, &rep, &err);
	close(fd);

	if (st != PSXAVENC_OK) {
		fprintf(stderr, "Verifier error (%s): %s\n", psxavenc_status_name(st), err.message);
		return 1;
	}

	printf("Verdict: %s\n", verdict_name(rep.verdict));
	printf("Size: %lld bytes | Total sectors/blocks: %lld (audio=%lld, video=%lld, other=%lld)\n",
	       (long long)rep.file_size_bytes, (long long)rep.total_sectors,
	       (long long)rep.audio_sectors, (long long)rep.video_sectors, (long long)rep.other_sectors);
	printf("Frames found: %d | EOF audio sectors: %d | Errors: %d | Warnings: %d\n",
	       rep.frames_found, rep.eof_flagged_audio_sectors, rep.error_count, rep.warning_count);
	if (rep.video_duration_sec > 0.0 || rep.audio_coverage_sec > 0.0) {
		printf("Audio coverage: %.3f s vs video duration: %.3f s\n",
		       rep.audio_coverage_sec, rep.video_duration_sec);
	}
	if (rep.structure_check_only) {
		printf("Note: structure check only\n");
	}
	for (int i = 0; i < rep.issue_count; i++) {
		const psxavenc_verify_issue_t *iss = &rep.issues[i];
		printf("  [%s] sector=%lld offset=0x%llX: %s\n",
		       iss->severity >= 2 ? "ERROR" : "WARN",
		       (long long)iss->sector_index,
		       (unsigned long long)iss->byte_offset,
		       iss->message);
	}

	return (rep.verdict == PSXAVENC_VERIFY_FAIL) ? 1 : 0;
}
