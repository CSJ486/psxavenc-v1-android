#ifndef PSXAVENC_PREVIEW_INTERNAL_H
#define PSXAVENC_PREVIEW_INTERNAL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <sys/types.h>
#include <unistd.h>

#include "psxavenc_preview.h"
#include "psxavenc_gl.h"
#include "psxavenc_avio.h"
#include "psxavenc_psxdec.h"
#include "psxavenc_api.h"
#include "psxavenc_log.h"

#include <libavcodec/avcodec.h>
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <limits.h>
#include <pthread.h>

#define PV_VPKT_CAP 32
#define PV_VFRAME_CAP 8
#define PV_PCM_RING_BYTES (96 * 1024)

typedef enum {
	PV_STATE_IDLE = 0,
	PV_STATE_OPENING_FILE = 1,
	PV_STATE_DETECTING_STREAMS = 2,
	PV_STATE_INITIALIZING_DECODER = 3,
	PV_STATE_WAITING_FOR_SURFACE = 4,
	PV_STATE_READY = 5,
	PV_STATE_PLAYING = 6,
	PV_STATE_PAUSED = 7,
	PV_STATE_RESUMING = 8,
	PV_STATE_BUFFERING = 9,
	PV_STATE_COMPLETED = 10,
	PV_STATE_ERROR = 11,
	PV_STATE_STOPPED = 12,
	PV_STATE_SURFACE_LOST = 13,
	PV_STATE_OPENED = PV_STATE_READY
} pv_state_t;

typedef struct {
	uint8_t *data;
	size_t cap;
	size_t len;
	int64_t pts_ms;
	int width;
	int height;
	bool is_ffmpeg;
	AVPacket *ff_pkt;
} pv_vpkt_t;

typedef struct {
	uint8_t *y;
	uint8_t *u;
	uint8_t *v;
	int y_stride;
	int u_stride;
	int v_stride;
	int width;
	int height;
	int64_t pts_ms;
	bool full_range;
} pv_vframe_t;

struct psx_preview_s {
	pthread_mutex_t mu;
	pthread_mutex_t gl_mu;
	pthread_cond_t cv_vpkt_not_full;
	pthread_cond_t cv_vpkt_not_empty;
	pthread_cond_t cv_vframe_not_full;
	pthread_cond_t cv_vframe_not_empty;
	pthread_cond_t cv_pcm_not_full;
	pthread_cond_t cv_pcm_not_empty;
	pthread_cond_t cv_state;
	bool cv_state_monotonic;

	pv_state_t state;
	bool stop_req;
	bool cancel_req;
	bool demux_eof;
	bool video_dec_eof;
	bool seek_req;
	bool has_pending_seek;
	bool seek_preview_frame;
	bool seek_sync_audio_pts;
	uint64_t seek_gen;
	int64_t seek_target_ms;
	bool threads_running;
	bool demux_exited;
	bool vdec_exited;
	bool render_exited;
	bool resume_after_surface;

	pthread_t demux_th;
	pthread_t vdec_th;
	pthread_t render_th;

	/* Source metadata */
	int fd;
	int64_t file_size;
	char file_name[160];
	int psx_format; /* format_t or -1 if FFmpeg generic */
	bool use_ffmpeg_demux;
	bool is_seekable;
	bool has_video;
	bool has_audio;
	char format_name[32];
	char video_codec[32];
	char audio_codec[32];
	char error_msg[256];
	char failure_stage[48];
	char decoder_status[64];
	int width;
	int height;
	int fps_num;
	int fps_den;
	int bs_version;
	int frame_count;
	int sample_rate;
	int channels;
	int bits_per_sample;
	int sector_size;
	int interleave;
	int sbs_align;
	int loop_point_ms;
	int64_t duration_ms;
	int64_t data_offset;
	uint32_t adp_block_size;
	int cd_sectors_per_sec;
	uint8_t primary_audio_file;
	uint8_t primary_audio_chan;
	bool has_primary_audio_filter;
	int64_t video_lead_in_ms;

	/* Options */
	int scale_mode;
	bool audio_only;
	bool perf_mode;
	float volume;
	bool muted;

