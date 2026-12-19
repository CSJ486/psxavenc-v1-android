#ifndef PSXAVENC_AVIO_H
#define PSXAVENC_AVIO_H

#include "psxavenc_api.h"
#include <libavformat/avformat.h>

typedef struct {
	int dup_fd;
	bool seekable;
	int64_t size;
} psxavenc_avio_fd_ctx_t;

psxavenc_status_t psxavenc_avio_open_fd(int in_fd, const char *name_hint, AVFormatContext **out_fmt,
                                        psxavenc_avio_fd_ctx_t **out_ctx, psxavenc_error_t *err);
void psxavenc_avio_close_fd(AVFormatContext **fmt, psxavenc_avio_fd_ctx_t **ctx);

#endif /* PSXAVENC_AVIO_H */
