/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#ifndef PSXAVENC_API_H
#define PSXAVENC_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSXAVENC_MAX_STREAMS 32
#define PSXAVENC_MAX_VERIFY_ISSUES 50
#define PSXAVENC_DEFAULT_QUEUE_CAP_BYTES (64u * 1024u * 1024u)

typedef enum {
	PSXAVENC_OK = 0,
	PSXAVENC_CANCELLED,
	PSXAVENC_BUSY,
	PSXAVENC_INVALID_ARGUMENT,
	PSXAVENC_INPUT_OPEN_FAILED,
	PSXAVENC_INPUT_UNSUPPORTED,
	PSXAVENC_NO_STREAM,
	PSXAVENC_MULTIPLE_STREAMS,
	PSXAVENC_FRAME_TOO_LARGE,
	PSXAVENC_IO_ERROR,
	PSXAVENC_OUT_OF_MEMORY,
	PSXAVENC_INTERNAL
} psxavenc_status_t;

typedef enum {
	PSXAVENC_STAGE_PROBING = 0,
	PSXAVENC_STAGE_ENCODING = 1,
	PSXAVENC_STAGE_FINALIZING = 2
} psxavenc_stage_t;

typedef enum {
	PSXAVENC_LOG_DEBUG = 0,
	PSXAVENC_LOG_INFO = 1,
	PSXAVENC_LOG_WARN = 2,
	PSXAVENC_LOG_ERROR = 3
} psxavenc_log_level_t;

typedef enum {
	PSXAVENC_VERIFY_PASS = 0,
	PSXAVENC_VERIFY_PASS_WITH_WARNINGS = 1,
	PSXAVENC_VERIFY_FAIL = 2
} psxavenc_verify_verdict_t;

typedef struct {
	psxavenc_status_t status;
	char stage[64];
	int frame_index;
	int sector_index;
	int sys_errno;
	int ffmpeg_err;
	char ffmpeg_text[128];
	char message[512];
} psxavenc_error_t;

typedef struct {
	int format;
	int file_number;
	int channel_number;
	int frequency;
	int bits_per_sample;
	int channels;
	bool loop;
	int interleave;
	int alignment;
	int video_width;
	int video_height;
	bool ignore_aspect_ratio;
	int video_fps_num;
	int video_fps_den;
	int cd_speed;
	bool quiet;
	bool time_proportional_audio;
	int audio_stream_index;
	int video_stream_index;
	size_t decoded_queue_cap_bytes;
	char swresample_options[256];
	char swscale_options[256];
} psxavenc_options_t;

typedef struct {
	int index;
	int type; /* 0 = unknown, 1 = audio, 2 = video */
	char codec_name[64];
	bool decoder_available;
	int width;
	int height;
	int fps_num;
	int fps_den;
	int sample_rate;
	int channels;
	int64_t duration_us;
	int64_t nb_frames;
} psxavenc_stream_info_t;

typedef struct {
	char container_name[64];
	int64_t duration_us;
	int num_streams;
	int audio_stream_count;
	int video_stream_count;
	psxavenc_stream_info_t streams[PSXAVENC_MAX_STREAMS];
	bool format_supported[9];
	char format_reason[9][192];
} psxavenc_probe_t;

typedef struct {
	int final_width;
	int final_height;
	int rounded_interleave;
	int effective_frequency;
	int effective_channels;
	int fps_num;
	int fps_den;
	int audio_interleave_num;
	int video_interleave_num;
	int interleave_den;
	char interleave_label[64];
	char equivalent_cmdline[1024];
} psxavenc_plan_t;

typedef struct {
	int stage;
	int64_t media_time_us;
	int64_t duration_us;
	int frames_decoded;
	int frames_dropped;
	int frames_duplicated;
	int frames_encoded;
	int64_t sectors_written;
	int64_t bytes_written;
	double avg_quant_scale;
	int64_t elapsed_us;
} psxavenc_progress_t;

typedef void (*psxavenc_progress_cb)(const psxavenc_progress_t *progress, void *user_data);
typedef void (*psxavenc_log_cb)(int level, const char *utf8_message, void *user_data);

typedef struct {
	psxavenc_progress_cb on_progress;
	psxavenc_log_cb on_log;
	void *user_data;
} psxavenc_hooks_t;

typedef struct {
	int final_width;
	int final_height;
	int frames_decoded;
	int frames_dropped;
	int frames_duplicated;
	int frames_encoded;
	int64_t container_frame_count;
	int64_t sectors_written;
	int64_t audio_sectors_written;
	int64_t video_sectors_written;
	int64_t bytes_written;
	double avg_quant_scale;
	int64_t elapsed_us;
} psxavenc_result_t;

typedef struct {
	int expected_width;
	int expected_height;
	int expected_fps_num;
	int expected_fps_den;
	int expected_frequency;
	int expected_channels;
	int expected_bits_per_sample;
	int expected_file_number;
	int expected_channel_number;
	int expected_cd_speed;
	int expected_alignment;
	int expected_interleave;
	bool expected_loop;
	int expected_frames_encoded;
	bool time_proportional_audio;
} psxavenc_verify_params_t;

typedef struct {
	int severity; /* 1 = warning, 2 = error */
	int64_t sector_index;
	int64_t byte_offset;
	char message[256];
} psxavenc_verify_issue_t;

typedef struct {
	int verdict;
	int64_t file_size_bytes;
	int64_t total_sectors;
	int64_t audio_sectors;
	int64_t video_sectors;
	int64_t other_sectors;
	int frames_found;
	int error_count;
	int warning_count;
	double audio_coverage_sec;
	double video_duration_sec;
	double real_audio_end_sec;
	int eof_flagged_audio_sectors;
	bool structure_check_only;
	int issue_count;
	psxavenc_verify_issue_t issues[PSXAVENC_MAX_VERIFY_ISSUES];
} psxavenc_verify_report_t;

void psxavenc_options_init_defaults(psxavenc_options_t *opt);
void psxavenc_verify_params_init_defaults(psxavenc_verify_params_t *params, const psxavenc_options_t *opt_or_null, const psxavenc_plan_t *plan_or_null);
void psxavenc_compute_video_dimensions(int src_width, int src_height, int box_width, int box_height, bool ignore_aspect_ratio, int *out_width, int *out_height);

psxavenc_status_t psxavenc_probe(int in_fd, const char *name_hint, psxavenc_probe_t *out, psxavenc_error_t *err);
psxavenc_status_t psxavenc_validate(const psxavenc_options_t *opt, const psxavenc_probe_t *probe_or_null, psxavenc_plan_t *out, psxavenc_error_t *err);
psxavenc_status_t psxavenc_run(const psxavenc_options_t *opt, int in_fd, const char *name_hint, int out_fd,
                               const psxavenc_hooks_t *hooks, psxavenc_result_t *out, psxavenc_error_t *err);
psxavenc_status_t psxavenc_verify(int fd, int format, const psxavenc_verify_params_t *params, psxavenc_verify_report_t *out, psxavenc_error_t *err);
void psxavenc_cancel(void);
bool psxavenc_is_cancelled(void);
void psxavenc_reset_cancel(void);
const char *psxavenc_build_info(void);
const char *psxavenc_status_name(psxavenc_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* PSXAVENC_API_H */
