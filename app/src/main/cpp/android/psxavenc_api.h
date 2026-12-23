#ifndef PSXAVENC_API_H
#define PSXAVENC_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PSXAVENC_UPSTREAM_COMMIT
#define PSXAVENC_UPSTREAM_COMMIT "d014a2f322238f31ae46304f37f6dc69241372a6"
#endif

#ifndef PSXAVENC_FFMPEG_VERSION
#define PSXAVENC_FFMPEG_VERSION "8.0.1"
#endif

#ifndef PSXAVENC_ABI
#define PSXAVENC_ABI "unknown"
#endif

typedef enum {
	PSXAVENC_OK = 0,
	PSXAVENC_INVALID_ARGUMENT = 1,
	PSXAVENC_INPUT_OPEN_FAILED = 2,
	PSXAVENC_INPUT_UNSUPPORTED = 3,
	PSXAVENC_OUTPUT_OPEN_FAILED = 4,
	PSXAVENC_DECODE_ERROR = 5,
	PSXAVENC_ENCODE_ERROR = 6,
	PSXAVENC_IO_ERROR = 7,
	PSXAVENC_OUT_OF_MEMORY = 8,
	PSXAVENC_CANCELLED = 9,
	PSXAVENC_INTERNAL_ERROR = 10,
	PSXAVENC_VERIFY_FAILED = 11,
	PSXAVENC_UNSUPPORTED_FEATURE = 12
} psxavenc_status_t;

typedef struct {
	psxavenc_status_t code;
	char stage[32];
	int64_t frame_index;
	int64_t sector_index;
	int os_errno;
	int ffmpeg_error;
	char message[512];
} psxavenc_error_t;

typedef struct {
	int format;          // args.h format_t (0..11)
	int bs_codec;        // args.h bs_codec_t (0=v2, 1=v3, 2=v3dc)
	int audio_frequency; // 18900, 37800, or custom for SPU/VAG
	int audio_channels;  // 1 or 2
	int audio_bit_depth; // 4 or 8
	int xa_file;         // 0..255
	int xa_channel;      // 0..31
	int audio_interleave;
	int audio_loop_ms;   // -1 = auto/none
	int video_width;     // 16..640
	int video_height;    // 16..512
	int fps_num;
	int fps_den;
	int cd_speed;        // 1 or 2
	int str_video_id;    // 0..65535 (default 0x8001)
	int str_audio_id;    // 0..65535
	int alignment;
	int flags;           // args.h FLAG_* bits
	int preferred_audio_stream;
	int preferred_video_stream;
	char swresample_options[256];
	char swscale_options[256];
	char output_name[128];
} psxavenc_options_t;

typedef struct {
	int format;
	int bs_codec;
	int video_width;
	int video_height;
	int fps_num;
	int fps_den;
	int cd_speed;
	int audio_frequency;
	int audio_channels;
	int audio_bit_depth;
	int interleave;
	int sector_size;
	int audio_sectors_per_block;
	int video_sectors_per_block;
	int alignment;
	int has_video;
	int has_audio;
	int supported;
	double frame_sector_budget;
	char summary[256];
	char equivalent_cmdline[512];
} psxavenc_plan_t;

typedef struct {
	int64_t bytes_read;
	int64_t bytes_written;
	int64_t frames_written;
	int64_t sectors_written;
	double avg_qscale;
	double elapsed_sec;
	double media_sec;
	double total_duration_sec;
	int progress_percent;
	char stage[32];
} psxavenc_progress_t;

typedef struct {
	char container[32];
	double duration_sec;
	int64_t bit_rate;
	int stream_count;
	int has_video;
	int video_stream_index;
	char video_codec[32];
	int width;
	int height;
	int fps_num;
	int fps_den;
	char pixel_format[32];
	int has_audio;
	int audio_stream_index;
	char audio_codec[32];
	int sample_rate;
	int channels;
	int64_t audio_bit_rate;
	int loop_point_ms;
} psxavenc_probe_t;

typedef struct {
	int detected_format; // format_t or -1
	int bs_version;      // 2, 3, or 0
	int has_video;
	int has_audio;
	int width;
	int height;
	int fps_num;
	int fps_den;
	int estimated_frames;
	int sample_rate;
	int channels;
	int bits_per_sample;
	int sector_size;
	int interleave;
	int64_t file_size;
	int64_t total_sectors;
	double duration_sec;
	char format_name[32];
	char summary[256];
} psxavenc_psx_probe_t;

