#include "psxavenc_log.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <libavutil/error.h>
#include <libavutil/log.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static psxavenc_log_cb g_log_cb = NULL;
static void *g_log_user = NULL;
static bool g_log_quiet = false;
static bool g_av_log_installed = false;
static int g_saved_av_level = AV_LOG_INFO;

static int map_av_level(int av_level) {
	if (av_level <= AV_LOG_ERROR) {
		return PSXAVENC_LOG_ERROR;
	}
	if (av_level <= AV_LOG_WARNING) {
		return PSXAVENC_LOG_WARN;
	}
	if (av_level <= AV_LOG_INFO) {
		return PSXAVENC_LOG_INFO;
	}
	return PSXAVENC_LOG_DEBUG;
}

static void ffmpeg_log_trampoline(void *ptr, int level, const char *fmt, va_list vl) {
	if (level > av_log_get_level()) {
		return;
	}

	char line[1024];
	int print_prefix = 1;
	av_log_format_line(ptr, level, fmt, vl, line, (int)sizeof(line), &print_prefix);

	size_t len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
		line[--len] = '\0';
	}
	if (len == 0) {
		return;
	}

	int mapped = map_av_level(level);
	psxavenc_log_cb cb = NULL;
	void *user = NULL;
	bool quiet = false;

	pthread_mutex_lock(&g_log_mutex);
	cb = g_log_cb;
	user = g_log_user;
	quiet = g_log_quiet;
	pthread_mutex_unlock(&g_log_mutex);

	if (quiet && mapped < PSXAVENC_LOG_ERROR) {
		return;
	}

	if (cb != NULL) {
		cb(mapped, line, user);
	}
#ifdef __ANDROID__
	else {
		int prio = mapped == PSXAVENC_LOG_ERROR ? ANDROID_LOG_ERROR
		         : mapped == PSXAVENC_LOG_WARN  ? ANDROID_LOG_WARN
		         : mapped == PSXAVENC_LOG_INFO  ? ANDROID_LOG_INFO
		                                        : ANDROID_LOG_DEBUG;
		__android_log_print(prio, "psxavenc", "%s", line);
	}
#endif
}

void psxavenc_log_install(psxavenc_log_cb cb, void *user_data, bool quiet) {
	pthread_mutex_lock(&g_log_mutex);
	g_log_cb = cb;
	g_log_user = user_data;
	g_log_quiet = quiet;
	if (!g_av_log_installed) {
		g_saved_av_level = av_log_get_level();
		av_log_set_level(quiet ? AV_LOG_ERROR : AV_LOG_INFO);
		av_log_set_callback(ffmpeg_log_trampoline);
		g_av_log_installed = true;
	} else {
		av_log_set_level(quiet ? AV_LOG_ERROR : AV_LOG_INFO);
	}
	pthread_mutex_unlock(&g_log_mutex);
}

void psxavenc_log_uninstall(void) {
	pthread_mutex_lock(&g_log_mutex);
	if (g_av_log_installed) {
		av_log_set_callback(av_log_default_callback);
		av_log_set_level(g_saved_av_level);
		g_av_log_installed = false;
	}
	g_log_cb = NULL;
	g_log_user = NULL;
	g_log_quiet = false;
	pthread_mutex_unlock(&g_log_mutex);
}

void psxavenc_log_emit(int level, const char *fmt, ...) {
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	size_t len = strlen(buf);
	while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
		buf[--len] = '\0';
	}

	psxavenc_log_cb cb = NULL;
	void *user = NULL;
	bool quiet = false;

	pthread_mutex_lock(&g_log_mutex);
	cb = g_log_cb;
	user = g_log_user;
	quiet = g_log_quiet;
	pthread_mutex_unlock(&g_log_mutex);

	if (quiet && level < PSXAVENC_LOG_ERROR) {
		return;
	}

	if (cb != NULL) {
		cb(level, buf, user);
	} else {
#ifdef __ANDROID__
		int prio = level == PSXAVENC_LOG_ERROR ? ANDROID_LOG_ERROR
		         : level == PSXAVENC_LOG_WARN  ? ANDROID_LOG_WARN
		         : level == PSXAVENC_LOG_INFO  ? ANDROID_LOG_INFO
		                                       : ANDROID_LOG_DEBUG;
		__android_log_print(prio, "psxavenc", "%s", buf);
#else
		fprintf(stderr, "%s\n", buf);
#endif
	}
}

const char *psxavenc_status_name(psxavenc_status_t status) {
	switch (status) {
	case PSXAVENC_OK: return "OK";
	case PSXAVENC_CANCELLED: return "CANCELLED";
	case PSXAVENC_BUSY: return "BUSY";
	case PSXAVENC_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
	case PSXAVENC_INPUT_OPEN_FAILED: return "INPUT_OPEN_FAILED";
	case PSXAVENC_INPUT_UNSUPPORTED: return "INPUT_UNSUPPORTED";
	case PSXAVENC_NO_STREAM: return "NO_STREAM";
	case PSXAVENC_MULTIPLE_STREAMS: return "MULTIPLE_STREAMS";
	case PSXAVENC_FRAME_TOO_LARGE: return "FRAME_TOO_LARGE";
	case PSXAVENC_IO_ERROR: return "IO_ERROR";
	case PSXAVENC_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
	case PSXAVENC_INTERNAL: return "INTERNAL";
	default: return "UNKNOWN";
	}
}

void psxavenc_error_set(psxavenc_error_t *err, psxavenc_status_t status, const char *stage,
                        int frame_index, int sector_index, int sys_errno, int ffmpeg_err,
                        const char *fmt, ...) {
	if (err == NULL) {
		return;
	}
	memset(err, 0, sizeof(*err));
	err->status = status;
	err->frame_index = frame_index;
	err->sector_index = sector_index;
	err->sys_errno = sys_errno;
	err->ffmpeg_err = ffmpeg_err;
	if (stage != NULL) {
		snprintf(err->stage, sizeof(err->stage), "%s", stage);
	}
	if (ffmpeg_err < 0) {
		av_strerror(ffmpeg_err, err->ffmpeg_text, sizeof(err->ffmpeg_text));
	}
	if (fmt != NULL) {
		va_list ap;
		va_start(ap, fmt);
		vsnprintf(err->message, sizeof(err->message), fmt, ap);
		va_end(ap);
	} else if (sys_errno != 0) {
		snprintf(err->message, sizeof(err->message), "%s", strerror(sys_errno));
	} else if (ffmpeg_err < 0) {
		snprintf(err->message, sizeof(err->message), "%s", err->ffmpeg_text);
	} else {
		snprintf(err->message, sizeof(err->message), "%s", psxavenc_status_name(status));
	}
}
