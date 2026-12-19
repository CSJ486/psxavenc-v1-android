/*
 * ANDROID-PORT: Altered for Android port of ggieggie/psxavenc-hd.
 * This is NOT the original upstream source; changes are marked with
 * "// ANDROID-PORT:" comments (reentrant state, error propagation, frame accounting,
 * custom AVIO fd, hooks, N19/N20/N24).
 */
/*
psxavenc: MDEC video + SPU/XA-ADPCM audio encoder frontend

Copyright (c) 2019, 2020 Adrian "asie" Siekierka
Copyright (c) 2019 Ben "GreaseMonkey" Russell

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
*/

#include <getopt.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>

#include <libavutil/opt.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libpsxav.h>

// ANDROID-PORT: Include reentrant API, logging, and custom AVIO headers [N1][N4][N8]
#include "psxavenc_api.h"
#include "psxavenc_avio.h"
#include "psxavenc_log.h"

#define NUM_FORMATS 9
#define FORMAT_XA 0
#define FORMAT_XACD 1
#define FORMAT_SPU 2
#define FORMAT_SPUI 3
#define FORMAT_VAG 4
#define FORMAT_VAGI 5
#define FORMAT_STR2 6
#define FORMAT_STR2CD 7
#define FORMAT_SBS2 8

typedef struct {
	int frame_index;
	int frame_data_offset;
	int frame_max_size;
	int frame_block_base_overflow;
	int frame_block_overflow_num;
	int frame_block_overflow_den;
	uint16_t bits_value;
	int bits_left;
	uint8_t *frame_output;
	int bytes_used;
	int blocks_used;
	int uncomp_hwords_used;
	int quant_scale;
	int quant_scale_sum;
	float *dct_block_lists[6];
} vid_encoder_state_t;

typedef struct {
	int video_frame_dst_size;
	int audio_stream_index;
	int video_stream_index;
	AVFormatContext* format;
	AVStream* audio_stream;
	AVStream* video_stream;
	AVCodecContext* audio_codec_context;
	AVCodecContext* video_codec_context;
	struct SwrContext* resampler;
	struct SwsContext* scaler;
	AVFrame* frame;

	int sample_count_mul;

	double video_next_pts;

	// ANDROID-PORT: Custom AVIO fd context and decoder drain flags [N4][N13]
	psxavenc_avio_fd_ctx_t *avio_fd_ctx;
	bool audio_drained;
	bool video_drained;
	bool eof_read_reached;
} av_decoder_state_t;

typedef struct {
	bool quiet;
	bool show_progress;

	int format; // FORMAT_*
	int channels;
	int cd_speed; // 1 or 2
	int frequency; // 18900 or 37800 Hz
	int bits_per_sample; // 4 or 8
	int file_number; // 00-FF
	int channel_number; // 00-1F
	int interleave;
	int alignment;
	bool loop;

	int video_width;
	int video_height;
	int video_fps_num; // FPS numerator
	int video_fps_den; // FPS denominator
	bool ignore_aspect_ratio;

	char *swresample_options;
	char *swscale_options;

	int16_t *audio_samples;
	int audio_sample_count;
	uint8_t *video_frames;
	int video_frame_count;

	av_decoder_state_t decoder_state_av;
	vid_encoder_state_t state_vid;
	bool end_of_input;

	time_t start_time;
	time_t last_progress_update;

	// ANDROID-PORT: Reentrant library status, hooks, frame accounting, queue cap, N19/N20, U3 tracking
	int input_fd;
	const char *name_hint;
	const psxavenc_hooks_t *hooks;
	psxavenc_error_t *err;
	psxavenc_status_t abort_status;

	bool time_proportional_audio;
	int audio_stream_selection;
	int video_stream_selection;
	size_t decoded_queue_cap_bytes;

	int64_t start_monotonic_us;
	int64_t last_progress_us;
	int64_t container_duration_us;
	int64_t last_media_time_us;

	int frames_decoded;
	int frames_dropped;
	int frames_duplicated;
	int frames_encoded;
	int64_t container_frame_count;

	int64_t sectors_written;
	int64_t audio_sectors_written;
	int64_t video_sectors_written;
	int64_t bytes_written;

	long last_audio_sector_offset;
	bool has_last_audio_sector;
	bool cli_mode;
} settings_t;

// cdrom.c
void init_sector_buffer_video(uint8_t *buffer, settings_t *settings);
void calculate_edc_data(uint8_t *buffer);

// decoding.c
bool open_av_data(const char *filename, settings_t *settings, bool use_audio, bool use_video, bool audio_required, bool video_required);
bool poll_av_data(settings_t *settings);
bool ensure_av_data(settings_t *settings, int needed_audio_samples, int needed_video_frames);
// ANDROID-PORT: retire_av_data returns bool for checked bounds [N2][U11]
bool retire_av_data(settings_t *settings, int retired_audio_samples, int retired_video_frames);
void close_av_data(settings_t *settings);

// filefmt.c
void encode_file_spu(settings_t *settings, FILE *output);
void encode_file_spu_interleaved(settings_t *settings, FILE *output);
void encode_file_xa(settings_t *settings, FILE *output);
void encode_file_str(settings_t *settings, FILE *output);
void encode_file_sbs(settings_t *settings, FILE *output);
// ANDROID-PORT: Progress helper usable across decoding/encoding stages [N7]
void psxavenc_emit_progress(settings_t *settings, int stage, bool force);

// mdec.c
void encode_frame_bs(uint8_t *video_frame, settings_t *settings);
// ANDROID-PORT: Checked BS encoder and cleanup helper [U5][U9][N2]
bool encode_frame_bs_checked(uint8_t *video_frame, settings_t *settings);
void free_mdec_buffers(settings_t *settings);
void encode_sector_str(uint8_t *video_frames, uint8_t *output, settings_t *settings);
