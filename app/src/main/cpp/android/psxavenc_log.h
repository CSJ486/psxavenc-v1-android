#ifndef PSXAVENC_LOG_H
#define PSXAVENC_LOG_H

#include "psxavenc_api.h"
#include <stdarg.h>

void psxavenc_log_install(psxavenc_log_cb cb, void *user_data, bool quiet);
void psxavenc_log_uninstall(void);
void psxavenc_log_emit(int level, const char *fmt, ...);
void psxavenc_error_set(psxavenc_error_t *err, psxavenc_status_t status, const char *stage,
                        int frame_index, int sector_index, int sys_errno, int ffmpeg_err,
                        const char *fmt, ...);

#endif /* PSXAVENC_LOG_H */