typedef struct {
	int psx_format;          // format_t or -1 for auto-detect
	char output_container[16]; // mp4, mkv, mov, avi, webm, mpegts, wav, flac, mp3, aac, m4a, ogg, opus, aiff
	char video_codec[32];    // mpeg4, mjpeg, mpeg1video, mpeg2video, ffv1, rawvideo, png, libx264, libvpx, ...
	char audio_codec[32];    // aac, flac, opus, vorbis, alac, mp2, pcm_s16le, libmp3lame, ...
	int extract_mode;        // 0=mux A/V, 1=video only, 2=audio only
	int target_width;        // 0=keep source
	int target_height;       // 0=keep source
	int target_fps_num;      // 0=keep source
	int target_fps_den;      // 1 default
	int audio_sample_rate;   // 0=keep source
	int audio_channels;      // 0=keep source, 1=mono, 2=stereo
	int video_bitrate_kbps;  // 0=auto/quality
	int audio_bitrate_kbps;  // 0=auto
	int quality_level;       // 1..31 (qscale for lossy codecs, lower=better)
	int selected_xa_channel; // -1=first audio, else 0..31
	int selected_str_id;     // -1=first video, else chunk type id
	int fallback_sample_rate;// used for raw headerless SPU/SPUI (default 44100)
	int fallback_channels;   // used for raw headerless SPUI (default 2)
	int fallback_interleave; // used for raw headerless SPUI (default 2048)
	int fallback_width;      // used for raw SBS if unknown
	int fallback_height;
	int fallback_sbs_align;  // default 65536
	char output_name[128];
} psxavenc_convert_options_t;

typedef struct {
	int passed;
	int error_count;
	int warning_count;
	int64_t file_size;
	int64_t total_sectors;
	int64_t video_sectors;
	int64_t audio_sectors;
	int64_t video_frames;
	int bs_version;
	int width;
	int height;
	int sample_rate;
	int channels;
	int bits_per_sample;
	int64_t edc_errors;
	int64_t ecc_errors;
	char format_name[32];
	char summary[512];
	char issues_json[4096];
} psxavenc_verify_t;

typedef void (*psxavenc_progress_cb)(const psxavenc_progress_t *progress, void *user_data);
typedef void (*psxavenc_log_cb)(int level, const char *message, void *user_data);

void psxavenc_cancel(void);
void psxavenc_reset_cancel(void);
bool psxavenc_is_cancelled(void);

const char *psxavenc_status_name(psxavenc_status_t status);
const char *psxavenc_format_name(int format);
const char *psxavenc_bs_codec_name(int bs_codec);
int psxavenc_format_is_supported(int format);

void psxavenc_default_options(int format, psxavenc_options_t *opts);
void psxavenc_default_convert_options(psxavenc_convert_options_t *opts);

psxavenc_status_t psxavenc_compute_plan(const psxavenc_options_t *opts, int has_video, int has_audio,
                                        psxavenc_plan_t *out_plan, psxavenc_error_t *err);

psxavenc_status_t psxavenc_probe_fd(int in_fd, const char *name_hint, psxavenc_probe_t *out_probe,
                                    psxavenc_error_t *err);

psxavenc_status_t psxavenc_run_fd(int in_fd, int out_fd, const char *name_hint,
                                  const psxavenc_options_t *opts,
                                  psxavenc_progress_cb on_progress,
                                  psxavenc_log_cb on_log,
                                  void *user_data,
                                  psxavenc_progress_t *out_stats,
                                  psxavenc_error_t *err);

psxavenc_status_t psxavenc_verify_fd(int in_fd, int format, int width, int height,
                                     int alignment, int check_ecc,
                                     psxavenc_verify_t *out_report,
                                     psxavenc_error_t *err);

psxavenc_status_t psxavenc_probe_psx_fd(int in_fd, int format_hint,
                                        int fallback_rate, int fallback_ch, int fallback_interleave,
                                        psxavenc_psx_probe_t *out_probe,
                                        psxavenc_error_t *err);

psxavenc_status_t psxavenc_convert_fd(int in_fd, int out_fd,
                                      const psxavenc_convert_options_t *opts,
                                      psxavenc_progress_cb on_progress,
                                      psxavenc_log_cb on_log,
                                      void *user_data,
                                      psxavenc_progress_t *out_stats,
                                      psxavenc_error_t *err);

void psxavenc_get_build_info_json(char *out_buf, size_t out_size);
void psxavenc_get_converter_caps_json(char *out_buf, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* PSXAVENC_API_H */
