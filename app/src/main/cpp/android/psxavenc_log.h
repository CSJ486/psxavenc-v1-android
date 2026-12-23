#ifndef PSXAVENC_LOG_H
#define PSXAVENC_LOG_H

#include "psxavenc_api.h"

void psxavenc_log_msg(int level, psxavenc_log_cb cb, void *user_data, const char *fmt, ...);
void psxavenc_error_clear(psxavenc_error_t *err);
void psxavenc_error_set(psxavenc_error_t *err, psxavenc_status_t code, const char *stage,
                        int64_t frame_index, int64_t sector_index, int os_errno,
                        int ffmpeg_error, const char *fmt, ...);

#endif /* PSXAVENC_LOG_H */
