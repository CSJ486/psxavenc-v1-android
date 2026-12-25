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

#include "psxavenc_preview_internal.h"
#include "args.h"
#include "libpsxav.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static const uint8_t PV_CD_SYNC[12] = {
	0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
};

static uint16_t pv_le16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t pv_le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t pv_be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]); }
static uint32_t pv_be32(const uint8_t *p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

const char *pv_state_name(pv_state_t st) {
	switch (st) {
		case PV_STATE_IDLE: return "IDLE";
		case PV_STATE_OPENING_FILE: return "OPENING_FILE";
		case PV_STATE_DETECTING_STREAMS: return "DETECTING_STREAMS";
		case PV_STATE_INITIALIZING_DECODER: return "INITIALIZING_DECODER";
		case PV_STATE_WAITING_FOR_SURFACE: return "WAITING_FOR_SURFACE";
		case PV_STATE_READY: return "READY";
		case PV_STATE_PLAYING: return "PLAYING";
		case PV_STATE_PAUSED: return "PAUSED";
		case PV_STATE_RESUMING: return "RESUMING";
		case PV_STATE_BUFFERING: return "BUFFERING";
		case PV_STATE_COMPLETED: return "COMPLETED";
		case PV_STATE_ERROR: return "ERROR";
		case PV_STATE_STOPPED: return "STOPPED";
		case PV_STATE_SURFACE_LOST: return "SURFACE_LOST";
		default: return "IDLE";
	}
}

double pv_monotonic_sec(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
		return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
	}
	return (double)time(NULL);
}

static int64_t read_rss_bytes(void) {
	FILE *f = fopen("/proc/self/statm", "r");
	if (!f) return 0;
	long size_pages = 0, rss_pages = 0;
	int ok = fscanf(f, "%ld %ld", &size_pages, &rss_pages);
	fclose(f);
	if (ok == 2 && rss_pages > 0) {
		long ps = sysconf(_SC_PAGESIZE);
		return (int64_t)rss_pages * (ps > 0 ? (int64_t)ps : 4096);
	}
	return 0;
}

void pv_json_escape(const char *src, char *dst, size_t dst_size) {
	if (!dst || dst_size == 0) return;
	size_t o = 0;
	for (size_t i = 0; src && src[i] && o + 2 < dst_size; i++) {
		char c = src[i];
		if (c == '"' || c == '\\') {
			dst[o++] = '\\'; dst[o++] = c;
		} else if (c == '\n' || c == '\r' || c == '\t') {
			dst[o++] = ' ';
		} else {
			dst[o++] = c;
		}
	}
	dst[o] = '\0';
}

static void pv_set_failure_locked(psx_preview_t *p, const char *stage, const char *msg) {
	if (stage && stage[0]) {
		snprintf(p->failure_stage, sizeof(p->failure_stage), "%s", stage);
	}
	if (msg && msg[0]) {
		snprintf(p->error_msg, sizeof(p->error_msg), "%s", msg);
	}
}

bool pv_ensure_vframe_buf(pv_vframe_t *vf, int w, int h) {
	if (!vf || w <= 0 || h <= 0) return false;
	if (vf->width == w && vf->height == h && vf->y && vf->u && vf->v) return true;
	free(vf->y); free(vf->u); free(vf->v);
	vf->y = vf->u = vf->v = NULL;
	size_t y_sz = (size_t)w * (size_t)h;
	size_t c_sz = (size_t)(w / 2) * (size_t)(h / 2);
	vf->y = malloc(y_sz);
	vf->u = malloc(c_sz);
	vf->v = malloc(c_sz);
	if (!vf->y || !vf->u || !vf->v) {
		free(vf->y); free(vf->u); free(vf->v);
		vf->y = vf->u = vf->v = NULL;
		vf->width = vf->height = 0;
		return false;
	}
	vf->y_stride = w;
	vf->u_stride = w / 2;
	vf->v_stride = w / 2;
	vf->width = w;
	vf->height = h;
	return true;
}

static bool pv_copy_vframe(pv_vframe_t *dst, const pv_vframe_t *src) {
	if (!dst || !src || !src->y || !src->u || !src->v || src->width <= 0 || src->height <= 0) {
		return false;
	}
	if (!pv_ensure_vframe_buf(dst, src->width, src->height)) return false;
	if (dst->y_stride == src->y_stride && src->width == src->y_stride) {
		memcpy(dst->y, src->y, (size_t)src->width * (size_t)src->height);
	} else {
		for (int r = 0; r < src->height; r++) {
			memcpy(dst->y + (size_t)r * (size_t)dst->y_stride,
			       src->y + (size_t)r * (size_t)src->y_stride, (size_t)src->width);
		}
	}
	int cw = src->width / 2, ch = src->height / 2;
	if (dst->u_stride == src->u_stride && cw == src->u_stride &&
	    dst->v_stride == src->v_stride && cw == src->v_stride) {
		size_t csz = (size_t)cw * (size_t)ch;
		memcpy(dst->u, src->u, csz);
		memcpy(dst->v, src->v, csz);
	} else {
		for (int r = 0; r < ch; r++) {
			memcpy(dst->u + (size_t)r * (size_t)dst->u_stride,
			       src->u + (size_t)r * (size_t)src->u_stride, (size_t)cw);
			memcpy(dst->v + (size_t)r * (size_t)dst->v_stride,
			       src->v + (size_t)r * (size_t)src->v_stride, (size_t)cw);
		}
	}
	dst->pts_ms = src->pts_ms;
	dst->full_range = src->full_range;
	return true;
}

static void pv_swap_vframe(pv_vframe_t *a, pv_vframe_t *b) {
	pv_vframe_t tmp = *a;
	*a = *b;
	*b = tmp;
}

int64_t pv_frame_duration_ms(const psx_preview_t *p) {
	if (p && p->fps_num > 0 && p->fps_den > 0) {
		int64_t d = (1000LL * (int64_t)p->fps_den) / (int64_t)p->fps_num;
		if (d < 8) d = 8;
		if (d > 250) d = 250;
		return d;
	}
	return 66;
}

int64_t pv_calc_next_vpts_locked(psx_preview_t *p, int64_t raw_pts_ms, bool has_pts) {
	int64_t dur = pv_frame_duration_ms(p);
	if (has_pts) {
		p->last_video_pts_ms = raw_pts_ms;
		return raw_pts_ms;
	}
	int64_t next = (p->last_video_pts_ms != INT64_MIN) ? (p->last_video_pts_ms + dur) : 0;
	p->last_video_pts_ms = next;
	return next;
}

void pv_reset_audio_clock_locked(psx_preview_t *p, int64_t anchor_ms) {
	if (anchor_ms < 0) anchor_ms = 0;
	p->audio_frames_played = (p->sample_rate > 0)
		? (anchor_ms * (int64_t)p->sample_rate) / 1000LL : 0;
	p->audio_output_delay_ms = 0;
	p->audio_clock_anchor_ms = anchor_ms;
	p->audio_clock_anchor_sec = 0.0;
}

void pv_clear_queues_locked(psx_preview_t *p) {
	for (int i = 0; i < PV_VPKT_CAP; i++) {
		if (p->vpkts[i].ff_pkt) av_packet_free(&p->vpkts[i].ff_pkt);
		p->vpkts[i].len = 0;
		p->vpkts[i].is_ffmpeg = false;
	}
	p->vpkt_head = p->vpkt_tail = p->vpkt_count = 0;
	p->vframe_head = p->vframe_tail = p->vframe_count = 0;
	p->pcm_head = p->pcm_tail = p->pcm_count = 0;
	pthread_cond_broadcast(&p->cv_vpkt_not_full);
	pthread_cond_broadcast(&p->cv_vframe_not_full);
	pthread_cond_broadcast(&p->cv_pcm_not_full);
}

int pv_pcm_push_locked(psx_preview_t *p, const uint8_t *data, size_t len) {
	size_t off = 0;
	while (off < len && !p->stop_req && !p->cancel_req && !p->seek_req) {
		while (p->pcm_count >= PV_PCM_RING_BYTES && !p->stop_req && !p->cancel_req && !p->seek_req) {
			pthread_cond_wait(&p->cv_pcm_not_full, &p->mu);
		}
		if (p->stop_req || p->cancel_req || p->seek_req) break;
		size_t space = PV_PCM_RING_BYTES - p->pcm_count;
		size_t chunk = len - off;
		if (chunk > space) chunk = space;
		size_t first = PV_PCM_RING_BYTES - p->pcm_tail;
		if (first > chunk) first = chunk;
		memcpy(p->pcm_ring + p->pcm_tail, data + off, first);
		if (chunk > first) {
			memcpy(p->pcm_ring, data + off + first, chunk - first);
		}
		p->pcm_tail = (p->pcm_tail + chunk) % PV_PCM_RING_BYTES;
		p->pcm_count += chunk;
		off += chunk;
		pthread_cond_signal(&p->cv_pcm_not_empty);
	}
	return (int)off;
}

int pv_vpkt_push_locked(psx_preview_t *p, const uint8_t *data, size_t len, int64_t pts_ms, int w, int h, AVPacket *ff_pkt) {
	while (p->vpkt_count >= PV_VPKT_CAP && !p->stop_req && !p->cancel_req && !p->seek_req) {
		pthread_cond_wait(&p->cv_vpkt_not_full, &p->mu);
	}
	if (p->stop_req || p->cancel_req || p->seek_req) {
		if (ff_pkt) av_packet_free(&ff_pkt);
		return -1;
	}
	pv_vpkt_t *slot = &p->vpkts[p->vpkt_tail];
	if (slot->ff_pkt) av_packet_free(&slot->ff_pkt);
	if (ff_pkt) {
		slot->is_ffmpeg = true;
		slot->ff_pkt = ff_pkt;
		slot->len = 0;
	} else {
		slot->is_ffmpeg = false;
		if (len > slot->cap) {
			uint8_t *nb = realloc(slot->data, len);
			if (!nb) return -1;
			slot->data = nb;
			slot->cap = len;
		}
		if (len > 0 && data) memcpy(slot->data, data, len);
		slot->len = len;
	}
	slot->pts_ms = pts_ms;
	slot->width = w;
	slot->height = h;
	p->vpkt_tail = (p->vpkt_tail + 1) % PV_VPKT_CAP;
	p->vpkt_count++;
	pthread_cond_signal(&p->cv_vpkt_not_empty);
	return 0;
}

static int64_t get_playback_clock_ms_locked(psx_preview_t *p) {
	if (p->state == PV_STATE_PAUSED || p->state == PV_STATE_STOPPED ||
	    p->state == PV_STATE_READY || p->state == PV_STATE_WAITING_FOR_SURFACE ||
	    p->state == PV_STATE_SURFACE_LOST || p->state == PV_STATE_IDLE ||
	    p->state == PV_STATE_ERROR) {
		return p->current_pos_ms;
	}
	if (p->has_video && !p->audio_only && !p->first_vframe_rendered) {
		return p->clock_base_ms;
	}
	double now_sec = pv_monotonic_sec();
	double elapsed = now_sec - p->clock_base_sec;
	if (elapsed < 0.0) elapsed = 0.0;
	int64_t mono_ms = p->clock_base_ms + (int64_t)(elapsed * 1000.0);
	if (p->has_audio && p->sample_rate > 0 && p->audio_frames_played > 0) {
		int64_t raw_audio_ms = (p->audio_frames_played * 1000LL) / (int64_t)p->sample_rate;
		int64_t delay_ms = p->audio_output_delay_ms;
		if (delay_ms < 0) delay_ms = 0;
		if (delay_ms > 1000) delay_ms = 1000;
		int64_t heard_audio_ms = raw_audio_ms - delay_ms;
		if (heard_audio_ms < 0) heard_audio_ms = 0;

		if (p->has_video && !p->audio_only) {
			if (!p->demux_eof || p->pcm_count > 0) {
				if (p->audio_clock_anchor_sec > 0.0) {
					double a_el = now_sec - p->audio_clock_anchor_sec;
					if (a_el < 0.0) a_el = 0.0;
					int64_t est_ms = p->audio_clock_anchor_ms + (int64_t)(a_el * 1000.0);
					int64_t lo = heard_audio_ms - 15;
					if (lo < 0) lo = 0;
					int64_t hi = heard_audio_ms + 35;
					if (est_ms < lo) est_ms = lo;
					if (est_ms > hi) est_ms = hi;
					return est_ms;
				}
				return mono_ms;
			}
			/* Audio already drained at EOF: keep video advancing on monotonic time. */
			return (mono_ms > heard_audio_ms) ? mono_ms : heard_audio_ms;
		}
		/* Clamp AudioTrack prefill lead so startup/seek never freezes audio-only position. */
		if (heard_audio_ms > mono_ms + 120) {
			return mono_ms;
		}
		if (mono_ms > heard_audio_ms + 300) {
			return mono_ms - 150;
		}
		return heard_audio_ms;
	}
	return mono_ms;
}