	/* Renderer & surface lifecycle */
	psx_gl_renderer_t *gl;
	ANativeWindow *pending_window;
	uint64_t surface_gen;
	uint64_t pending_surface_gen;
	bool window_dirty;
	bool surface_attached;
	bool surface_lost;
	double surface_lost_since_sec;

	/* Last presented frame retained for instant redraw on surface recreation */
	pv_vframe_t last_vframe;
	bool has_last_vframe;

	/* FFmpeg demux/decode context (optional) */
	AVFormatContext *ff_fmt;
	psxavenc_avio_fd_ctx_t *ff_avio;
	int ff_v_idx;
	int ff_a_idx;
	AVCodecContext *ff_v_ctx;
	AVCodecContext *ff_a_ctx;
	struct SwrContext *ff_swr;
	struct SwsContext *ff_sws;
	int ff_sws_w;
	int ff_sws_h;
	int ff_sws_fmt;
	uint8_t *ff_pcm_scratch;
	size_t ff_pcm_scratch_cap;
	AVFrame *ff_v_frame;
	AVFrame *ff_a_frame;

	/* Bounded video packet ring */
	pv_vpkt_t vpkts[PV_VPKT_CAP];
	int vpkt_head;
	int vpkt_tail;
	int vpkt_count;

	/* Bounded decoded video frame ring */
	pv_vframe_t vframes[PV_VFRAME_CAP];
	int vframe_head;
	int vframe_tail;
	int vframe_count;

	/* Bounded PCM S16 ring buffer */
	uint8_t *pcm_ring;
	size_t pcm_head;
	size_t pcm_tail;
	size_t pcm_count;

	/* Master playback clock */
	double clock_base_sec;
	int64_t clock_base_ms;
	int64_t current_pos_ms;
	int64_t audio_frames_played;
	int64_t audio_output_delay_ms;
	int64_t audio_clock_anchor_ms;
	double audio_clock_anchor_sec;
	double first_frame_wait_start_sec;
	bool first_vframe_rendered;
	bool audio_sync_pending;
	int audio_sync_skipped_pkts;
	int64_t video_anchor_ms;
	int64_t last_video_pts_ms;

	/* Real runtime diagnostics */
	double init_time_ms;
	double fps_window_start_sec;
	int fps_window_frames;
	double measured_fps;
	double dec_fps_window_start_sec;
	int dec_fps_window_frames;
	double decoded_fps;
	double last_decode_ms;
	double last_render_ms;
	double frame_time_sum_ms;
	double max_frame_time_ms;
	int64_t frame_time_samples;
	int64_t frames_decoded;
	int64_t frames_rendered;
	int64_t frames_dropped;
	int64_t decoder_errors;
};

double pv_monotonic_sec(void);
void pv_json_escape(const char *src, char *dst, size_t dst_size);
int pv_pcm_push_locked(psx_preview_t *p, const uint8_t *data, size_t len);
int pv_vpkt_push_locked(psx_preview_t *p, const uint8_t *data, size_t len, int64_t pts_ms, int w, int h, AVPacket *ff_pkt);
void pv_clear_queues_locked(psx_preview_t *p);
bool pv_ensure_vframe_buf(pv_vframe_t *vf, int w, int h);
int64_t pv_frame_duration_ms(const psx_preview_t *p);
int64_t pv_calc_next_vpts_locked(psx_preview_t *p, int64_t raw_pts_ms, bool has_pts);
void pv_reset_audio_clock_locked(psx_preview_t *p, int64_t anchor_ms);
const char *pv_state_name(pv_state_t st);

/* FFmpeg fallback demux/decode helpers */
bool pv_ff_open(psx_preview_t *p, int fd, const char *name_hint);
void pv_ff_close(psx_preview_t *p);
void pv_ff_demux_loop(psx_preview_t *p);
bool pv_ff_decode_video_pkt(psx_preview_t *p, AVPacket *pkt, pv_vframe_t *out_vf);
bool pv_ff_receive_next_video_frame(psx_preview_t *p, pv_vframe_t *out_vf);

#endif /* PSXAVENC_PREVIEW_INTERNAL_H */
