#include "psxavenc_log.h"

#include <libavutil/error.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#ifdef __ANDROID__
#include <android/log.h>
#define LOG_TAG "PSXAVENC"
#endif

static atomic_int g_cancel_flag = 0;

void psxavenc_cancel(void) {
	atomic_store(&g_cancel_flag, 1);
}

void psxavenc_reset_cancel(void) {
	atomic_store(&g_cancel_flag, 0);
}

bool psxavenc_is_cancelled(void) {
	return atomic_load(&g_cancel_flag) != 0;
}

const char *psxavenc_status_name(psxavenc_status_t status) {
	switch (status) {
		case PSXAVENC_OK: return "OK";
		case PSXAVENC_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
		case PSXAVENC_INPUT_OPEN_FAILED: return "INPUT_OPEN_FAILED";
		case PSXAVENC_INPUT_UNSUPPORTED: return "INPUT_UNSUPPORTED";
		case PSXAVENC_OUTPUT_OPEN_FAILED: return "OUTPUT_OPEN_FAILED";
		case PSXAVENC_DECODE_ERROR: return "DECODE_ERROR";
		case PSXAVENC_ENCODE_ERROR: return "ENCODE_ERROR";
		case PSXAVENC_IO_ERROR: return "IO_ERROR";
		case PSXAVENC_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
		case PSXAVENC_CANCELLED: return "CANCELLED";
		case PSXAVENC_INTERNAL_ERROR: return "INTERNAL_ERROR";
		case PSXAVENC_VERIFY_FAILED: return "VERIFY_FAILED";
		case PSXAVENC_UNSUPPORTED_FEATURE: return "UNSUPPORTED_FEATURE";
		default: return "UNKNOWN";
	}
}

void psxavenc_log_msg(int level, psxavenc_log_cb cb, void *user_data, const char *fmt, ...) {
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

#ifdef __ANDROID__
	int prio = (level >= 2) ? ANDROID_LOG_ERROR : (level == 1 ? ANDROID_LOG_WARN : ANDROID_LOG_INFO);
	__android_log_print(prio, LOG_TAG, "%s", buf);
#else
	fprintf(stderr, "[%s] %s\n", (level >= 2) ? "ERR" : (level == 1 ? "WRN" : "INF"), buf);
#endif
	if (cb != NULL) {
		cb(level, buf, user_data);
	}
}

void psxavenc_error_clear(psxavenc_error_t *err) {
	if (err != NULL) {
		memset(err, 0, sizeof(*err));
		err->code = PSXAVENC_OK;
		err->frame_index = -1;
		err->sector_index = -1;
	}
}

void psxavenc_error_set(psxavenc_error_t *err, psxavenc_status_t code, const char *stage,
                        int64_t frame_index, int64_t sector_index, int os_errno,
                        int ffmpeg_error, const char *fmt, ...) {
	if (err == NULL) {
		return;
	}
	err->code = code;
	snprintf(err->stage, sizeof(err->stage), "%s", stage ? stage : "");
	err->frame_index = frame_index;
	err->sector_index = sector_index;
	err->os_errno = os_errno;
	err->ffmpeg_error = ffmpeg_error;

	char msg[360];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt ? fmt : "", ap);
	va_end(ap);

	if (ffmpeg_error < 0) {
		char ffbuf[128];
		if (av_strerror(ffmpeg_error, ffbuf, sizeof(ffbuf)) == 0) {
			snprintf(err->message, sizeof(err->message), "%s (%s)", msg, ffbuf);
			return;
		}
	}
	snprintf(err->message, sizeof(err->message), "%s", msg);
}