static void psx_demux_loop(psx_preview_t *p) {
	if (p->use_ffmpeg_demux) {
		pv_ff_demux_loop(p);
		return;
	}

	int fmt = p->psx_format;
	lseek(p->fd, (off_t)p->data_offset, SEEK_SET);
	int64_t v_frame_idx = 0;

	psxdec_xa_state_t xa_st;
	psxdec_adpcm_state_t spu_st[2];
	memset(&xa_st, 0, sizeof(xa_st));
	memset(spu_st, 0, sizeof(spu_st));

	uint8_t *bs_acc = NULL;
	size_t bs_cap = 0;
	uint8_t chunk_seen[32]; /* 256-bit mask prevents duplicate cidx from completing partial frames */
	memset(chunk_seen, 0, sizeof(chunk_seen));
	int cur_ccnt = 0, cur_got = 0, cur_w = p->width, cur_h = p->height;
	uint32_t cur_used = 0;
	uint32_t cur_frame_no = 0;
	uint32_t last_frame_no = 0;
	bool have_last_frame_no = false;
	bool cur_active = false;
	int16_t pcm_tmp[4032 * 2];
	uint8_t sec[2352];
	uint8_t *dyn_buf = NULL;
	size_t dyn_sz = 0;

	if (fmt == FORMAT_SBS) {
		dyn_sz = (size_t)(p->sbs_align > 0 ? p->sbs_align : 65536);
		dyn_buf = malloc(dyn_sz);
	} else if (fmt == FORMAT_ADP) {
		dyn_sz = (size_t)(p->adp_block_size > 0 ? p->adp_block_size : 2324);
		dyn_buf = malloc(dyn_sz);
	} else if (fmt == FORMAT_SPUI || fmt == FORMAT_VAGI) {
		dyn_sz = (size_t)(p->interleave > 0 ? p->interleave : 2048) * (size_t)(p->channels > 0 ? p->channels : 2);
		dyn_buf = malloc(dyn_sz);
	}

	while (true) {
		pthread_mutex_lock(&p->mu);
		if (p->stop_req || p->cancel_req) {
			pthread_mutex_unlock(&p->mu);
			break;
		}
		if (p->seek_req && p->is_seekable) {
			int64_t t_ms = p->seek_target_ms;
			p->seek_req = false;
			p->demux_eof = false;
			p->video_dec_eof = false;
			p->clock_base_ms = t_ms;
			p->clock_base_sec = pv_monotonic_sec();
			p->current_pos_ms = t_ms;
			p->first_vframe_rendered = false;
			p->first_frame_wait_start_sec = 0.0;
			pv_reset_audio_clock_locked(p, t_ms);
			int64_t payload_sz = p->file_size - p->data_offset;
			int64_t new_off = p->data_offset;
			if (p->duration_ms > 0 && payload_sz > 0) {
				int64_t rel = (int64_t)((double)payload_sz * ((double)t_ms / (double)p->duration_ms));
				int64_t unit = (fmt == FORMAT_STR || fmt == FORMAT_XA) ? 2336 :
				               (fmt == FORMAT_STRCD || fmt == FORMAT_XACD) ? 2352 :
				               (fmt == FORMAT_STRV) ? 2048 :
				               (fmt == FORMAT_SPU || fmt == FORMAT_VAG) ? 16 :
				               (fmt == FORMAT_ADP && p->adp_block_size > 0) ? (int64_t)p->adp_block_size :
				               (fmt == FORMAT_SPUI || fmt == FORMAT_VAGI) ? (int64_t)dyn_sz :
				               (fmt == FORMAT_SBS && p->sbs_align > 0) ? p->sbs_align : 1;
				if (unit > 1) rel = (rel / unit) * unit;
				new_off = p->data_offset + rel;
				if (new_off >= p->file_size) new_off = p->data_offset;
			}
			int64_t adj_ms = t_ms - p->video_lead_in_ms;
			if (adj_ms < 0) adj_ms = 0;
			v_frame_idx = (p->fps_num > 0 && p->fps_den > 0)
				? (adj_ms * (int64_t)p->fps_num) / (1000LL * (int64_t)p->fps_den) : 0;
			memset(&xa_st, 0, sizeof(xa_st));
			memset(spu_st, 0, sizeof(spu_st));
			cur_ccnt = 0; cur_got = 0; cur_active = false;
			have_last_frame_no = false;
			memset(chunk_seen, 0, sizeof(chunk_seen));
			pthread_mutex_unlock(&p->mu);
			if (lseek(p->fd, (off_t)new_off, SEEK_SET) < 0) {
				(void)lseek(p->fd, (off_t)p->data_offset, SEEK_SET);
			}
			continue;
		}
		if (p->state == PV_STATE_PAUSED && !p->seek_preview_frame) {
			pthread_cond_wait(&p->cv_state, &p->mu);
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		bool paused_preview = (p->state == PV_STATE_PAUSED && p->seek_preview_frame);
		pthread_mutex_unlock(&p->mu);

		if (fmt == FORMAT_ADP) {
			if (!dyn_buf || dyn_sz <= 20) break;
			ssize_t r = read(p->fd, dyn_buf, dyn_sz);
			if (r < (ssize_t)dyn_sz) break;
			int nf = psxdec_xa_decode_payload(&xa_st, dyn_buf + 20, dyn_sz - 20,
			                                  p->channels == 2, p->bits_per_sample == 8 ? 8 : 4, pcm_tmp, 4032);
			if (nf > 0) {
				pthread_mutex_lock(&p->mu);
				pv_pcm_push_locked(p, (const uint8_t *)pcm_tmp, (size_t)nf * (size_t)p->channels * sizeof(int16_t));
				pthread_mutex_unlock(&p->mu);
			}
		} else if (fmt == FORMAT_SPU || fmt == FORMAT_VAG) {
			uint8_t blk[16];
			ssize_t r = read(p->fd, blk, 16);
			if (r < 16) break;
			uint8_t fl = 0;
			psxdec_spu_decode_block(&spu_st[0], blk, pcm_tmp, &fl);
			pthread_mutex_lock(&p->mu);
			pv_pcm_push_locked(p, (const uint8_t *)pcm_tmp, 28 * sizeof(int16_t));
			pthread_mutex_unlock(&p->mu);
			if (fl == PSX_AUDIO_SPU_LOOP_TRAP) break;
		} else if (fmt == FORMAT_SPUI || fmt == FORMAT_VAGI) {
			if (!dyn_buf || dyn_sz == 0) break;
			ssize_t r = read(p->fd, dyn_buf, dyn_sz);
			if (r < (ssize_t)dyn_sz) break;
			int ilv = p->interleave > 0 ? p->interleave : 2048;
			int ch = p->channels > 0 ? p->channels : 2;
			int bpc = ilv / 16;
			size_t out_frames = (size_t)bpc * 28;
			int16_t *ibuf = malloc(out_frames * (size_t)ch * sizeof(int16_t));
			if (!ibuf) break;
			bool end_trap = false;
			for (int b = 0; b < bpc; b++) {
				for (int c = 0; c < ch && c < 2; c++) {
					int16_t t28[28];
					uint8_t fl = 0;
					psxdec_spu_decode_block(&spu_st[c], dyn_buf + c * ilv + b * 16, t28, &fl);
					for (int s = 0; s < 28; s++) ibuf[(b * 28 + s) * ch + c] = t28[s];
					if (fl == PSX_AUDIO_SPU_LOOP_TRAP) end_trap = true;
				}
			}
			pthread_mutex_lock(&p->mu);
			pv_pcm_push_locked(p, (const uint8_t *)ibuf, out_frames * (size_t)ch * sizeof(int16_t));
			pthread_mutex_unlock(&p->mu);
			free(ibuf);
			if (end_trap) break;
		} else if (fmt == FORMAT_SBS) {
			if (!dyn_buf || dyn_sz < 16) break;
			ssize_t r = read(p->fd, dyn_buf, dyn_sz);
			if (r < (ssize_t)dyn_sz) break;
			int64_t pts = (p->fps_num > 0)
				? (v_frame_idx * 1000LL * (int64_t)p->fps_den) / (int64_t)p->fps_num
				: (v_frame_idx * 66LL);
			v_frame_idx++;
			pthread_mutex_lock(&p->mu);
			pv_vpkt_push_locked(p, dyn_buf, dyn_sz, pts, p->width, p->height, NULL);
			pthread_mutex_unlock(&p->mu);
		} else {
			/* STR / STRCD / STRV / XA / XACD */
			int ssz = (fmt == FORMAT_STRV) ? 2048 : ((fmt == FORMAT_STRCD || fmt == FORMAT_XACD) ? 2352 : 2336);
			bool has_sync = (ssz == 2352);
			int soff = has_sync ? 24 : (ssz == 2336 ? 8 : 0);
			ssize_t r = read(p->fd, sec, (size_t)ssz);
			if (r < ssz) break;

			if (ssz >= 2336) {
				const uint8_t *sub = has_sync ? (sec + 16) : sec;
				if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
					bool match_primary = !p->has_primary_audio_filter ||
					                     (sub[0] == p->primary_audio_file && sub[1] == p->primary_audio_chan);
					if (!paused_preview && p->has_audio && match_primary) {
						bool stereo = (sub[3] & 1) != 0;
						int bps = (sub[3] & 16) ? 8 : 4;
						int ch = stereo ? 2 : 1;
						const uint8_t *payload = has_sync ? (sec + 24) : (sec + 8);
						int nf = psxdec_xa_decode_payload(&xa_st, payload, 2304, stereo, bps, pcm_tmp, 4032);
						if (nf > 0) {
							pthread_mutex_lock(&p->mu);
							pv_pcm_push_locked(p, (const uint8_t *)pcm_tmp, (size_t)nf * (size_t)ch * sizeof(int16_t));
							pthread_mutex_unlock(&p->mu);
						}
					}
					continue;
				}
			}

			if (p->has_video && !p->audio_only && (fmt == FORMAT_STR || fmt == FORMAT_STRCD || fmt == FORMAT_STRV)) {
				const uint8_t *sh = sec + soff;
				if (sh[0] == 0x60 && sh[1] == 0x01) {
					uint16_t cidx = pv_le16(sh + 4);
					uint16_t ccnt = pv_le16(sh + 6);
					uint32_t frame_no = pv_le32(sh + 8);
					uint32_t bused = pv_le32(sh + 12);
					int fw = (int)pv_le16(sh + 16);
					int fh = (int)pv_le16(sh + 18);
					if (ccnt == 0 || ccnt > 256 || cidx >= ccnt) continue;

					if (cidx == 0 || !cur_active || frame_no != cur_frame_no || ccnt != cur_ccnt) {
						if (cidx != 0 && cur_active && frame_no != cur_frame_no) {
							/* Dropped incomplete previous frame, start fresh */
							cur_active = false;
						}
						if (cidx == 0 || !cur_active) {
							size_t need = (size_t)ccnt * 2016;
							if (need > bs_cap) {
								uint8_t *nb = realloc(bs_acc, need);
								if (!nb) break;
								bs_acc = nb;
								bs_cap = need;
							}
							cur_ccnt = ccnt;
							cur_got = 0;
							cur_used = bused;
							cur_frame_no = frame_no;
							cur_w = fw > 0 ? fw : p->width;
							cur_h = fh > 0 ? fh : p->height;
							memset(chunk_seen, 0, sizeof(chunk_seen));
							cur_active = true;
						}
					}

					if (cur_active && bs_acc && cidx < cur_ccnt) {
						uint8_t mask = (uint8_t)(1u << (cidx & 7));
						if (!(chunk_seen[cidx >> 3] & mask)) {
							memcpy(bs_acc + (size_t)cidx * 2016, sh + 32, 2016);
							chunk_seen[cidx >> 3] |= mask;
							cur_got++;
						}
						if (cur_got >= cur_ccnt) {
							size_t len = (cur_used > 0 && cur_used <= (uint32_t)cur_ccnt * 2016)
								? (size_t)cur_used : (size_t)cur_ccnt * 2016;
							if (have_last_frame_no && cur_frame_no > last_frame_no + 1 &&
							    (cur_frame_no - last_frame_no) <= 10) {
								v_frame_idx += (int64_t)(cur_frame_no - last_frame_no - 1);
							}
							int64_t pts = p->video_lead_in_ms + ((p->fps_num > 0)
								? (v_frame_idx * 1000LL * (int64_t)p->fps_den) / (int64_t)p->fps_num
								: (v_frame_idx * 66LL));
							v_frame_idx++;
							last_frame_no = cur_frame_no;
							have_last_frame_no = true;
							pthread_mutex_lock(&p->mu);
							pv_vpkt_push_locked(p, bs_acc, len, pts, cur_w, cur_h, NULL);
							pthread_mutex_unlock(&p->mu);
							cur_ccnt = 0;
							cur_got = 0;
							cur_active = false;
						}
					}
				}
			}
		}
	}

	free(bs_acc);
	free(dyn_buf);
	pthread_mutex_lock(&p->mu);
	p->demux_eof = true;
	p->seek_preview_frame = false;
	pthread_cond_broadcast(&p->cv_vpkt_not_empty);
	pthread_cond_broadcast(&p->cv_pcm_not_empty);
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
}

static void *demux_thread_fn(void *arg) {
	psx_preview_t *p = (psx_preview_t *)arg;
	psx_demux_loop(p);
	pthread_mutex_lock(&p->mu);
	p->demux_exited = true;
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return NULL;
}

