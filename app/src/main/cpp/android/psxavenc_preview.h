#ifndef PSXAVENC_PREVIEW_H
#define PSXAVENC_PREVIEW_H

#include <android/native_window.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct psx_preview_s psx_preview_t;

typedef struct {
	int format_hint;         /* format_t (0..11) or -1 for content-based auto-detect */
	int manual_sample_rate;  /* e.g. 44100 for headerless SPU/SPUI */
	int manual_channels;     /* 1 or 2 for headerless SPUI */
	int manual_interleave;   /* bytes per channel block for SPUI (default 2048) */
	int manual_width;        /* SBS width fallback (default 320) */
	int manual_height;       /* SBS height fallback (default 240) */
	int manual_sbs_align;    /* SBS frame alignment (default 65536) */
} psx_preview_open_opts_t;

psx_preview_t *psx_preview_create(void);
void psx_preview_destroy(psx_preview_t *p);

/* Opens media from a file descriptor (dup'd internally; caller may close original fd immediately).
 * Performs content inspection first; supports STR, STRCD, STRV, SBS, XA, XACD, ADP, SPU, VAG,
 * SPUI, VAGI, and FFmpeg-demuxed containers via avformat_open_input(). */
bool psx_preview_open_fd(psx_preview_t *p, int fd, const char *name_hint,
                         const psx_preview_open_opts_t *opts);

void psx_preview_get_info_json(psx_preview_t *p, char *out_buf, size_t out_size);
void psx_preview_get_stats_json(psx_preview_t *p, char *out_buf, size_t out_size);

void psx_preview_set_window(psx_preview_t *p, ANativeWindow *window);
void psx_preview_set_options(psx_preview_t *p, int scale_mode, bool audio_only, bool perf_mode);
void psx_preview_set_volume(psx_preview_t *p, float volume, bool muted);
void psx_preview_set_audio_delay_ms(psx_preview_t *p, int64_t delay_ms);

int psx_preview_start(psx_preview_t *p);
int psx_preview_pause(psx_preview_t *p);
int psx_preview_resume(psx_preview_t *p);
int psx_preview_stop(psx_preview_t *p);
int psx_preview_seek(psx_preview_t *p, int64_t target_ms);
void psx_preview_cancel(psx_preview_t *p);

int64_t psx_preview_get_position_ms(psx_preview_t *p);

/* Pulls decoded, volume-adjusted PCM 16-bit interleaved samples into out_buf.
 * Returns: >0 bytes written, 0 on pause/temporary empty, -1 on EOF/stop. */
int psx_preview_read_audio_pcm(psx_preview_t *p, uint8_t *out_buf, int max_bytes);

#ifdef __cplusplus
}
#endif

#endif /* PSXAVENC_PREVIEW_H */
