#include "psxavenc_api.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_format_name(const char *s) {
	if (strcmp(s, "xa") == 0) return 0;
	if (strcmp(s, "xacd") == 0) return 1;
	if (strcmp(s, "spu") == 0) return 2;
	if (strcmp(s, "vag") == 0) return 3;
	if (strcmp(s, "spui") == 0) return 4;
	if (strcmp(s, "vagi") == 0) return 5;
	if (strcmp(s, "str") == 0) return 6;
	if (strcmp(s, "strcd") == 0) return 7;
	if (strcmp(s, "strspu") == 0) return 8;
	if (strcmp(s, "strv") == 0) return 9;
	if (strcmp(s, "sbs") == 0) return 10;
	if (strcmp(s, "adp") == 0) return 11;
	return -1;
}

int main(int argc, char **argv) {
	if (argc < 3) {
		fprintf(stderr, "Usage: %s <format> <file> [width height alignment]\n", argv[0]);
		return 2;
	}
	int format = parse_format_name(argv[1]);
	if (format < 0) {
		fprintf(stderr, "Unknown format: %s\n", argv[1]);
		return 2;
	}
	int width = (argc >= 4) ? atoi(argv[3]) : 0;
	int height = (argc >= 5) ? atoi(argv[4]) : 0;
	int alignment = (argc >= 6) ? atoi(argv[5]) : 0;

	int fd = open(argv[2], O_RDONLY);
	if (fd < 0) {
		perror("open");
		return 2;
	}
	psxavenc_verify_t rep;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_verify_fd(fd, format, width, height, alignment, 1, &rep, &err);
	close(fd);

	printf("%s\n", rep.summary);
	if (st != PSXAVENC_OK) {
		fprintf(stderr, "Verify error: %s\n", err.message);
		return 1;
	}
	return rep.passed ? 0 : 1;
}