static void *vdec_thread_fn(void *arg) {
	psx_preview_t *p = (psx_preview_t *)arg;
	char err[128];
	uint8_t *raw_scratch = NULL;
	size_t raw_scratch_cap = 0;
	bool ff_flushed = false;

	while (true) {
		pthread_mutex_lock(&p->mu);
		while (p->vpkt_count == 0 && !p->demux_eof && !p->stop_req && !p->cancel_req) {
			pthread_cond_wait(&p->cv_vpkt_not_empty, &p->mu);
		}
		if (p->stop_req || p->cancel_req) {
			pthread_mutex_unlock(&p->mu);
			break;
		}
		if (p->vpkt_count == 0 && p->demux_eof) {
			/* Flush FFmpeg video decoder once at EOF before signaling video_dec_eof */
			if (p->use_ffmpeg_demux && p->ff_v_ctx && !ff_flushed) {
				ff_flushed = true;
				uint64_t flush_seek_gen = p->seek_gen;
				bool sent_null = false;
				pthread_mutex_unlock(&p->mu);
				while (true) {
					pthread_mutex_lock(&p->mu);
					while (p->vframe_count >= PV_VFRAME_CAP && !p->stop_req && !p->cancel_req && !p->seek_req) {
						pthread_cond_wait(&p->cv_vframe_not_full, &p->mu);
					}
					if (p->stop_req || p->cancel_req || p->seek_req || p->seek_gen != flush_seek_gen) {
						pthread_mutex_unlock(&p->mu);
						break;
					}
					pv_vframe_t *dst = &p->vframes[p->vframe_tail];
					pthread_mutex_unlock(&p->mu);

					bool got = (!sent_null)
						? pv_ff_decode_video_pkt(p, NULL, dst)
						: pv_ff_receive_next_video_frame(p, dst);
					sent_null = true;
					if (!got) {
						break;
					}
					pthread_mutex_lock(&p->mu);
					if (p->seek_req || p->seek_gen != flush_seek_gen) {
						pthread_mutex_unlock(&p->mu);
						break;
					}
					p->vframe_tail = (p->vframe_tail + 1) % PV_VFRAME_CAP;
					p->vframe_count++;
					p->frames_decoded++;
					pthread_cond_signal(&p->cv_vframe_not_empty);
					pthread_mutex_unlock(&p->mu);
				}
				pthread_mutex_lock(&p->mu);
				if (p->seek_req || !p->demux_eof) {
					ff_flushed = false;
					pthread_mutex_unlock(&p->mu);
					continue;
				}
			}
			p->video_dec_eof = true;
			if (p->frames_decoded == 0 && p->has_video && !p->audio_only && !p->has_audio) {
				if (p->decoder_errors > 0 && p->error_msg[0]) {
					p->state = PV_STATE_ERROR;
				} else {
					pv_set_failure_locked(p, "VIDEO_DECODE",
						p->error_msg[0] ? p->error_msg : "No decodable video frames found in file");
					p->state = PV_STATE_ERROR;
				}
				pthread_cond_broadcast(&p->cv_state);
			}
			pthread_cond_broadcast(&p->cv_vframe_not_empty);
			pthread_mutex_unlock(&p->mu);
			break;
		}
		ff_flushed = false;

		uint64_t my_seek_gen = p->seek_gen;
		pv_vpkt_t pkt = p->vpkts[p->vpkt_head];
		p->vpkts[p->vpkt_head].ff_pkt = NULL;
		p->vpkts[p->vpkt_head].len = 0;
		p->vpkt_head = (p->vpkt_head + 1) % PV_VPKT_CAP;
		p->vpkt_count--;

		int64_t pts_ms = pkt.pts_ms;
		int w = pkt.width, h = pkt.height;
		bool is_ff = pkt.is_ffmpeg;
		AVPacket *ff_pkt = pkt.ff_pkt;
		size_t raw_len = pkt.len;
		bool have_raw = false;
		if (!is_ff && raw_len > 0 && pkt.data) {
			if (raw_len > raw_scratch_cap) {
				uint8_t *nb = realloc(raw_scratch, raw_len);
				if (nb) {
					raw_scratch = nb;
					raw_scratch_cap = raw_len;
				}
			}
			if (raw_scratch && raw_scratch_cap >= raw_len) {
				memcpy(raw_scratch, pkt.data, raw_len);
				have_raw = true;
			}
		}
		int64_t clock_ms = get_playback_clock_ms_locked(p);
		bool ff_intra_only = false;
		if (is_ff && p->ff_v_ctx) {
			ff_intra_only = (p->ff_v_ctx->codec_id == AV_CODEC_ID_RAWVIDEO) ||
			                (p->ff_v_ctx->codec_descriptor &&
			                 (p->ff_v_ctx->codec_descriptor->props & AV_CODEC_PROP_INTRA_ONLY) != 0);
		}
		bool allow_drop = p->has_audio && p->first_vframe_rendered &&
		                  p->frames_decoded > 0 && pts_ms > 0 &&
		                  (!is_ff || (ff_intra_only && p->vpkt_count > 2));
		int64_t drop_lag_ms = is_ff ? 100 : 160;
		pthread_cond_signal(&p->cv_vpkt_not_full);
		pthread_mutex_unlock(&p->mu);

		/* Drop excessively late MDEC or intra-only FFmpeg frames before spending CPU on decode/swscale,
		 * but never drop the initial frame on startup or after a seek. */
		if (allow_drop && pts_ms + drop_lag_ms < clock_ms) {
			if (ff_pkt) av_packet_free(&ff_pkt);
			pthread_mutex_lock(&p->mu);
			p->frames_dropped++;
			pthread_mutex_unlock(&p->mu);
			continue;
		}

		pthread_mutex_lock(&p->mu);
		while (p->vframe_count >= PV_VFRAME_CAP && !p->stop_req && !p->cancel_req && !p->seek_req &&
		       p->seek_gen == my_seek_gen) {
			pthread_cond_wait(&p->cv_vframe_not_full, &p->mu);
		}
		if (p->stop_req || p->cancel_req || p->seek_req || p->seek_gen != my_seek_gen) {
			pthread_mutex_unlock(&p->mu);
			if (ff_pkt) av_packet_free(&ff_pkt);
			continue;
		}
		pv_vframe_t *dst = &p->vframes[p->vframe_tail];
		pthread_mutex_unlock(&p->mu);

		double dec_t0 = pv_monotonic_sec();
		bool decoded = false;
		err[0] = '\0';
		if (is_ff && ff_pkt) {
			decoded = pv_ff_decode_video_pkt(p, ff_pkt, dst);
			av_packet_free(&ff_pkt);
			if (decoded) {
				double dec_ms = (pv_monotonic_sec() - dec_t0) * 1000.0;
				pthread_mutex_lock(&p->mu);
				if (p->seek_req || p->seek_gen != my_seek_gen) {
					pthread_mutex_unlock(&p->mu);
					continue;
				}
				p->vframe_tail = (p->vframe_tail + 1) % PV_VFRAME_CAP;
				p->vframe_count++;
				p->frames_decoded++;
				p->last_decode_ms = dec_ms;
				p->dec_fps_window_frames++;
				double now_d = pv_monotonic_sec();
				if (now_d - p->dec_fps_window_start_sec >= 0.5) {
					p->decoded_fps = (double)p->dec_fps_window_frames / (now_d - p->dec_fps_window_start_sec);
					p->dec_fps_window_start_sec = now_d;
					p->dec_fps_window_frames = 0;
				}
				snprintf(p->decoder_status, sizeof(p->decoder_status), "OK (FFmpeg %s)", p->video_codec);
				pthread_cond_signal(&p->cv_vframe_not_empty);
				pthread_mutex_unlock(&p->mu);

				/* Drain any additional buffered frames produced by this packet */
				while (true) {
					pthread_mutex_lock(&p->mu);
					while (p->vframe_count >= PV_VFRAME_CAP && !p->stop_req && !p->cancel_req && !p->seek_req &&
					       p->seek_gen == my_seek_gen) {
						pthread_cond_wait(&p->cv_vframe_not_full, &p->mu);
					}
					if (p->stop_req || p->cancel_req || p->seek_req || p->seek_gen != my_seek_gen) {
						pthread_mutex_unlock(&p->mu);
						break;
					}
					pv_vframe_t *extra = &p->vframes[p->vframe_tail];
					pthread_mutex_unlock(&p->mu);
					if (!pv_ff_receive_next_video_frame(p, extra)) break;
					pthread_mutex_lock(&p->mu);
					if (p->seek_req || p->seek_gen != my_seek_gen) {
						pthread_mutex_unlock(&p->mu);
						break;
					}
					p->vframe_tail = (p->vframe_tail + 1) % PV_VFRAME_CAP;
					p->vframe_count++;
					p->frames_decoded++;
					p->dec_fps_window_frames++;
					double now_ex = pv_monotonic_sec();
					if (now_ex - p->dec_fps_window_start_sec >= 0.5) {
						p->decoded_fps = (double)p->dec_fps_window_frames / (now_ex - p->dec_fps_window_start_sec);
						p->dec_fps_window_start_sec = now_ex;
						p->dec_fps_window_frames = 0;
					}
					pthread_cond_signal(&p->cv_vframe_not_empty);
					pthread_mutex_unlock(&p->mu);
				}
				continue;
			}
		} else if (have_raw && w > 0 && h > 0 && pv_ensure_vframe_buf(dst, w, h)) {
			int bv = 0;
			decoded = psxdec_mdec_decode_bs_to_yuv420p(raw_scratch, raw_len, w, h,
			                                           dst->y, dst->y_stride,
			                                           dst->u, dst->u_stride,
			                                           dst->v, dst->v_stride,
			                                           &bv, err, sizeof(err));
			dst->pts_ms = pts_ms;
			dst->full_range = true;
			if (decoded && bv > 0 && p->bs_version == 0) {
				p->bs_version = bv;
			}
		}

		double dec_end = pv_monotonic_sec();
		double dec_ms = (dec_end - dec_t0) * 1000.0;
		pthread_mutex_lock(&p->mu);
		if (p->seek_req || p->seek_gen != my_seek_gen) {
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		if (decoded) {
			p->vframe_tail = (p->vframe_tail + 1) % PV_VFRAME_CAP;
			p->vframe_count++;
			p->frames_decoded++;
			p->last_decode_ms = dec_ms;
			p->dec_fps_window_frames++;
			if (dec_end - p->dec_fps_window_start_sec >= 0.5) {
				p->decoded_fps = (double)p->dec_fps_window_frames / (dec_end - p->dec_fps_window_start_sec);
				p->dec_fps_window_start_sec = dec_end;
				p->dec_fps_window_frames = 0;
			}
			snprintf(p->decoder_status, sizeof(p->decoder_status), "OK (BS v%d)", p->bs_version > 0 ? p->bs_version : 2);
			pthread_cond_signal(&p->cv_vframe_not_empty);
		} else {
			p->decoder_errors++;
			if (err[0]) {
				pv_set_failure_locked(p, "MDEC_DECODE", err);
				snprintf(p->decoder_status, sizeof(p->decoder_status), "ERROR: %.52s", err);
			}
		}
		pthread_mutex_unlock(&p->mu);
	}
	free(raw_scratch);
	pthread_mutex_lock(&p->mu);
	p->vdec_exited = true;
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return NULL;
}

static void handle_window_update_on_render_thread(psx_preview_t *p) {
	pv_vframe_t local_last;
	memset(&local_last, 0, sizeof(local_last));
	char gl_err[160];
	gl_err[0] = '\0';

	pthread_mutex_lock(&p->mu);
	if (!p->window_dirty) {
		pthread_mutex_unlock(&p->mu);
		return;
	}
	ANativeWindow *w = p->pending_window;
	uint64_t gen = p->pending_surface_gen;
	p->pending_window = NULL;
	p->window_dirty = false;
	bool should_redraw = (w != NULL && p->has_last_vframe && !p->audio_only &&
	                      pv_copy_vframe(&local_last, &p->last_vframe));
	int scale = p->scale_mode;
	pthread_mutex_unlock(&p->mu);

	pthread_mutex_lock(&p->gl_mu);
	bool ok = psx_gl_set_window_gen(p->gl, w, gen);
	bool redraw_ok = false;
	bool lost_on_redraw = false;
	if (w && ok && should_redraw) {
		redraw_ok = psx_gl_render_yuv420p(
			p->gl,
			local_last.y, local_last.y_stride,
			local_last.u, local_last.u_stride,
			local_last.v, local_last.v_stride,
			local_last.width, local_last.height,
			scale, local_last.full_range, &lost_on_redraw);
	}
	const char *err_src = psx_gl_get_last_error(p->gl);
	if (err_src && err_src[0]) {
		snprintf(gl_err, sizeof(gl_err), "%s", err_src);
	}
	pthread_mutex_unlock(&p->gl_mu);
	free(local_last.y);
	free(local_last.u);
	free(local_last.v);
	if (w) ANativeWindow_release(w);

	pthread_mutex_lock(&p->mu);
	if (w == NULL) {
		p->surface_attached = false;
		if (!p->audio_only && p->has_video) {
			if (p->state == PV_STATE_PLAYING || p->state == PV_STATE_RESUMING) {
				p->resume_after_surface = true;
				p->state = PV_STATE_SURFACE_LOST;
				p->surface_lost = true;
				p->surface_lost_since_sec = pv_monotonic_sec();
			} else if (p->state == PV_STATE_READY) {
				p->state = PV_STATE_WAITING_FOR_SURFACE;
			}
		}
	} else if (ok && !lost_on_redraw) {
		/* ALWAYS clear surface_lost when a replacement window attaches cleanly! */
		p->surface_attached = true;
		p->surface_lost = false;
		p->surface_lost_since_sec = 0.0;
		if (strcmp(p->failure_stage, "EGL_INIT") == 0 || strcmp(p->failure_stage, "SURFACE_LOST") == 0) {
			p->failure_stage[0] = '\0';
			p->error_msg[0] = '\0';
		}
		if (p->state == PV_STATE_SURFACE_LOST || p->state == PV_STATE_WAITING_FOR_SURFACE) {
			if (p->resume_after_surface) {
				p->resume_after_surface = false;
				p->clock_base_ms = p->current_pos_ms;
				p->clock_base_sec = pv_monotonic_sec();
				p->state = PV_STATE_PLAYING;
			} else {
				p->state = PV_STATE_READY;
			}
		}
		(void)redraw_ok;
	} else {
		p->surface_attached = false;
		p->surface_lost = true;
		p->surface_lost_since_sec = pv_monotonic_sec();
		pv_set_failure_locked(p, "EGL_INIT", gl_err[0] ? gl_err : "Failed to initialize EGL surface");
		if (p->state == PV_STATE_PLAYING || p->state == PV_STATE_RESUMING) {
			p->resume_after_surface = true;
			p->state = PV_STATE_SURFACE_LOST;
		}
	}
	pthread_cond_broadcast(&p->cv_state);
	pthread_cond_broadcast(&p->cv_vframe_not_empty);
	pthread_mutex_unlock(&p->mu);
}

static void *render_thread_fn(void *arg) {
	psx_preview_t *p = (psx_preview_t *)arg;
	pv_vframe_t local_vf;
	memset(&local_vf, 0, sizeof(local_vf));
	while (true) {
		pthread_mutex_lock(&p->mu);
		if (p->window_dirty) {
			pthread_mutex_unlock(&p->mu);
			handle_window_update_on_render_thread(p);
			continue;
		}
		if (p->stop_req || p->cancel_req) {
			pthread_mutex_unlock(&p->mu);
			break;
		}

		/* Do NOT pop/discard decoded video frames while surface is detached or lost! */
		bool paused_preview = (p->state == PV_STATE_PAUSED && p->seek_preview_frame && !p->audio_only && p->has_video);
		bool wait_surface = (!p->audio_only && p->has_video && !p->surface_attached);
		if (wait_surface || (p->state == PV_STATE_PAUSED && !paused_preview) ||
		    p->state == PV_STATE_SURFACE_LOST || p->state == PV_STATE_WAITING_FOR_SURFACE) {
			pthread_cond_wait(&p->cv_state, &p->mu);
			pthread_mutex_unlock(&p->mu);
			continue;
		}

		while (p->vframe_count == 0 && !p->video_dec_eof && !p->stop_req && !p->cancel_req &&
		       !p->window_dirty && (p->state == PV_STATE_PLAYING || (p->state == PV_STATE_PAUSED && p->seek_preview_frame))) {
			pthread_cond_wait(&p->cv_vframe_not_empty, &p->mu);
		}
		if (p->stop_req || p->cancel_req) {
			pthread_mutex_unlock(&p->mu);
			break;
		}
		if (p->window_dirty) {
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		paused_preview = (p->state == PV_STATE_PAUSED && p->seek_preview_frame && !p->audio_only && p->has_video);
		if (p->vframe_count == 0 && p->video_dec_eof) {
			if (paused_preview) {
				p->seek_preview_frame = false;
				pthread_cond_broadcast(&p->cv_state);
				pthread_mutex_unlock(&p->mu);
				break;
			}
			if (p->pcm_count == 0 && p->state != PV_STATE_ERROR) {
				p->state = PV_STATE_COMPLETED;
				pthread_cond_broadcast(&p->cv_state);
			}
			pthread_mutex_unlock(&p->mu);
			break;
		}
		if ((!paused_preview && p->state != PV_STATE_PLAYING) || p->vframe_count == 0) {
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		if (p->seek_req) {
			pthread_mutex_unlock(&p->mu);
			continue;
		}

		int slot_idx = p->vframe_head;
		pv_vframe_t *vf = &p->vframes[slot_idx];
		bool is_first = !p->first_vframe_rendered;
		if (!is_first && !paused_preview) {
			int64_t clock_ms = get_playback_clock_ms_locked(p);
			int64_t diff_ms = vf->pts_ms - clock_ms;
			int64_t frame_dur_ms = pv_frame_duration_ms(p);
			int64_t drop_limit = frame_dur_ms * 2;
			if (drop_limit < 45) drop_limit = 45;
			if (drop_limit > 120) drop_limit = 120;

			if (diff_ms < -drop_limit && (p->vframe_count > 1 || diff_ms < -150)) {
				p->vframe_head = (p->vframe_head + 1) % PV_VFRAME_CAP;
				p->vframe_count--;
				p->frames_dropped++;
				pthread_cond_signal(&p->cv_vframe_not_full);
				pthread_mutex_unlock(&p->mu);
				continue;
			}
			if (diff_ms > 3) {
				int64_t wait_ms = diff_ms - 1;
				if (wait_ms > 20) wait_ms = 20;
				struct timespec ts;
				clockid_t clk = p->cv_state_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
				if (clock_gettime(clk, &ts) == 0) {
					ts.tv_sec += (time_t)(wait_ms / 1000LL);
					ts.tv_nsec += (long)((wait_ms % 1000LL) * 1000000LL);
					if (ts.tv_nsec >= 1000000000L) {
						ts.tv_sec += 1;
						ts.tv_nsec -= 1000000000L;
					}
					pthread_cond_timedwait(&p->cv_state, &p->mu, &ts);
				}
				pthread_mutex_unlock(&p->mu);
				continue;
			}
		}

		uint64_t my_seek_gen = p->seek_gen;
		int scale = p->scale_mode;
		bool audio_only = p->audio_only;
		bool full_range = vf->full_range;
		int w = vf->width, h = vf->height;
		int64_t pts = vf->pts_ms;
		bool copied = false;
		if (!audio_only && vf->y && vf->u && vf->v) {
			pv_swap_vframe(&local_vf, vf);
			copied = true;
		}
		pthread_mutex_unlock(&p->mu);

		double ren_t0 = pv_monotonic_sec();
		bool rendered = true;
		bool lost = false;
		char gl_err[160];
		gl_err[0] = '\0';
		if (!audio_only && p->gl && copied) {
			pthread_mutex_lock(&p->gl_mu);
			rendered = psx_gl_render_yuv420p(
				p->gl, local_vf.y, local_vf.y_stride, local_vf.u, local_vf.u_stride,
				local_vf.v, local_vf.v_stride, w, h, scale, full_range, &lost);
			if (!rendered) {
				const char *err_src = psx_gl_get_last_error(p->gl);
				if (err_src && err_src[0]) {
					snprintf(gl_err, sizeof(gl_err), "%s", err_src);
				}
			}
			pthread_mutex_unlock(&p->gl_mu);
		}
		double now = pv_monotonic_sec();
		double ren_ms = (now - ren_t0) * 1000.0;

		pthread_mutex_lock(&p->mu);
		if (p->seek_gen != my_seek_gen || p->seek_req) {
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		if (lost) {
			/* Swap this frame back into vframes so it renders immediately once the surface reattaches! */
			if (copied && p->vframe_head == slot_idx && p->vframe_count > 0) {
				pv_swap_vframe(&local_vf, &p->vframes[slot_idx]);
			}
			p->surface_attached = false;
			p->surface_lost = true;
			p->surface_lost_since_sec = now;
			p->resume_after_surface = !paused_preview;
			if (!paused_preview) {
				p->state = PV_STATE_SURFACE_LOST;
			}
			if (gl_err[0]) {
				pv_set_failure_locked(p, "SURFACE_LOST", gl_err);
			} else {
				pv_set_failure_locked(p, "SURFACE_LOST", "Video surface lost — waiting to reattach");
			}
			pthread_cond_broadcast(&p->cv_state);
			pthread_mutex_unlock(&p->mu);
			continue;
		}

		if (rendered) {
			/* Save last presented frame via zero-copy swap for instant redraw after surface recreation */
			if (!audio_only && copied) {
				pv_swap_vframe(&p->last_vframe, &local_vf);
				p->has_last_vframe = true;
			}
			p->frames_rendered++;
			p->last_render_ms = ren_ms;
			double total_ms = p->last_decode_ms + ren_ms;
			p->frame_time_sum_ms += total_ms;
			p->frame_time_samples++;
			if (total_ms > p->max_frame_time_ms) p->max_frame_time_ms = total_ms;
			if (!p->first_vframe_rendered) {
				p->first_vframe_rendered = true;
				p->clock_base_ms = pts;
				p->clock_base_sec = now;
			}
			if (paused_preview) {
				p->seek_preview_frame = false;
				p->current_pos_ms = pts;
				p->clock_base_ms = pts;
				p->clock_base_sec = now;
				pthread_cond_broadcast(&p->cv_vpkt_not_full);
				pthread_cond_broadcast(&p->cv_state);
			}
			p->fps_window_frames++;
			if (now - p->fps_window_start_sec >= 0.5) {
				p->measured_fps = (double)p->fps_window_frames / (now - p->fps_window_start_sec);
				p->fps_window_start_sec = now;
				p->fps_window_frames = 0;
			}
			if (!p->has_audio) p->current_pos_ms = pts;
		} else {
			p->decoder_errors++;
			if (gl_err[0]) {
				pv_set_failure_locked(p, "GL_RENDER", gl_err);
			}
		}

		p->vframe_head = (p->vframe_head + 1) % PV_VFRAME_CAP;
		p->vframe_count--;
		pthread_cond_signal(&p->cv_vframe_not_full);
		pthread_mutex_unlock(&p->mu);
	}
	free(local_vf.y);
	free(local_vf.u);
	free(local_vf.v);
	if (p->gl) {
		pthread_mutex_lock(&p->gl_mu);
		psx_gl_release_thread(p->gl);
		pthread_mutex_unlock(&p->gl_mu);
	}
	pthread_mutex_lock(&p->mu);
	p->render_exited = true;
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return NULL;
}

static int64_t pv_xa_frames_per_sector(int bps, bool stereo) {
	int64_t per_sg = (bps == 8) ? 112LL : 224LL;
	if (stereo) per_sg /= 2LL;
	return per_sg * 18LL;
}

static int pv_xa_expected_1x_interleave(int sample_rate, int bps, bool stereo) {
	int interleave = stereo ? 2 : 4;
	if (sample_rate == 18900) interleave <<= 1;
	if (bps == 4) interleave <<= 1;
	return interleave;
}

static void pv_snap_fps(double raw_fps, int *out_num, int *out_den) {
	typedef struct { double val; int num; int den; } pv_std_fps_t;
	static const pv_std_fps_t k_std[] = {
		{ 10.0, 10, 1 },
		{ 12.0, 12, 1 },
		{ 15.0, 15, 1 },
		{ 20.0, 20, 1 },
		{ 23.976024, 24000, 1001 },
		{ 24.0, 24, 1 },
		{ 25.0, 25, 1 },
		{ 29.970030, 30000, 1001 },
		{ 30.0, 30, 1 },
		{ 50.0, 50, 1 },
		{ 59.940060, 60000, 1001 },
		{ 60.0, 60, 1 }
	};
	if (!(raw_fps > 1.0) || raw_fps > 65.0) {
		*out_num = 15;
		*out_den = 1;
		return;
	}
	double best_diff = 1e9;
	int best_i = -1;
	for (int i = 0; i < (int)(sizeof(k_std) / sizeof(k_std[0])); i++) {
		double d = fabs(raw_fps - k_std[i].val);
		if (d < best_diff) {
			best_diff = d;
			best_i = i;
		}
	}
	if (best_i >= 0 && best_diff <= 0.85) {
		*out_num = k_std[best_i].num;
		*out_den = k_std[best_i].den;
		return;
	}
	int num = (int)lrint(raw_fps * 1000.0);
	if (num < 1000) num = 15000;
	*out_num = num;
	*out_den = 1000;
}

typedef struct {
	bool has_video;
	bool has_audio;
	int width;
	int height;
	int header_frame_count;
	int bs_version;
	int sample_rate;
	int channels;
	int bits_per_sample;
	int64_t total_sectors;
	int64_t scanned_sectors;
	int64_t audio_sectors;
	int64_t primary_audio_sectors;
	int64_t video_frames;
	int64_t first_vframe_idx;
	int64_t last_vframe_idx;
	int64_t first_audio_idx;
	int64_t audio_gap_sum;
	int64_t audio_gap_count;
	bool has_primary_audio;
	uint8_t primary_audio_file;
	uint8_t primary_audio_chan;
	bool full_scan;
} pv_sector_probe_t;

static void pv_probe_sectors(int fd, int64_t file_size, int sector_size, pv_sector_probe_t *out) {
	memset(out, 0, sizeof(*out));
	out->first_vframe_idx = -1;
	out->last_vframe_idx = -1;
	out->first_audio_idx = -1;
	if (sector_size <= 0 || file_size < sector_size) return;
	out->total_sectors = file_size / (int64_t)sector_size;
	const int64_t max_scan = 65536LL;
	const int64_t sample_cap = 4096LL;
	int64_t limit = (out->total_sectors <= max_scan) ? out->total_sectors : sample_cap;
	out->full_scan = (limit == out->total_sectors);

	const int chunk_sectors = 64;
	uint8_t *io_buf = malloc((size_t)chunk_sectors * (size_t)sector_size);
	if (!io_buf) return;

	bool has_primary = false;
	uint8_t prim_file = 0, prim_chan = 0;
	int64_t prev_prim_audio_idx = -1;
	int64_t sec_idx = 0;
	int sub_off = (sector_size == 2352) ? 16 : 0;
	int data_off = (sector_size == 2352) ? 24 : ((sector_size == 2336) ? 8 : 0);

	lseek(fd, 0, SEEK_SET);
	while (sec_idx < limit) {
		int64_t want_sec = limit - sec_idx;
		if (want_sec > chunk_sectors) want_sec = chunk_sectors;
		size_t want_bytes = (size_t)want_sec * (size_t)sector_size;
		ssize_t r = read(fd, io_buf, want_bytes);
		if (r < sector_size) break;
		int64_t got_sec = (int64_t)(r / sector_size);
		for (int64_t i = 0; i < got_sec; i++) {
			const uint8_t *sec = io_buf + (size_t)i * (size_t)sector_size;
			int64_t cur_idx = sec_idx + i;
			if (sector_size >= 2336) {
				const uint8_t *sub = sec + sub_off;
				if (sub[2] & PSX_CDROM_SECTOR_XA_SUBMODE_AUDIO) {
					out->has_audio = true;
					out->audio_sectors++;
					if (out->channels == 0) {
						out->channels = (sub[3] & 1) ? 2 : 1;
						out->sample_rate = (sub[3] & 4) ? 18900 : 37800;
						out->bits_per_sample = (sub[3] & 16) ? 8 : 4;
					}
					if (!has_primary) {
						has_primary = true;
						prim_file = sub[0];
						prim_chan = sub[1];
						out->has_primary_audio = true;
						out->primary_audio_file = prim_file;
						out->primary_audio_chan = prim_chan;
						out->first_audio_idx = cur_idx;
					}
					if (sub[0] == prim_file && sub[1] == prim_chan) {
						out->primary_audio_sectors++;
						if (prev_prim_audio_idx >= 0) {
							out->audio_gap_sum += (cur_idx - prev_prim_audio_idx);
							out->audio_gap_count++;
						}
						prev_prim_audio_idx = cur_idx;
					}
					continue;
				}
			}
			const uint8_t *sh = sec + data_off;
			if (sh[0] == 0x60 && sh[1] == 0x01) {
				if (!out->has_video) {
					out->has_video = true;
					out->width = (int)pv_le16(sh + 16);
					out->height = (int)pv_le16(sh + 18);
					out->header_frame_count = (int)pv_le16(sh + 8);
					out->bs_version = sh[20 + 6];
				}
				if (pv_le16(sh + 4) == 0) {
					if (out->first_vframe_idx < 0) out->first_vframe_idx = cur_idx;
					out->last_vframe_idx = cur_idx;
					out->video_frames++;
				}
			}
		}
		sec_idx += got_sec;
	}
	out->scanned_sectors = sec_idx;
	free(io_buf);
	lseek(fd, 0, SEEK_SET);
}

static void pv_apply_mode2_probe(psx_preview_t *p, int sector_size, const pv_sector_probe_t *pr) {
	p->has_video = pr->has_video;
	p->has_audio = pr->has_audio;
	p->sector_size = sector_size;
	if (pr->has_audio) {
		p->channels = pr->channels;
		p->sample_rate = pr->sample_rate;
		p->bits_per_sample = pr->bits_per_sample;
	}
	if (pr->has_video) {
		p->width = pr->width;
		p->height = pr->height;
		p->bs_version = pr->bs_version;
	}

	int cd_sps = 150;
	if (pr->has_audio && pr->sample_rate > 0) {
		int exp_1x = pv_xa_expected_1x_interleave(pr->sample_rate, pr->bits_per_sample, pr->channels >= 2);
		if (pr->audio_gap_count >= 1) {
			double avg_gap = (double)pr->audio_gap_sum / (double)pr->audio_gap_count;
			if (avg_gap < (double)exp_1x * 1.5 && avg_gap >= (double)exp_1x * 0.75) {
				cd_sps = 75;
			} else {
				cd_sps = 150;
			}
		}
	}
	p->cd_sectors_per_sec = cd_sps;
	p->has_primary_audio_filter = pr->has_primary_audio;
	p->primary_audio_file = pr->primary_audio_file;
	p->primary_audio_chan = pr->primary_audio_chan;
	if (pr->has_video && pr->has_audio && pr->first_audio_idx >= 0 &&
	    pr->first_vframe_idx > pr->first_audio_idx && cd_sps > 0) {
		int64_t lead_ms = ((pr->first_vframe_idx - pr->first_audio_idx) * 1000LL) / (int64_t)cd_sps;
		if (lead_ms < 0) lead_ms = 0;
		if (lead_ms > 2000) lead_ms = 2000;
		p->video_lead_in_ms = lead_ms;
	} else {
		p->video_lead_in_ms = 0;
	}

	if (!pr->has_video && pr->has_audio && pr->sample_rate > 0) {
		int64_t frames_per_sec = pv_xa_frames_per_sector(pr->bits_per_sample, pr->channels >= 2);
		int64_t est_audio_sectors = pr->total_sectors;
		if (pr->audio_sectors > 0 && pr->scanned_sectors > 0) {
			est_audio_sectors = pr->full_scan
				? pr->audio_sectors
				: (pr->total_sectors * pr->audio_sectors) / pr->scanned_sectors;
			if (est_audio_sectors < 1) est_audio_sectors = pr->audio_sectors;
		}
		p->duration_ms = (est_audio_sectors * frames_per_sec * 1000LL) / (int64_t)pr->sample_rate;
		p->fps_num = 0;
		p->fps_den = 1;
	} else {
		int64_t cd_dur_ms = (pr->total_sectors * 1000LL) / (int64_t)cd_sps;
		int64_t scan_dur_ms = (pr->scanned_sectors * 1000LL) / (int64_t)cd_sps;
		p->duration_ms = cd_dur_ms;

		if (pr->has_audio && pr->sample_rate > 0 && pr->primary_audio_sectors >= 2 &&
		    pr->audio_sectors == pr->primary_audio_sectors && pr->full_scan) {
			int64_t frames_per_sec = pv_xa_frames_per_sector(pr->bits_per_sample, pr->channels >= 2);
			int64_t aud_dur_ms = (pr->audio_sectors * frames_per_sec * 1000LL) / (int64_t)pr->sample_rate;
			if (aud_dur_ms > 0) {
				p->duration_ms = aud_dur_ms;
				scan_dur_ms = aud_dur_ms;
			}
		}

		if (pr->video_frames >= 2 && pr->last_vframe_idx > pr->first_vframe_idx) {
			double span_sectors = (double)(pr->last_vframe_idx - pr->first_vframe_idx);
			double raw_fps = ((double)(pr->video_frames - 1) * (double)cd_sps) / span_sectors;
			pv_snap_fps(raw_fps, &p->fps_num, &p->fps_den);
		} else if (pr->video_frames >= 2 && scan_dur_ms > 0) {
			double raw_fps = ((double)pr->video_frames * 1000.0) / (double)scan_dur_ms;
			pv_snap_fps(raw_fps, &p->fps_num, &p->fps_den);
		} else {
			p->fps_num = 15;
			p->fps_den = 1;
		}

		if (pr->full_scan && pr->video_frames > 0) {
			p->frame_count = (int)pr->video_frames;
		} else if (pr->header_frame_count > 0) {
			p->frame_count = pr->header_frame_count;
		} else if (p->fps_num > 0 && p->duration_ms > 0) {
			p->frame_count = (int)((p->duration_ms * (int64_t)p->fps_num) / (1000LL * (int64_t)p->fps_den));
		}
	}
	p->is_seekable = (p->duration_ms > 0);
}

static bool detect_and_populate_psx(psx_preview_t *p, const psx_preview_open_opts_t *opts) {
	uint8_t buf[2352 * 4];
	memset(buf, 0, sizeof(buf));
	lseek(p->fd, 0, SEEK_SET);
	ssize_t n = read(p->fd, buf, sizeof(buf));
	lseek(p->fd, 0, SEEK_SET);
	if (n < 16) return false;

	int hint = opts ? opts->format_hint : -1;

	/* ADP (AIFF-APCM) */
	if ((hint < 0 || hint == FORMAT_ADP) && n >= 54 &&
	    memcmp(buf, "FORM", 4) == 0 && memcmp(buf + 8, "AIFF", 4) == 0 &&
	    memcmp(buf + 12, "COMM", 4) == 0 && memcmp(buf + 38, "APCM", 4) == 0) {
		p->psx_format = FORMAT_ADP;
		p->has_audio = true;
		p->channels = (int)pv_be16(buf + 20);
		p->bits_per_sample = (int)pv_be16(buf + 26);
		p->sample_rate = (int)psxdec_decode_ieee_extended(buf + 28);
		p->adp_block_size = pv_be32(buf + 50);
		if (p->adp_block_size == 0 || p->adp_block_size > 8192) p->adp_block_size = 2324;
		p->sector_size = (int)p->adp_block_size;
		p->data_offset = 54;
		uint32_t frames = pv_be32(buf + 22);
		if (p->sample_rate > 0) p->duration_ms = ((int64_t)frames * 1000LL) / (int64_t)p->sample_rate;
		p->is_seekable = (p->duration_ms > 0);
		snprintf(p->format_name, sizeof(p->format_name), "PSX ADP");
		snprintf(p->audio_codec, sizeof(p->audio_codec), "APCM (%d-bit)", p->bits_per_sample);
		return true;
	}

	/* VAGp / VAGi */
	if ((hint < 0 || hint == FORMAT_VAG || hint == FORMAT_VAGI) && n >= 0x30 &&
	    memcmp(buf, "VAG", 3) == 0 && (buf[3] == 'p' || buf[3] == 'i')) {
		bool is_i = (buf[3] == 'i');
		p->psx_format = is_i ? FORMAT_VAGI : FORMAT_VAG;
		p->has_audio = true;
		p->interleave = is_i ? (int)pv_le32(buf + 0x08) : 0;
		uint32_t len_ch = pv_be32(buf + 0x0C);
		p->sample_rate = (int)pv_be32(buf + 0x10);
		p->channels = is_i ? (buf[0x1E] > 0 ? buf[0x1E] : 2) : 1;
		p->bits_per_sample = 4;
		p->sector_size = 16;
		p->data_offset = is_i ? ((((int64_t)0x30 + 2047) & ~2047) < p->file_size ? ((0x30 + 2047) & ~2047) : 0x30) : 0x30;
		if (p->sample_rate > 0 && len_ch > 0) {
			p->duration_ms = (((int64_t)(len_ch / 16) * 28LL) * 1000LL) / (int64_t)p->sample_rate;
		}
		p->is_seekable = (p->duration_ms > 0);
		snprintf(p->format_name, sizeof(p->format_name), is_i ? "PSX VAGI" : "PSX VAG");
		snprintf(p->audio_codec, sizeof(p->audio_codec), "SPU-ADPCM");
		return true;
	}

	/* Raw CD Mode 2 (2352 bytes/sector): STRCD / XACD
	 * Tolerate minor trailing padding when two consecutive sync headers match. */
	if (n >= 2352 && memcmp(buf, PV_CD_SYNC, 12) == 0 &&
	    ((p->file_size % 2352) == 0 || (n >= 2352 * 2 && memcmp(buf + 2352, PV_CD_SYNC, 12) == 0))) {
		pv_sector_probe_t pr;
		pv_probe_sectors(p->fd, p->file_size, 2352, &pr);
		if (pr.has_video || pr.has_audio) {
			p->psx_format = pr.has_video ? FORMAT_STRCD : FORMAT_XACD;
			pv_apply_mode2_probe(p, 2352, &pr);
			snprintf(p->format_name, sizeof(p->format_name), pr.has_video ? "PSX STRCD" : "PSX XACD");
			if (pr.has_video) snprintf(p->video_codec, sizeof(p->video_codec), "MDEC (BS v%d)", p->bs_version);
			if (pr.has_audio) snprintf(p->audio_codec, sizeof(p->audio_codec), "XA-ADPCM");
			return true;
		}
	}

	/* 2336-byte Mode 2 XA: STR / XA */
	if (n >= 2336 && memcmp(buf, buf + 4, 4) == 0 &&
	    ((p->file_size % 2336) == 0 || (n >= 2336 * 2 && memcmp(buf + 2336, buf + 2336 + 4, 4) == 0))) {
		pv_sector_probe_t pr;
		pv_probe_sectors(p->fd, p->file_size, 2336, &pr);
		if (pr.has_video || pr.has_audio) {
			p->psx_format = pr.has_video ? FORMAT_STR : FORMAT_XA;
			pv_apply_mode2_probe(p, 2336, &pr);
			snprintf(p->format_name, sizeof(p->format_name), pr.has_video ? "PSX STR" : "PSX XA");
			if (pr.has_video) snprintf(p->video_codec, sizeof(p->video_codec), "MDEC (BS v%d)", p->bs_version);
			if (pr.has_audio) snprintf(p->audio_codec, sizeof(p->audio_codec), "XA-ADPCM");
			return true;
		}
	}

	/* 2048-byte STRV */
	if ((hint < 0 || hint == FORMAT_STRV) && n >= 2048 && (p->file_size % 2048) == 0 &&
	    buf[0] == 0x60 && buf[1] == 0x01) {
		pv_sector_probe_t pr;
		pv_probe_sectors(p->fd, p->file_size, 2048, &pr);
		p->psx_format = FORMAT_STRV;
		pr.has_video = true;
		pr.has_audio = false;
		if (pr.width == 0) pr.width = (int)pv_le16(buf + 16);
		if (pr.height == 0) pr.height = (int)pv_le16(buf + 18);
		if (pr.bs_version == 0) pr.bs_version = buf[20 + 6];
		pv_apply_mode2_probe(p, 2048, &pr);
		snprintf(p->format_name, sizeof(p->format_name), "PSX STRV");
		snprintf(p->video_codec, sizeof(p->video_codec), "MDEC (BS v%d)", p->bs_version);
		return true;
	}

	/* SBS concatenated BS frames */
	if ((hint < 0 || hint == FORMAT_SBS) && n >= 8 && buf[3] == 0x38) {
		if (buf[6] != 0x02 && buf[6] != 0x03) {
			pv_set_failure_locked(p, "BS_VERSION", "Unsupported BS bitstream version (only BS v2/v3 supported)");
			return false;
		}
		p->psx_format = FORMAT_SBS;
		p->has_video = true;
		p->bs_version = buf[6];
		p->width = (opts && opts->manual_width >= 16) ? opts->manual_width : 320;
		p->height = (opts && opts->manual_height >= 16) ? opts->manual_height : 240;
		p->sbs_align = (opts && opts->manual_sbs_align >= 1024) ? opts->manual_sbs_align : 65536;
		p->fps_num = 15; p->fps_den = 1;
		p->is_seekable = (p->sbs_align > 0 && (p->file_size % p->sbs_align) == 0);
		if (p->is_seekable) {
			p->frame_count = (int)(p->file_size / p->sbs_align);
			p->duration_ms = ((int64_t)p->frame_count * 1000LL) / 15LL;
		}
		snprintf(p->format_name, sizeof(p->format_name), "PSX SBS");
		snprintf(p->video_codec, sizeof(p->video_codec), "MDEC (BS v%d)", p->bs_version);
		return true;
	}

	/* Explicit headerless SPU / SPUI when hinted by caller */
	if ((hint == FORMAT_SPU || hint == FORMAT_SPUI) && p->file_size > 0 && (p->file_size % 16) == 0) {
		p->psx_format = hint;
		p->has_audio = true;
		p->sample_rate = (opts && opts->manual_sample_rate > 0) ? opts->manual_sample_rate : 44100;
		p->channels = (hint == FORMAT_SPUI) ? ((opts && opts->manual_channels == 2) ? 2 : 1) : 1;
		p->interleave = (hint == FORMAT_SPUI) ? ((opts && opts->manual_interleave >= 16) ? opts->manual_interleave : 2048) : 0;
		p->bits_per_sample = 4;
		p->sector_size = 16;
		p->duration_ms = ((p->file_size / (16LL * (int64_t)p->channels)) * 28LL * 1000LL) / (int64_t)p->sample_rate;
		p->is_seekable = (p->duration_ms > 0);
		snprintf(p->format_name, sizeof(p->format_name), hint == FORMAT_SPUI ? "PSX SPUI" : "PSX SPU");
		snprintf(p->audio_codec, sizeof(p->audio_codec), "SPU-ADPCM");
		return true;
	}
	return false;
}

/* ---------------- Public API ---------------- */

psx_preview_t *psx_preview_create(void) {
	psx_preview_t *p = calloc(1, sizeof(*p));
	if (!p) return NULL;
	pthread_mutex_init(&p->mu, NULL);
	pthread_mutex_init(&p->gl_mu, NULL);
	pthread_cond_init(&p->cv_vpkt_not_full, NULL);
	pthread_cond_init(&p->cv_vpkt_not_empty, NULL);
	pthread_cond_init(&p->cv_vframe_not_full, NULL);
	pthread_cond_init(&p->cv_vframe_not_empty, NULL);
	pthread_cond_init(&p->cv_pcm_not_full, NULL);
	pthread_cond_init(&p->cv_pcm_not_empty, NULL);
	pthread_condattr_t cattr;
	p->cv_state_monotonic = false;
	if (pthread_condattr_init(&cattr) == 0) {
		if (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0 &&
		    pthread_cond_init(&p->cv_state, &cattr) == 0) {
			p->cv_state_monotonic = true;
		}
		pthread_condattr_destroy(&cattr);
	}
	if (!p->cv_state_monotonic) {
		pthread_cond_init(&p->cv_state, NULL);
	}
	p->fd = -1;
	p->psx_format = -1;
	p->ff_v_idx = -1;
	p->ff_a_idx = -1;
	p->loop_point_ms = -1;
	p->volume = 1.0f;
	p->video_anchor_ms = INT64_MIN;
	p->last_video_pts_ms = INT64_MIN;
	snprintf(p->decoder_status, sizeof(p->decoder_status), "IDLE");
	p->pcm_ring = calloc(1, PV_PCM_RING_BYTES);
	p->gl = psx_gl_create();
	if (!p->pcm_ring || !p->gl) {
		psx_preview_destroy(p);
		return NULL;
	}
	return p;
}

static void stop_threads_unlocked(psx_preview_t *p) {
	pthread_mutex_lock(&p->mu);
	if (!p->threads_running) {
		pthread_mutex_unlock(&p->mu);
		return;
	}
	p->stop_req = true;
	pthread_cond_broadcast(&p->cv_vpkt_not_full);
	pthread_cond_broadcast(&p->cv_vpkt_not_empty);
	pthread_cond_broadcast(&p->cv_vframe_not_full);
	pthread_cond_broadcast(&p->cv_vframe_not_empty);
	pthread_cond_broadcast(&p->cv_pcm_not_full);
	pthread_cond_broadcast(&p->cv_pcm_not_empty);
	pthread_cond_broadcast(&p->cv_state);
	pthread_t dt = p->demux_th, vt = p->vdec_th, rt = p->render_th;
	bool hv = p->has_video;
	p->threads_running = false;
	pthread_mutex_unlock(&p->mu);

	pthread_join(dt, NULL);
	if (hv) {
		pthread_join(vt, NULL);
		pthread_join(rt, NULL);
	}
}

static void close_media_unlocked(psx_preview_t *p) {
	stop_threads_unlocked(p);
	pv_ff_close(p);
	pthread_mutex_lock(&p->mu);
	pv_clear_queues_locked(p);
	if (p->fd >= 0) {
		close(p->fd);
		p->fd = -1;
	}
	p->has_video = p->has_audio = false;
	p->use_ffmpeg_demux = false;
	p->psx_format = -1;
	p->file_size = 0;
	p->duration_ms = 0;
	p->width = p->height = 0;
	p->bs_version = 0;
	p->sample_rate = p->channels = p->bits_per_sample = 0;
	p->current_pos_ms = 0;
	pv_reset_audio_clock_locked(p, 0);
	p->first_vframe_rendered = false;
	p->first_frame_wait_start_sec = 0.0;
	p->audio_sync_pending = false;
	p->audio_sync_skipped_pkts = 0;
	p->video_anchor_ms = INT64_MIN;
	p->last_video_pts_ms = INT64_MIN;
	p->has_last_vframe = false;
	p->cd_sectors_per_sec = 0;
	p->has_primary_audio_filter = false;
	p->primary_audio_file = 0;
	p->primary_audio_chan = 0;
	p->video_lead_in_ms = 0;
	p->demux_eof = p->video_dec_eof = false;
	p->stop_req = p->cancel_req = false;
	p->resume_after_surface = false;
	p->failure_stage[0] = '\0';
	p->error_msg[0] = '\0';
	snprintf(p->decoder_status, sizeof(p->decoder_status), "IDLE");
	p->state = PV_STATE_IDLE;
	pthread_mutex_unlock(&p->mu);
}

void psx_preview_destroy(psx_preview_t *p) {
	if (!p) return;
	close_media_unlocked(p);
	for (int i = 0; i < PV_VPKT_CAP; i++) {
		free(p->vpkts[i].data);
		if (p->vpkts[i].ff_pkt) av_packet_free(&p->vpkts[i].ff_pkt);
	}
	for (int i = 0; i < PV_VFRAME_CAP; i++) {
		free(p->vframes[i].y);
		free(p->vframes[i].u);
		free(p->vframes[i].v);
	}
	free(p->last_vframe.y);
	free(p->last_vframe.u);
	free(p->last_vframe.v);
	free(p->pcm_ring);
	if (p->pending_window) {
		ANativeWindow_release(p->pending_window);
		p->pending_window = NULL;
	}
	pthread_mutex_lock(&p->gl_mu);
	if (p->gl) {
		psx_gl_destroy(p->gl);
		p->gl = NULL;
	}
	pthread_mutex_unlock(&p->gl_mu);
	pthread_cond_destroy(&p->cv_vpkt_not_full);
	pthread_cond_destroy(&p->cv_vpkt_not_empty);
	pthread_cond_destroy(&p->cv_vframe_not_full);
	pthread_cond_destroy(&p->cv_vframe_not_empty);
	pthread_cond_destroy(&p->cv_pcm_not_full);
	pthread_cond_destroy(&p->cv_pcm_not_empty);
	pthread_cond_destroy(&p->cv_state);
	pthread_mutex_destroy(&p->gl_mu);
	pthread_mutex_destroy(&p->mu);
	free(p);
}

bool psx_preview_open_fd(psx_preview_t *p, int fd, const char *name_hint, const psx_preview_open_opts_t *opts) {
	if (!p || fd < 0) return false;
	double t0 = pv_monotonic_sec();
	close_media_unlocked(p);

	pthread_mutex_lock(&p->mu);
	p->state = PV_STATE_OPENING_FILE;
	pthread_mutex_unlock(&p->mu);

	int dup_fd = dup(fd);
	if (dup_fd < 0) {
		pthread_mutex_lock(&p->mu);
		pv_set_failure_locked(p, "OPEN_FILE", strerror(errno));
		p->state = PV_STATE_ERROR;
		pthread_mutex_unlock(&p->mu);
		return false;
	}
	struct stat st;
	if (fstat(dup_fd, &st) != 0) {
		close(dup_fd);
		pthread_mutex_lock(&p->mu);
		pv_set_failure_locked(p, "FSTAT", strerror(errno));
		p->state = PV_STATE_ERROR;
		pthread_mutex_unlock(&p->mu);
		return false;
	}

	pthread_mutex_lock(&p->mu);
	p->fd = dup_fd;
	p->file_size = (int64_t)st.st_size;
	p->error_msg[0] = '\0';
	p->failure_stage[0] = '\0';
	snprintf(p->file_name, sizeof(p->file_name), "%s", (name_hint && name_hint[0]) ? name_hint : "media");
	p->video_codec[0] = '\0';
	p->audio_codec[0] = '\0';
	p->format_name[0] = '\0';
	p->state = PV_STATE_DETECTING_STREAMS;
	pthread_mutex_unlock(&p->mu);

	bool ok = detect_and_populate_psx(p, opts);
	if (!ok && p->psx_format < 0 && strcmp(p->failure_stage, "BS_VERSION") != 0) {
		ok = pv_ff_open(p, dup_fd, name_hint);
	}
	if (!ok) {
		pthread_mutex_lock(&p->mu);
		if (!p->error_msg[0]) {
			pv_set_failure_locked(p, "STREAM_DETECTION", "Unsupported or invalid PSX media format");
		}
		if (p->fd >= 0) {
			close(p->fd);
			p->fd = -1;
		}
		snprintf(p->decoder_status, sizeof(p->decoder_status), "ERROR");
		p->state = PV_STATE_ERROR;
		pthread_mutex_unlock(&p->mu);
		return false;
	}

	/* Validate native BS version on STR/STRCD/STRV/SBS upfront for clear diagnostics */
	if (p->has_video && !p->use_ffmpeg_demux && p->bs_version != 0 &&
	    p->bs_version != 2 && p->bs_version != 3) {
		char msg[160];
		snprintf(msg, sizeof(msg), "Unsupported PSX BS version v%d (only BS v2/v3 supported natively)", p->bs_version);
		pthread_mutex_lock(&p->mu);
		pv_set_failure_locked(p, "BS_VERSION", msg);
		snprintf(p->decoder_status, sizeof(p->decoder_status), "UNSUPPORTED BS v%d", p->bs_version);
		if (!p->has_audio) {
			close(p->fd);
			p->fd = -1;
			p->state = PV_STATE_ERROR;
			pthread_mutex_unlock(&p->mu);
			return false;
		}
		pthread_mutex_unlock(&p->mu);
	}

	pthread_mutex_lock(&p->mu);
	p->frames_decoded = p->frames_rendered = p->frames_dropped = p->decoder_errors = 0;
	p->fps_window_frames = 0;
	p->measured_fps = 0.0;
	p->dec_fps_window_frames = 0;
	p->decoded_fps = 0.0;
	p->last_decode_ms = 0.0;
	p->last_render_ms = 0.0;
	p->frame_time_sum_ms = 0.0;
	p->max_frame_time_ms = 0.0;
	p->frame_time_samples = 0;
	p->surface_lost = false;
	p->seek_req = false;
	p->has_pending_seek = false;
	p->seek_preview_frame = false;
	p->seek_sync_audio_pts = false;
	p->demux_exited = p->vdec_exited = p->render_exited = false;
	p->init_time_ms = (pv_monotonic_sec() - t0) * 1000.0;
	if (p->has_video && !p->audio_only && !p->surface_attached) {
		p->state = PV_STATE_WAITING_FOR_SURFACE;
		snprintf(p->decoder_status, sizeof(p->decoder_status), "READY (waiting for surface)");
	} else {
		p->state = PV_STATE_READY;
		snprintf(p->decoder_status, sizeof(p->decoder_status), "READY");
	}
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return true;
}

void psx_preview_set_window(psx_preview_t *p, ANativeWindow *window) {
	if (!p) return;
	if (window) ANativeWindow_acquire(window);

	pthread_mutex_lock(&p->mu);
	uint64_t next_gen = ++p->surface_gen;
	if (p->pending_window) {
		ANativeWindow_release(p->pending_window);
		p->pending_window = NULL;
	}
	if (!p->threads_running) {
		pv_vframe_t local_last;
		memset(&local_last, 0, sizeof(local_last));
		char gl_err[160];
		gl_err[0] = '\0';
		p->window_dirty = false;
		bool should_redraw = (window != NULL && p->has_last_vframe && !p->audio_only &&
		                      pv_copy_vframe(&local_last, &p->last_vframe));
		int scale = p->scale_mode;
		pthread_mutex_unlock(&p->mu);

		pthread_mutex_lock(&p->gl_mu);
		bool ok = psx_gl_set_window_gen(p->gl, window, next_gen);
		if (window && ok && should_redraw) {
			bool lost = false;
			(void)psx_gl_render_yuv420p(
				p->gl,
				local_last.y, local_last.y_stride,
				local_last.u, local_last.u_stride,
				local_last.v, local_last.v_stride,
				local_last.width, local_last.height,
				scale, local_last.full_range, &lost);
		}
		const char *err_src = psx_gl_get_last_error(p->gl);
		if (err_src && err_src[0]) {
			snprintf(gl_err, sizeof(gl_err), "%s", err_src);
		}
		/* Release EGLContext binding from the caller/UI thread so render_thread_fn
		 * can bind it without EGL_BAD_ACCESS once playback starts. */
		psx_gl_release_thread(p->gl);
		pthread_mutex_unlock(&p->gl_mu);
		free(local_last.y);
		free(local_last.u);
		free(local_last.v);
		if (window) ANativeWindow_release(window);

		pthread_mutex_lock(&p->mu);
		if (!window) {
			p->surface_attached = false;
			if (p->state == PV_STATE_READY && p->has_video && !p->audio_only) {
				p->state = PV_STATE_WAITING_FOR_SURFACE;
			}
		} else if (ok) {
			p->surface_attached = true;
			p->surface_lost = false;
			p->surface_lost_since_sec = 0.0;
			if (strcmp(p->failure_stage, "EGL_INIT") == 0 || strcmp(p->failure_stage, "SURFACE_LOST") == 0) {
				p->failure_stage[0] = '\0';
				p->error_msg[0] = '\0';
			}
			if (p->state == PV_STATE_WAITING_FOR_SURFACE || p->state == PV_STATE_SURFACE_LOST) {
				p->state = PV_STATE_READY;
			}
		} else {
			p->surface_attached = false;
			p->surface_lost = true;
			pv_set_failure_locked(p, "EGL_INIT", gl_err[0] ? gl_err : "EGL surface creation failed");
		}
		pthread_cond_broadcast(&p->cv_state);
		pthread_mutex_unlock(&p->mu);
		return;
	}

	p->pending_window = window;
	p->pending_surface_gen = next_gen;
	p->window_dirty = true;
	pthread_cond_broadcast(&p->cv_vframe_not_empty);
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
}

void psx_preview_set_options(psx_preview_t *p, int scale_mode, bool audio_only, bool perf_mode) {
	if (!p) return;
	pthread_mutex_lock(&p->mu);
	p->scale_mode = scale_mode;
	p->audio_only = audio_only;
	p->perf_mode = perf_mode;
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
}

void psx_preview_set_volume(psx_preview_t *p, float volume, bool muted) {
	if (!p) return;
	if (volume < 0.0f) volume = 0.0f;
	if (volume > 1.0f) volume = 1.0f;
	pthread_mutex_lock(&p->mu);
	p->volume = volume;
	p->muted = muted;
	pthread_mutex_unlock(&p->mu);
}

void psx_preview_set_audio_delay_ms(psx_preview_t *p, int64_t delay_ms) {
	if (!p) return;
	if (delay_ms < 0) delay_ms = 0;
	if (delay_ms > 1000) delay_ms = 1000;
	pthread_mutex_lock(&p->mu);
	p->audio_output_delay_ms = delay_ms;
	pthread_mutex_unlock(&p->mu);
}

int psx_preview_start(psx_preview_t *p) {
	if (!p) return -1;
	pthread_mutex_lock(&p->mu);
	if (p->state == PV_STATE_IDLE || p->state == PV_STATE_ERROR) {
		pthread_mutex_unlock(&p->mu);
		return -1;
	}
	if (p->threads_running && p->state != PV_STATE_COMPLETED) {
		p->state = (!p->surface_attached && p->has_video && !p->audio_only)
			? PV_STATE_SURFACE_LOST : PV_STATE_PLAYING;
		if (p->state == PV_STATE_SURFACE_LOST) p->resume_after_surface = true;
		p->clock_base_ms = p->current_pos_ms;
		p->clock_base_sec = pv_monotonic_sec();
		pthread_cond_broadcast(&p->cv_state);
		pthread_mutex_unlock(&p->mu);
		return 0;
	}
	bool need_join = p->threads_running;
	pthread_mutex_unlock(&p->mu);
	if (need_join) {
		stop_threads_unlocked(p);
	}
	pthread_mutex_lock(&p->mu);
	bool pending_seek = p->has_pending_seek;
	int64_t start_ms = pending_seek ? p->seek_target_ms : 0;
	if (!p->use_ffmpeg_demux && p->fd >= 0) {
		lseek(p->fd, (off_t)p->data_offset, SEEK_SET);
	}
	pv_clear_queues_locked(p);
	p->stop_req = p->cancel_req = p->demux_eof = p->video_dec_eof = false;
	p->demux_exited = p->vdec_exited = p->render_exited = false;
	p->seek_req = pending_seek;
	p->has_pending_seek = false;
	p->seek_preview_frame = false;
	p->seek_sync_audio_pts = (pending_seek && p->use_ffmpeg_demux);
	p->audio_sync_pending = p->use_ffmpeg_demux && p->has_audio;
	p->audio_sync_skipped_pkts = 0;
	p->video_anchor_ms = INT64_MIN;
	p->last_video_pts_ms = INT64_MIN;
	p->surface_lost = false;
	p->resume_after_surface = false;
	p->state = (!p->surface_attached && p->has_video && !p->audio_only)
		? PV_STATE_WAITING_FOR_SURFACE : PV_STATE_PLAYING;
	if (p->state == PV_STATE_WAITING_FOR_SURFACE) {
		p->resume_after_surface = true;
	}
	p->clock_base_ms = start_ms;
	p->current_pos_ms = start_ms;
	pv_reset_audio_clock_locked(p, pending_seek ? start_ms : 0);
	p->first_vframe_rendered = false;
	p->first_frame_wait_start_sec = 0.0;
	p->has_last_vframe = false;
	p->clock_base_sec = pv_monotonic_sec();
	p->fps_window_start_sec = p->clock_base_sec;
	p->fps_window_frames = 0;
	p->measured_fps = 0.0;
	p->dec_fps_window_start_sec = p->clock_base_sec;
	p->dec_fps_window_frames = 0;
	p->decoded_fps = 0.0;
	p->threads_running = true;

	bool hv = p->has_video;
	int rc = pthread_create(&p->demux_th, NULL, demux_thread_fn, p);
	if (rc == 0 && hv) {
		rc = pthread_create(&p->vdec_th, NULL, vdec_thread_fn, p);
		if (rc == 0) {
			rc = pthread_create(&p->render_th, NULL, render_thread_fn, p);
		}
	}
	if (rc != 0) {
		p->stop_req = true;
		p->threads_running = false;
		pv_set_failure_locked(p, "THREAD_INIT", "Failed to start playback threads");
		p->state = PV_STATE_ERROR;
	}
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return rc == 0 ? 0 : -1;
}

int psx_preview_pause(psx_preview_t *p) {
	if (!p) return -1;
	pthread_mutex_lock(&p->mu);
	if (p->state == PV_STATE_PLAYING || p->state == PV_STATE_SURFACE_LOST ||
	    p->state == PV_STATE_RESUMING || p->state == PV_STATE_BUFFERING) {
		p->current_pos_ms = get_playback_clock_ms_locked(p);
		p->resume_after_surface = false;
		p->state = PV_STATE_PAUSED;
		pthread_cond_broadcast(&p->cv_state);
	}
	pthread_mutex_unlock(&p->mu);
	return 0;
}

int psx_preview_resume(psx_preview_t *p) {
	if (!p) return -1;
	pthread_mutex_lock(&p->mu);
	if (p->state == PV_STATE_PAUSED) {
		double now = pv_monotonic_sec();
		p->clock_base_ms = p->current_pos_ms;
		p->clock_base_sec = now;
		p->audio_clock_anchor_ms = p->current_pos_ms;
		p->audio_clock_anchor_sec = 0.0;
		p->fps_window_start_sec = now;
		p->fps_window_frames = 0;
		p->dec_fps_window_start_sec = now;
		p->dec_fps_window_frames = 0;
		if (!p->surface_attached && p->has_video && !p->audio_only) {
			p->resume_after_surface = true;
			p->state = PV_STATE_SURFACE_LOST;
		} else {
			p->state = PV_STATE_PLAYING;
		}
		pthread_cond_broadcast(&p->cv_state);
		pthread_cond_broadcast(&p->cv_vframe_not_empty);
		pthread_cond_broadcast(&p->cv_pcm_not_empty);
	}
	pthread_mutex_unlock(&p->mu);
	return 0;
}

int psx_preview_stop(psx_preview_t *p) {
	if (!p) return -1;
	stop_threads_unlocked(p);
	pthread_mutex_lock(&p->mu);
	pv_clear_queues_locked(p);
	p->current_pos_ms = 0;
	pv_reset_audio_clock_locked(p, 0);
	p->first_vframe_rendered = false;
	p->first_frame_wait_start_sec = 0.0;
	p->audio_sync_pending = false;
	p->audio_sync_skipped_pkts = 0;
	p->video_anchor_ms = INT64_MIN;
	p->last_video_pts_ms = INT64_MIN;
	p->has_last_vframe = false;
	p->demux_eof = p->video_dec_eof = false;
	p->demux_exited = p->vdec_exited = p->render_exited = false;
	p->stop_req = false;
	p->seek_req = false;
	p->has_pending_seek = false;
	p->seek_preview_frame = false;
	p->seek_sync_audio_pts = false;
	p->resume_after_surface = false;
	p->surface_lost = false;
	if (p->fd >= 0) {
		if (!p->use_ffmpeg_demux) {
			lseek(p->fd, (off_t)p->data_offset, SEEK_SET);
		}
		p->state = PV_STATE_STOPPED;
	}
	pthread_mutex_unlock(&p->mu);
	return 0;
}

int psx_preview_seek(psx_preview_t *p, int64_t target_ms) {
	if (!p) return -1;
	pthread_mutex_lock(&p->mu);
	if (!p->is_seekable || p->duration_ms <= 0) {
		pthread_mutex_unlock(&p->mu);
		return -1;
	}
	if (target_ms < 0) target_ms = 0;
	if (target_ms > p->duration_ms) target_ms = p->duration_ms;

	bool was_paused = (p->state == PV_STATE_PAUSED);
	bool was_completed = (p->state == PV_STATE_COMPLETED);
	bool need_restart = p->threads_running && (
		was_completed ||
		p->demux_exited ||
		(p->has_video && (p->vdec_exited || p->render_exited))
	);

	p->seek_gen++;
	pv_clear_queues_locked(p);
	p->seek_target_ms = target_ms;
	p->seek_req = true;
	p->seek_sync_audio_pts = p->use_ffmpeg_demux;
	p->audio_sync_pending = p->use_ffmpeg_demux && p->has_audio;
	p->audio_sync_skipped_pkts = 0;
	p->video_anchor_ms = INT64_MIN;
	p->last_video_pts_ms = INT64_MIN;
	p->seek_preview_frame = (was_paused && p->has_video && !p->audio_only);
	p->demux_eof = false;
	p->video_dec_eof = false;
	p->current_pos_ms = target_ms;
	p->clock_base_ms = target_ms;
	p->clock_base_sec = pv_monotonic_sec();
	p->fps_window_start_sec = p->clock_base_sec;
	p->fps_window_frames = 0;
	p->dec_fps_window_start_sec = p->clock_base_sec;
	p->dec_fps_window_frames = 0;
	p->first_vframe_rendered = false;
	p->first_frame_wait_start_sec = 0.0;
	pv_reset_audio_clock_locked(p, target_ms);

	if (!p->threads_running) {
		p->has_pending_seek = true;
		pthread_cond_broadcast(&p->cv_state);
		pthread_mutex_unlock(&p->mu);
		return 0;
	}

	if (need_restart) {
		p->has_pending_seek = true;
		if (was_completed) {
			p->state = PV_STATE_PLAYING;
		}
		pthread_mutex_unlock(&p->mu);
		stop_threads_unlocked(p);
		int rc = psx_preview_start(p);
		if (rc == 0 && was_paused) {
			pthread_mutex_lock(&p->mu);
			p->state = PV_STATE_PAUSED;
			p->seek_preview_frame = (p->has_video && !p->audio_only);
			pthread_cond_broadcast(&p->cv_state);
			pthread_mutex_unlock(&p->mu);
		}
		return rc;
	}

	pthread_cond_broadcast(&p->cv_vpkt_not_full);
	pthread_cond_broadcast(&p->cv_vpkt_not_empty);
	pthread_cond_broadcast(&p->cv_vframe_not_full);
	pthread_cond_broadcast(&p->cv_vframe_not_empty);
	pthread_cond_broadcast(&p->cv_pcm_not_full);
	pthread_cond_broadcast(&p->cv_pcm_not_empty);
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
	return 0;
}

void psx_preview_cancel(psx_preview_t *p) {
	if (!p) return;
	pthread_mutex_lock(&p->mu);
	p->cancel_req = true;
	p->stop_req = true;
	pthread_cond_broadcast(&p->cv_vpkt_not_full);
	pthread_cond_broadcast(&p->cv_vpkt_not_empty);
	pthread_cond_broadcast(&p->cv_vframe_not_full);
	pthread_cond_broadcast(&p->cv_vframe_not_empty);
	pthread_cond_broadcast(&p->cv_pcm_not_full);
	pthread_cond_broadcast(&p->cv_pcm_not_empty);
	pthread_cond_broadcast(&p->cv_state);
	pthread_mutex_unlock(&p->mu);
}

int64_t psx_preview_get_position_ms(psx_preview_t *p) {
	if (!p) return 0;
	pthread_mutex_lock(&p->mu);
	int64_t pos = get_playback_clock_ms_locked(p);
	pthread_mutex_unlock(&p->mu);
	return pos;
}

int psx_preview_read_audio_pcm(psx_preview_t *p, uint8_t *out_buf, int max_bytes) {
	if (!p || !out_buf || max_bytes <= 0) return -1;
	pthread_mutex_lock(&p->mu);
	if (p->stop_req || p->cancel_req || p->state == PV_STATE_STOPPED || p->state == PV_STATE_IDLE) {
		pthread_mutex_unlock(&p->mu);
		return -1;
	}
	if (p->state == PV_STATE_PAUSED || p->state == PV_STATE_SURFACE_LOST ||
	    p->state == PV_STATE_WAITING_FOR_SURFACE) {
		pthread_mutex_unlock(&p->mu);
		return 0;
	}
	if (p->pcm_count == 0) {
		if (p->demux_eof) {
			if (!p->has_video || p->video_dec_eof) {
				if (p->state != PV_STATE_ERROR) {
					p->state = PV_STATE_COMPLETED;
					pthread_cond_broadcast(&p->cv_state);
				}
			}
			pthread_mutex_unlock(&p->mu);
			return -1;
		}
		pthread_mutex_unlock(&p->mu);
		return 0;
	}

	/* Hold initial audio consumption briefly until video frame 0 renders so EGL/decoder
	 * startup never puts audio ahead of video. Release early on high ring fill or timeout. */
	if (p->has_video && !p->audio_only && !p->first_vframe_rendered) {
		double now_w = pv_monotonic_sec();
		if (p->first_frame_wait_start_sec <= 0.0) {
			p->first_frame_wait_start_sec = now_w;
		}
		bool ring_high = (p->pcm_count >= (size_t)((PV_PCM_RING_BYTES * 3) / 4));
		if (!ring_high && !p->video_dec_eof && (now_w - p->first_frame_wait_start_sec) < 0.25) {
			pthread_mutex_unlock(&p->mu);
			return 0;
		}
	}

	size_t take = (size_t)max_bytes;
	if (take > p->pcm_count) take = p->pcm_count;
	size_t frame_bytes = (size_t)(p->channels > 0 ? p->channels : 1) * sizeof(int16_t);
	take = (take / frame_bytes) * frame_bytes;
	if (take == 0) {
		pthread_mutex_unlock(&p->mu);
		return 0;
	}

	size_t first = PV_PCM_RING_BYTES - p->pcm_head;
	if (first > take) first = take;
	memcpy(out_buf, p->pcm_ring + p->pcm_head, first);
	if (take > first) {
		memcpy(out_buf + first, p->pcm_ring, take - first);
	}
	p->pcm_head = (p->pcm_head + take) % PV_PCM_RING_BYTES;
	p->pcm_count -= take;
	p->audio_frames_played += (int64_t)(take / frame_bytes);
	if (p->sample_rate > 0) {
		int64_t raw_audio_ms = (p->audio_frames_played * 1000LL) / (int64_t)p->sample_rate;
		int64_t delay_ms = p->audio_output_delay_ms;
		if (delay_ms < 0) delay_ms = 0;
		if (delay_ms > 1000) delay_ms = 1000;
		int64_t heard_ms = raw_audio_ms - delay_ms;
		if (heard_ms < 0) heard_ms = 0;
		p->audio_clock_anchor_ms = heard_ms;
		p->audio_clock_anchor_sec = pv_monotonic_sec();
	}
	p->current_pos_ms = get_playback_clock_ms_locked(p);

	float vol = p->muted ? 0.0f : p->volume;
	pthread_cond_signal(&p->cv_pcm_not_full);
	pthread_mutex_unlock(&p->mu);

	if (vol < 0.999f) {
		int16_t *s = (int16_t *)out_buf;
		size_t ns = take / sizeof(int16_t);
		for (size_t i = 0; i < ns; i++) {
			s[i] = (int16_t)((float)s[i] * vol);
		}
	}
	return (int)take;
}

void psx_preview_get_info_json(psx_preview_t *p, char *out_buf, size_t out_size) {
	if (!p || !out_buf || out_size == 0) return;
	char esc_name[256], esc_fmt[64], esc_vc[64], esc_ac[64], esc_err[384], esc_stage[64];
	pthread_mutex_lock(&p->mu);
	pv_json_escape(p->file_name, esc_name, sizeof(esc_name));
	pv_json_escape(p->format_name, esc_fmt, sizeof(esc_fmt));
	pv_json_escape(p->video_codec, esc_vc, sizeof(esc_vc));
	pv_json_escape(p->audio_codec, esc_ac, sizeof(esc_ac));
	pv_json_escape(p->error_msg, esc_err, sizeof(esc_err));
	pv_json_escape(p->failure_stage, esc_stage, sizeof(esc_stage));
	snprintf(out_buf, out_size,
	         "{\"ok\":%s,\"error\":\"%s\",\"failureStage\":\"%s\",\"fileName\":\"%s\",\"formatName\":\"%s\","
	         "\"psxFormat\":%d,\"fileSize\":%lld,\"hasVideo\":%s,\"hasAudio\":%s,"
	         "\"videoCodec\":\"%s\",\"audioCodec\":\"%s\",\"width\":%d,\"height\":%d,"
	         "\"fpsNum\":%d,\"fpsDen\":%d,\"bsVersion\":%d,\"frameCount\":%d,"
	         "\"sampleRate\":%d,\"channels\":%d,\"bitsPerSample\":%d,"
	         "\"sectorSize\":%d,\"interleave\":%d,\"loopPointMs\":%d,"
	         "\"durationMs\":%lld,\"isSeekable\":%s}",
	         (p->state != PV_STATE_ERROR && p->state != PV_STATE_IDLE) ? "true" : "false",
	         esc_err, esc_stage, esc_name, esc_fmt, p->psx_format, (long long)p->file_size,
	         p->has_video ? "true" : "false", p->has_audio ? "true" : "false",
	         esc_vc, esc_ac, p->width, p->height, p->fps_num, p->fps_den,
	         p->bs_version, p->frame_count, p->sample_rate, p->channels,
	         p->bits_per_sample, p->sector_size, p->interleave, p->loop_point_ms,
	         (long long)p->duration_ms, p->is_seekable ? "true" : "false");
	pthread_mutex_unlock(&p->mu);
}

void psx_preview_get_stats_json(psx_preview_t *p, char *out_buf, size_t out_size) {
	if (!p || !out_buf || out_size == 0) return;
	char esc_err[256], esc_stage[64], esc_dec[96], esc_surf[48], esc_egl[48], esc_ren[128];
	pthread_mutex_lock(&p->gl_mu);
	pv_json_escape(psx_gl_get_surface_status(p->gl), esc_surf, sizeof(esc_surf));
	pv_json_escape(psx_gl_get_egl_status(p->gl), esc_egl, sizeof(esc_egl));
	pv_json_escape(psx_gl_get_renderer_name(p->gl), esc_ren, sizeof(esc_ren));
	pthread_mutex_unlock(&p->gl_mu);

	pthread_mutex_lock(&p->mu);
	int64_t pos = get_playback_clock_ms_locked(p);
	int64_t rss = read_rss_bytes();
	double src_fps = (p->fps_num > 0 && p->fps_den > 0) ? ((double)p->fps_num / (double)p->fps_den) : 0.0;
	double avg_ft = (p->frame_time_samples > 0) ? (p->frame_time_sum_ms / (double)p->frame_time_samples) : 0.0;
	pv_json_escape(p->error_msg, esc_err, sizeof(esc_err));
	pv_json_escape(p->failure_stage, esc_stage, sizeof(esc_stage));
	pv_json_escape(p->decoder_status, esc_dec, sizeof(esc_dec));
	snprintf(out_buf, out_size,
	         "{\"state\":\"%s\",\"positionMs\":%lld,\"durationMs\":%lld,\"playbackClockMs\":%lld,"
	         "\"measuredFps\":%.2f,\"sourceFps\":%.2f,\"decodedFps\":%.2f,\"presentedFps\":%.2f,"
	         "\"framesDecoded\":%lld,\"framesRendered\":%lld,"
	         "\"framesDropped\":%lld,\"decoderErrors\":%lld,"
	         "\"decodeTimeMs\":%.2f,\"renderTimeMs\":%.2f,\"avgFrameTimeMs\":%.2f,\"maxFrameTimeMs\":%.2f,"
	         "\"videoPacketQueue\":%d,\"videoFrameQueue\":%d,"
	         "\"audioBufferBytes\":%zu,\"audioBufferCap\":%d,"
	         "\"initTimeMs\":%.2f,\"rssBytes\":%lld,"
	         "\"surfaceLost\":%s,\"surfaceAttached\":%s,"
	         "\"surfaceStatus\":\"%s\",\"eglStatus\":\"%s\","
	         "\"decoderStatus\":\"%s\",\"glRenderer\":\"%s\","
	         "\"failureStage\":\"%s\",\"lastError\":\"%s\"}",
	         pv_state_name(p->state), (long long)pos, (long long)p->duration_ms, (long long)pos,
	         p->measured_fps, src_fps, p->decoded_fps, p->measured_fps,
	         (long long)p->frames_decoded, (long long)p->frames_rendered,
	         (long long)p->frames_dropped, (long long)p->decoder_errors,
	         p->last_decode_ms, p->last_render_ms, avg_ft, p->max_frame_time_ms,
	         p->vpkt_count, p->vframe_count,
	         p->pcm_count, PV_PCM_RING_BYTES,
	         p->init_time_ms, (long long)rss,
	         p->surface_lost ? "true" : "false",
	         p->surface_attached ? "true" : "false",
	         esc_surf, esc_egl, esc_dec, esc_ren, esc_stage, esc_err);
	pthread_mutex_unlock(&p->mu);
}
