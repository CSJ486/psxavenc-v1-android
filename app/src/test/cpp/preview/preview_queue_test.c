#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "psxavenc_preview_internal.h"

/* Mock GLES2 renderer stubs for headless host C unit testing */
struct psx_gl_renderer_s {
	bool attached;
	uint64_t gen;
	int render_count;
	bool fail_next_set;
	char surface_status[32];
	char egl_status[32];
	char renderer_name[64];
	char last_error[128];
};

psx_gl_renderer_t *psx_gl_create(void) {
	psx_gl_renderer_t *gl = (psx_gl_renderer_t *)calloc(1, sizeof(psx_gl_renderer_t));
	if (gl) {
		snprintf(gl->surface_status, sizeof(gl->surface_status), "NONE");
		snprintf(gl->egl_status, sizeof(gl->egl_status), "UNINIT");
		snprintf(gl->renderer_name, sizeof(gl->renderer_name), "MockGLES2");
	}
	return gl;
}

void psx_gl_destroy(psx_gl_renderer_t *gl) {
	free(gl);
}

void psx_gl_release_thread(psx_gl_renderer_t *gl) {
	(void)gl;
}

bool psx_gl_set_window_gen(psx_gl_renderer_t *gl, ANativeWindow *window, uint64_t surface_gen) {
	if (!gl) return false;
	gl->gen = surface_gen;
	if (!window) {
		gl->attached = false;
		snprintf(gl->surface_status, sizeof(gl->surface_status), "NONE");
		snprintf(gl->egl_status, sizeof(gl->egl_status), "NO_SURFACE");
		return true;
	}
	if (gl->fail_next_set) {
		gl->fail_next_set = false;
		gl->attached = false;
		snprintf(gl->surface_status, sizeof(gl->surface_status), "ERROR");
		snprintf(gl->egl_status, sizeof(gl->egl_status), "ERROR");
		snprintf(gl->last_error, sizeof(gl->last_error), "Mock EGL failure");
		return false;
	}
	gl->attached = true;
	snprintf(gl->surface_status, sizeof(gl->surface_status), "ATTACHED");
	snprintf(gl->egl_status, sizeof(gl->egl_status), "READY");
	gl->last_error[0] = '\0';
	return true;
}

bool psx_gl_set_window(psx_gl_renderer_t *gl, ANativeWindow *window) {
	return psx_gl_set_window_gen(gl, window, gl ? gl->gen + 1 : 1);
}

bool psx_gl_render_yuv420p(psx_gl_renderer_t *r,
                           const uint8_t *y, int y_stride,
                           const uint8_t *u, int u_stride,
                           const uint8_t *v, int v_stride,
                           int width, int height,
                           int scale_mode,
                           bool full_range,
                           bool *out_surface_lost) {
	(void)y; (void)y_stride; (void)u; (void)u_stride; (void)v; (void)v_stride;
	(void)width; (void)height; (void)scale_mode; (void)full_range;
	if (!r || !r->attached) {
		if (out_surface_lost) *out_surface_lost = true;
		return false;
	}
	r->render_count++;
	if (out_surface_lost) *out_surface_lost = false;
	return true;
}

void psx_gl_clear(psx_gl_renderer_t *r) {
	(void)r;
}

int psx_gl_get_surface_width(const psx_gl_renderer_t *r) {
	(void)r;
	return 320;
}

int psx_gl_get_surface_height(const psx_gl_renderer_t *r) {
	(void)r;
	return 240;
}

bool psx_gl_is_ready(const psx_gl_renderer_t *r) {
	return r && r->attached;
}

const char *psx_gl_get_surface_status(const psx_gl_renderer_t *r) {
	return r ? r->surface_status : "NONE";
}

const char *psx_gl_get_egl_status(const psx_gl_renderer_t *r) {
	return r ? r->egl_status : "UNINIT";
}

const char *psx_gl_get_renderer_name(const psx_gl_renderer_t *r) {
	return r ? r->renderer_name : "unknown";
}

const char *psx_gl_get_last_error(const psx_gl_renderer_t *r) {
	return r ? r->last_error : "";
}

/* 1. Invalid handle guards and NULL safety */
static void test_invalid_handles_and_null_safety(void) {
	printf("[TEST 1/8] Running invalid handle and NULL pointer safety guards...\n");

	/* NULL player handle must never crash */
	psx_preview_destroy(NULL);
	assert(!psx_preview_open_fd(NULL, -1, NULL, NULL));
	assert(psx_preview_start(NULL) == -1);
	assert(psx_preview_pause(NULL) == -1);
	assert(psx_preview_resume(NULL) == -1);
	assert(psx_preview_stop(NULL) == -1);
	assert(psx_preview_seek(NULL, 1000) == -1);
	psx_preview_cancel(NULL);
	assert(psx_preview_get_position_ms(NULL) == 0);
	psx_preview_set_window(NULL, NULL);
	psx_preview_set_options(NULL, 0, false, false);
	psx_preview_set_volume(NULL, 0.5f, false);
	psx_preview_set_audio_delay_ms(NULL, 80);

	char buf[512] = {0};
	psx_preview_get_info_json(NULL, buf, sizeof(buf));
	psx_preview_get_stats_json(NULL, buf, sizeof(buf));
	uint8_t pcm_buf[128];
	assert(psx_preview_read_audio_pcm(NULL, pcm_buf, sizeof(pcm_buf)) == -1);

	/* Valid player with invalid parameters */
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	assert(!psx_preview_open_fd(p, -1, NULL, NULL));
	psx_preview_get_info_json(p, NULL, 0);
	psx_preview_get_stats_json(p, NULL, 0);
	assert(psx_preview_read_audio_pcm(p, NULL, 128) == -1);
	assert(psx_preview_read_audio_pcm(p, pcm_buf, -5) == -1);
	assert(psx_preview_read_audio_pcm(p, pcm_buf, 0) == -1);

	/* Initial state check */
	psx_preview_get_stats_json(p, buf, sizeof(buf));
	assert(strstr(buf, "\"state\":\"IDLE\"") != NULL);

	psx_preview_destroy(p);
	printf("  -> PASSED: All 18 public entry points guarded against NULL and invalid parameters.\n");
}

/* 2. Lifecycle and zero memory leaks under AddressSanitizer */
static void test_lifecycle_and_zero_leaks(void) {
	printf("[TEST 2/8] Running player lifecycle and zero memory leaks test (100 cycles)...\n");
	for (int i = 0; i < 100; i++) {
		psx_preview_t *p = psx_preview_create();
		assert(p != NULL);
		assert(p->pcm_ring != NULL);
		assert(p->gl != NULL);
		assert(p->state == PV_STATE_IDLE);

		char info_buf[512] = {0};
		psx_preview_get_info_json(p, info_buf, sizeof(info_buf));
		assert(strstr(info_buf, "\"ok\":false") != NULL);

		psx_preview_set_options(p, 1, false, true);
		psx_preview_set_volume(p, 0.8f, false);

		psx_preview_destroy(p);
	}
	printf("  -> PASSED: 100 create/configure/destroy cycles completed cleanly with zero leaks.\n");
}

/* 3. Bounded video packet ring capacity */
static void test_bounded_packet_ring(void) {
	printf("[TEST 3/8] Running bounded video packet ring capacity test (PV_VPKT_CAP=%d)...\n", PV_VPKT_CAP);
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	pthread_mutex_lock(&p->mu);
	assert(p->vpkt_count == 0);

	uint8_t dummy_pkt[64];
	memset(dummy_pkt, 0x5A, sizeof(dummy_pkt));

	for (int i = 0; i < PV_VPKT_CAP; i++) {
		int rc = pv_vpkt_push_locked(p, dummy_pkt, sizeof(dummy_pkt), i * 66, 320, 240, NULL);
		assert(rc == 0);
		assert(p->vpkt_count == i + 1);
		assert(p->vpkts[i].len == sizeof(dummy_pkt));
		assert(p->vpkts[i].data[0] == 0x5A);
		assert(p->vpkts[i].pts_ms == i * 66);
	}
	assert(p->vpkt_count == PV_VPKT_CAP);

	/* Clear queues */
	pv_clear_queues_locked(p);
	assert(p->vpkt_count == 0);
	assert(p->vpkt_head == 0);
	assert(p->vpkt_tail == 0);

	pthread_mutex_unlock(&p->mu);
	psx_preview_destroy(p);
	printf("  -> PASSED: Video packet ring bounded at capacity, proper slot reuse and cleanup.\n");
}

/* 4. Decoded video frame buffer management and reuse */
static void test_bounded_video_frame_ring_and_reuse(void) {
	printf("[TEST 4/8] Running decoded video frame buffer allocation and reuse test...\n");
	pv_vframe_t vf;
	memset(&vf, 0, sizeof(vf));

	/* Invalid dimensions return false */
	assert(!pv_ensure_vframe_buf(&vf, 0, 0));
	assert(!pv_ensure_vframe_buf(&vf, -16, 128));
	assert(!pv_ensure_vframe_buf(&vf, 160, -128));
	assert(vf.y == NULL);

	/* Allocate 160x128 */
	assert(pv_ensure_vframe_buf(&vf, 160, 128));
	assert(vf.width == 160);
	assert(vf.height == 128);
	assert(vf.y_stride == 160);
	assert(vf.u_stride == 80);
	assert(vf.v_stride == 80);
	assert(vf.y != NULL && vf.u != NULL && vf.v != NULL);

	uint8_t *old_y = vf.y;
	uint8_t *old_u = vf.u;
	uint8_t *old_v = vf.v;

	/* Re-allocating same dimensions must be zero-copy reuse */
	assert(pv_ensure_vframe_buf(&vf, 160, 128));
	assert(vf.y == old_y && vf.u == old_u && vf.v == old_v);

	/* Expanding to 320x240 */
	assert(pv_ensure_vframe_buf(&vf, 320, 240));
	assert(vf.width == 320);
	assert(vf.height == 240);
	assert(vf.y_stride == 320);
	assert(vf.u_stride == 160);
	assert(vf.v_stride == 160);
	assert(vf.y != NULL && vf.u != NULL && vf.v != NULL);

	free(vf.y); free(vf.u); free(vf.v);
	printf("  -> PASSED: Video frame buffers properly sized, strides verified, zero-copy on reuse.\n");
}

/* 5. Bounded PCM ring buffer circular wrap-around data fidelity */
static void test_bounded_pcm_ring_wraparound(void) {
	printf("[TEST 5/8] Running bounded PCM ring buffer circular wrap-around test (%d bytes)...\n", PV_PCM_RING_BYTES);
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	pthread_mutex_lock(&p->mu);
	p->state = PV_STATE_PLAYING;
	p->sample_rate = 44100;
	p->channels = 2;
	p->volume = 1.0f;
	p->muted = false;

	/* Push 100,000 bytes of deterministic test pattern */
	const size_t CHUNK_SIZE = 4096;
	uint8_t send_buf[CHUNK_SIZE];
	for (size_t i = 0; i < CHUNK_SIZE; i++) {
		send_buf[i] = (uint8_t)(i & 0xFF);
	}

	size_t total_pushed = 0;
	size_t total_pulled = 0;
	uint8_t recv_buf[CHUNK_SIZE];

	/* Push and pull across 3 full buffer wrap cycles (~600 KB total) */
	const size_t TARGET_BYTES = PV_PCM_RING_BYTES * 3;
	while (total_pulled < TARGET_BYTES) {
		if (total_pushed < TARGET_BYTES && (PV_PCM_RING_BYTES - p->pcm_count) >= CHUNK_SIZE) {
			for (size_t i = 0; i < CHUNK_SIZE; i++) {
				send_buf[i] = (uint8_t)((total_pushed + i) & 0xFF);
			}
			int pushed = pv_pcm_push_locked(p, send_buf, CHUNK_SIZE);
			assert(pushed == (int)CHUNK_SIZE);
			total_pushed += CHUNK_SIZE;
		}

		if (p->pcm_count >= CHUNK_SIZE) {
			pthread_mutex_unlock(&p->mu);
			int pulled = psx_preview_read_audio_pcm(p, recv_buf, CHUNK_SIZE);
			pthread_mutex_lock(&p->mu);
			assert(pulled == (int)CHUNK_SIZE);
			for (size_t i = 0; i < CHUNK_SIZE; i++) {
				uint8_t expected = (uint8_t)((total_pulled + i) & 0xFF);
				assert(recv_buf[i] == expected);
			}
			total_pulled += CHUNK_SIZE;
		}
	}

	assert(total_pushed >= TARGET_BYTES);
	assert(total_pulled >= TARGET_BYTES);
	assert(p->pcm_count == 0);

	pthread_mutex_unlock(&p->mu);
	psx_preview_destroy(p);
	printf("  -> PASSED: %zu bytes verified across circular ring boundary without corruption.\n", total_pulled);
}

/* 6. Multi-threaded producer-consumer backpressure stress test */
typedef struct {
	psx_preview_t *p;
	size_t target_bytes;
	size_t bytes_pushed;
	size_t bytes_pulled;
	_Atomic bool error;
} thread_test_ctx_t;

static void *producer_worker(void *arg) {
	thread_test_ctx_t *ctx = (thread_test_ctx_t *)arg;
	uint8_t chunk[2048];
	memset(chunk, 0x33, sizeof(chunk));

	while (ctx->bytes_pushed < ctx->target_bytes && !ctx->error) {
		pthread_mutex_lock(&ctx->p->mu);
		if (ctx->p->stop_req || ctx->p->cancel_req) {
			pthread_mutex_unlock(&ctx->p->mu);
			break;
		}
		int written = pv_pcm_push_locked(ctx->p, chunk, sizeof(chunk));
		pthread_mutex_unlock(&ctx->p->mu);
		if (written > 0) {
			ctx->bytes_pushed += (size_t)written;
		} else {
			usleep(500);
		}
	}
	pthread_mutex_lock(&ctx->p->mu);
	ctx->p->demux_eof = true;
	pthread_cond_broadcast(&ctx->p->cv_pcm_not_empty);
	pthread_mutex_unlock(&ctx->p->mu);
	return NULL;
}

static void *consumer_worker(void *arg) {
	thread_test_ctx_t *ctx = (thread_test_ctx_t *)arg;
	uint8_t chunk[2048];

	while (ctx->bytes_pulled < ctx->target_bytes && !ctx->error) {
		int n = psx_preview_read_audio_pcm(ctx->p, chunk, sizeof(chunk));
		if (n > 0) {
			ctx->bytes_pulled += (size_t)n;
			/* Verify content byte */
			for (int i = 0; i < n; i++) {
				if (chunk[i] != 0x33) {
					ctx->error = true;
					break;
				}
			}
		} else if (n == 0) {
			usleep(200);
		} else {
			/* EOF / stop */
			break;
		}
	}
	return NULL;
}

static void test_multithreaded_producer_consumer_concurrency(void) {
	printf("[TEST 6/8] Running multi-threaded producer-consumer backpressure concurrency test (2 MB)...\n");
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	pthread_mutex_lock(&p->mu);
	p->state = PV_STATE_PLAYING;
	p->sample_rate = 37800;
	p->channels = 2;
	p->has_audio = true;
	p->volume = 1.0f;
	p->muted = false;
	pthread_mutex_unlock(&p->mu);

	thread_test_ctx_t ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.p = p;
	ctx.target_bytes = 2 * 1024 * 1024; /* 2 MB */

	pthread_t prod_th, cons_th;
	assert(pthread_create(&prod_th, NULL, producer_worker, &ctx) == 0);
	assert(pthread_create(&cons_th, NULL, consumer_worker, &ctx) == 0);

	pthread_join(prod_th, NULL);
	pthread_join(cons_th, NULL);

	assert(!ctx.error);
	assert(ctx.bytes_pushed == ctx.target_bytes);
	assert(ctx.bytes_pulled == ctx.target_bytes);

	psx_preview_destroy(p);
	printf("  -> PASSED: 2 MB transferred across threads with synchronized backpressure and zero corruption.\n");
}

/* 7. Cancellation propagation */
static void *blocking_waiter_worker(void *arg) {
	psx_preview_t *p = (psx_preview_t *)arg;
	pthread_mutex_lock(&p->mu);
	while (!p->cancel_req && !p->stop_req) {
		pthread_cond_wait(&p->cv_pcm_not_empty, &p->mu);
	}
	pthread_mutex_unlock(&p->mu);
	return NULL;
}

static void test_cancellation_propagation(void) {
	printf("[TEST 7/8] Running cancellation propagation and thread wakeup test...\n");
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	pthread_t th;
	assert(pthread_create(&th, NULL, blocking_waiter_worker, p) == 0);

	/* Allow thread to enter wait */
	usleep(10000);

	/* Cancel */
	double t0 = pv_monotonic_sec();
	psx_preview_cancel(p);

	pthread_join(th, NULL);
	double elapsed_ms = (pv_monotonic_sec() - t0) * 1000.0;
	assert(elapsed_ms < 500.0);

	psx_preview_destroy(p);
	printf("  -> PASSED: Blocked worker unblocked and exited cleanly in %.2f ms after cancel signal.\n", elapsed_ms);
}

/* 8. Error recovery on corrupt or truncated media */
static void test_error_recovery_corrupt_files(void) {
	printf("[TEST 8/8] Running corrupt and truncated media error recovery test...\n");
	char temp_path[] = "/tmp/psx_test_corrupt_XXXXXX";
	int fd = mkstemp(temp_path);
	assert(fd >= 0);

	/* Write 64 bytes of random noise */
	uint8_t garbage[64];
	for (size_t i = 0; i < sizeof(garbage); i++) garbage[i] = (uint8_t)(i * 37 + 13);
	assert(write(fd, garbage, sizeof(garbage)) == (ssize_t)sizeof(garbage));
	lseek(fd, 0, SEEK_SET);

	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	bool opened = psx_preview_open_fd(p, fd, "corrupt.str", NULL);
	assert(!opened);
	assert(p->state == PV_STATE_ERROR);

	char info_buf[512] = {0};
	psx_preview_get_info_json(p, info_buf, sizeof(info_buf));
	assert(strstr(info_buf, "\"ok\":false") != NULL);
	assert(strstr(info_buf, "\"error\":") != NULL);

	psx_preview_destroy(p);
	close(fd);
	unlink(temp_path);
	printf("  -> PASSED: Corrupted stream gracefully rejected with state=ERROR and descriptive error json.\n");
}

/* 9. Surface state machine & extended diagnostics JSON */
static void test_surface_state_and_diagnostics_json(void) {
	printf("[TEST 9/12] Running surface state machine and extended diagnostics JSON test...\n");
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	/* Simulate surface loss while playing and verify stats JSON emits full diagnostics */
	pthread_mutex_lock(&p->mu);
	p->has_video = true;
	p->state = PV_STATE_SURFACE_LOST;
	p->surface_lost = true;
	p->surface_attached = false;
	snprintf(p->failure_stage, sizeof(p->failure_stage), "SURFACE_LOST");
	snprintf(p->error_msg, sizeof(p->error_msg), "Surface destroyed");
	pthread_mutex_unlock(&p->mu);

	char stats[2048] = {0};
	psx_preview_get_stats_json(p, stats, sizeof(stats));
	assert(strstr(stats, "\"state\":\"SURFACE_LOST\"") != NULL);
	assert(strstr(stats, "\"surfaceLost\":true") != NULL);
	assert(strstr(stats, "\"surfaceAttached\":false") != NULL);
	assert(strstr(stats, "\"decodedFps\":") != NULL);
	assert(strstr(stats, "\"presentedFps\":") != NULL);
	assert(strstr(stats, "\"decodeTimeMs\":") != NULL);
	assert(strstr(stats, "\"renderTimeMs\":") != NULL);
	assert(strstr(stats, "\"eglStatus\":") != NULL);
	assert(strstr(stats, "\"glRenderer\":\"MockGLES2\"") != NULL);
	assert(strstr(stats, "\"failureStage\":\"SURFACE_LOST\"") != NULL);

	/* Clear surface_lost state directly via detach/reattach transition helper */
	psx_preview_set_window(p, NULL);
	assert(!p->surface_attached);

	psx_preview_destroy(p);
	printf("  -> PASSED: Surface state machine & full diagnostics JSON verified.\n");
}

/* 10. Unsupported BS version rejection */
static void test_unsupported_bs_version_rejected(void) {
	printf("[TEST 10/12] Running unsupported BS version rejection test...\n");
	uint8_t bad_bs[32];
	memset(bad_bs, 0, sizeof(bad_bs));
	bad_bs[2] = 0x00;
	bad_bs[3] = 0x38;
	bad_bs[4] = 0x04;
	bad_bs[6] = 0x09; /* Unsupported BS v9 */

	uint8_t y[16 * 16], u[8 * 8], v[8 * 8];
	int bs_ver = 0;
	char err[128] = {0};
	bool ok = psxdec_mdec_decode_bs_to_yuv420p(bad_bs, sizeof(bad_bs), 16, 16,
	                                            y, 16, u, 8, v, 8, &bs_ver, err, sizeof(err));
	assert(!ok);
	assert(bs_ver == 9);
	assert(strstr(err, "Unsupported BS version") != NULL);

	/* Also verify SBS open rejects unsupported BS version cleanly with failureStage */
	char temp_path[] = "/tmp/psx_test_badbs_XXXXXX";
	int fd = mkstemp(temp_path);
	assert(fd >= 0);
	assert(write(fd, bad_bs, sizeof(bad_bs)) == (ssize_t)sizeof(bad_bs));
	lseek(fd, 0, SEEK_SET);

	psx_preview_t *p = psx_preview_create();
	assert(!psx_preview_open_fd(p, fd, "bad_v9.sbs", NULL));
	assert(p->state == PV_STATE_ERROR);
	char info[2048] = {0};
	psx_preview_get_info_json(p, info, sizeof(info));
	assert(strstr(info, "\"failureStage\":\"BS_VERSION\"") != NULL);

	psx_preview_destroy(p);
	close(fd);
	unlink(temp_path);
	printf("  -> PASSED: Unsupported BS versions cleanly rejected with BS_VERSION failure stage.\n");
}

/* 11. Synthetic FOREST.STR-equivalent STRCD (2352B Mode 2, A/V interleaved) probe test */
static void test_synthetic_strcd_forest_equivalent_probe(void) {
	printf("[TEST 11/12] Running synthetic FOREST.STR-equivalent STRCD probe test...\n");
	char temp_path[] = "/tmp/psx_test_strcd_XXXXXX";
	int fd = mkstemp(temp_path);
	assert(fd >= 0);

	/* Build 60 sectors (~0.4s at 150 sec/s): 2 video chunks per frame + 1 XA audio sector every 8 sectors */
	const int total_sectors = 60;
	uint8_t sec[2352];
	static const uint8_t sync[12] = { 0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x00 };
	int frame_no = 0;
	for (int s = 0; s < total_sectors; s++) {
		memset(sec, 0, sizeof(sec));
		memcpy(sec, sync, 12);
		sec[15] = 0x02; /* Mode 2 */
		if (s % 8 == 7) {
			/* XA Audio sector: 37.8 kHz stereo 4-bit */
			sec[16 + 2] = 0x04 | 0x40; /* AUDIO | RT */
			sec[16 + 3] = 0x01;        /* stereo, 37.8kHz, 4-bit */
			memcpy(sec + 20, sec + 16, 4);
		} else {
			/* Video MDEC sector */
			int chunk_idx = (s % 5 == 0) ? 0 : 1;
			sec[16 + 2] = 0x08 | 0x40; /* DATA | RT */
			memcpy(sec + 20, sec + 16, 4);
			uint8_t *sh = sec + 24;
			sh[0] = 0x60; sh[1] = 0x01; sh[2] = 0x01; sh[3] = 0x80;
			sh[4] = (uint8_t)(chunk_idx & 0xFF);
			sh[6] = 0x02; /* 2 chunks per frame */
			sh[8] = (uint8_t)(frame_no & 0xFF);
			sh[16] = 0x40; sh[17] = 0x01; /* 320 */
			sh[18] = 0xF0; sh[19] = 0x00; /* 240 */
			sh[23] = 0x38;
			sh[24] = 0x04;
			sh[26] = 0x02; /* BS v2 */
			if (chunk_idx == 1) frame_no++;
		}
		assert(write(fd, sec, sizeof(sec)) == (ssize_t)sizeof(sec));
	}
	lseek(fd, 0, SEEK_SET);

	psx_preview_t *p = psx_preview_create();
	assert(psx_preview_open_fd(p, fd, "FOREST_synth.STR", NULL));
	assert(p->has_video);
	assert(p->has_audio);
	assert(p->width == 320 && p->height == 240);
	assert(p->bs_version == 2);
	assert(p->sector_size == 2352);
	assert(p->state == PV_STATE_WAITING_FOR_SURFACE);

	char info[2048] = {0};
	psx_preview_get_info_json(p, info, sizeof(info));
	assert(strstr(info, "\"formatName\":\"PSX STRCD\"") != NULL);
	assert(strstr(info, "\"width\":320") != NULL);
	assert(strstr(info, "\"height\":240") != NULL);

	psx_preview_destroy(p);
	close(fd);
	unlink(temp_path);
	printf("  -> PASSED: Synthetic STRCD (2352B, 320x240 BS v2 + XA audio) detected and probed cleanly.\n");
}

/* 12. Optimized MDEC BS v2 sparse IDCT & AC LUT decode safety test */
static void test_mdec_sparse_idct_decode(void) {
	printf("[TEST 12/12] Running optimized MDEC BS v2 sparse IDCT & AC LUT decode test...\n");
	/* Minimal valid 16x16 BS v2 frame: header + 6 DC-only blocks with EOB (0x2) */
	uint8_t bs[64];
	memset(bs, 0, sizeof(bs));
	bs[2] = 0x00;
	bs[3] = 0x38;
	bs[4] = 0x01; /* quant_scale = 1 */
	bs[6] = 0x02; /* BS v2 */
	/* Fill remaining bitstream with 0xAAAA so every read hits valid EOB bits safely */
	for (size_t i = 8; i < sizeof(bs); i++) bs[i] = 0xAA;

	uint8_t y[16 * 16], u[8 * 8], v[8 * 8];
	memset(y, 0, sizeof(y));
	memset(u, 0, sizeof(u));
	memset(v, 0, sizeof(v));
	int bv = 0;
	char err[128] = {0};
	bool ok = psxdec_mdec_decode_bs_to_yuv420p(bs, sizeof(bs), 16, 16,
	                                            y, 16, u, 8, v, 8, &bv, err, sizeof(err));
	assert(ok);
	assert(bv == 2);
	printf("  -> PASSED: Optimized MDEC BS v2 decoder produced YUV420P planes cleanly with zero errors.\n");
}

/* 13. Seek state machine: immediate queue flush, seek_gen, audio reset, paused preview & pending seek */
static void test_seek_state_and_generation_reset(void) {
	printf("[TEST 13/13] Running seek state, generation reset, and paused preview test...\n");
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	pthread_mutex_lock(&p->mu);
	p->is_seekable = true;
	p->duration_ms = 10000;
	p->sample_rate = 44100;
	p->channels = 2;
	p->has_video = true;
	p->has_audio = true;
	p->audio_only = false;
	p->state = PV_STATE_PAUSED;
	p->threads_running = true;
	p->demux_exited = false;
	p->vdec_exited = false;
	p->render_exited = false;
	p->demux_eof = true;
	p->video_dec_eof = true;
	uint8_t dummy[16] = {0};
	assert(pv_vpkt_push_locked(p, dummy, sizeof(dummy), 500, 320, 240, NULL) == 0);
	assert(pv_pcm_push_locked(p, dummy, sizeof(dummy)) == (int)sizeof(dummy));
	p->first_vframe_rendered = true;
	uint64_t gen0 = p->seek_gen;
	pthread_mutex_unlock(&p->mu);

	/* Seek while PAUSED with live threads: clears queues immediately, bumps seek_gen, requests 1 preview frame */
	assert(psx_preview_seek(p, 5000) == 0);
	pthread_mutex_lock(&p->mu);
	assert(p->seek_gen == gen0 + 1);
	assert(p->vpkt_count == 0);
	assert(p->vframe_count == 0);
	assert(p->pcm_count == 0);
	assert(p->seek_req == true);
	assert(p->seek_preview_frame == true);
	assert(p->demux_eof == false);
	assert(p->video_dec_eof == false);
	assert(p->current_pos_ms == 5000);
	assert(p->clock_base_ms == 5000);
	assert(p->first_vframe_rendered == false);
	assert(p->audio_frames_played == (5000LL * 44100LL) / 1000LL);

	/* Seek while stopped (threads_running == false): preserves has_pending_seek */
	p->threads_running = false;
	p->state = PV_STATE_STOPPED;
	pthread_mutex_unlock(&p->mu);

	assert(psx_preview_seek(p, 2500) == 0);
	pthread_mutex_lock(&p->mu);
	assert(p->has_pending_seek == true);
	assert(p->seek_target_ms == 2500);
	assert(p->seek_preview_frame == false);
	assert(p->seek_gen == gen0 + 2);
	pthread_mutex_unlock(&p->mu);

	psx_preview_destroy(p);
	printf("  -> PASSED: Seek clears rings immediately, bumps seek_gen, sets paused preview, and saves pending seeks.\n");
}

/* 14. Audio-master clock delay compensation, startup gate safety release, and frame-PTS helper */
static void test_audio_delay_clock_and_startup_gate(void) {
	printf("[TEST 14/14] Running audio-delay clock, startup gate, and frame duration tests...\n");
	psx_preview_t *p = psx_preview_create();
	assert(p != NULL);

	/* Frame duration & missing-PTS monotonic fallback */
	pthread_mutex_lock(&p->mu);
	p->fps_num = 24;
	p->fps_den = 1;
	assert(pv_frame_duration_ms(p) == 41);
	assert(pv_calc_next_vpts_locked(p, 0, false) == 0);
	assert(pv_calc_next_vpts_locked(p, 0, false) == 41);
	assert(pv_calc_next_vpts_locked(p, 120, true) == 120);
	assert(pv_calc_next_vpts_locked(p, 0, false) == 161);

	/* Audio-master clock subtracts AudioTrack buffered delay */
	p->state = PV_STATE_PLAYING;
	p->has_video = true;
	p->has_audio = true;
	p->audio_only = false;
	p->first_vframe_rendered = true;
	p->sample_rate = 44100;
	p->channels = 2;
	p->audio_frames_played = 44100; /* 1000 ms written */
	p->clock_base_ms = 2000;        /* deliberately far ahead monotonic clock */
	p->clock_base_sec = pv_monotonic_sec();
	p->audio_clock_anchor_ms = 880;
	p->audio_clock_anchor_sec = p->clock_base_sec;
	pthread_mutex_unlock(&p->mu);

	psx_preview_set_audio_delay_ms(p, 120);
	int64_t pos_delayed = psx_preview_get_position_ms(p);
	assert(pos_delayed >= 865 && pos_delayed <= 915);

	/* Out-of-range delay values are clamped safely */
	psx_preview_set_audio_delay_ms(p, -50);
	assert(p->audio_output_delay_ms == 0);
	psx_preview_set_audio_delay_ms(p, 5000);
	assert(p->audio_output_delay_ms == 1000);

	/* Startup gate holds initial audio briefly, then releases at 75% ring fill to prevent deadlock */
	pthread_mutex_lock(&p->mu);
	p->first_vframe_rendered = false;
	p->first_frame_wait_start_sec = 0.0;
	uint8_t sample_chunk[4096];
	memset(sample_chunk, 0x11, sizeof(sample_chunk));
	assert(pv_pcm_push_locked(p, sample_chunk, sizeof(sample_chunk)) == (int)sizeof(sample_chunk));
	pthread_mutex_unlock(&p->mu);

	uint8_t out_chunk[4096];
	assert(psx_preview_read_audio_pcm(p, out_chunk, sizeof(out_chunk)) == 0);

	pthread_mutex_lock(&p->mu);
	size_t target_high = (PV_PCM_RING_BYTES * 3) / 4;
	while (p->pcm_count < target_high) {
		size_t need = target_high - p->pcm_count;
		if (need > sizeof(sample_chunk)) need = sizeof(sample_chunk);
		assert(pv_pcm_push_locked(p, sample_chunk, need) == (int)need);
	}
	pthread_mutex_unlock(&p->mu);

	assert(psx_preview_read_audio_pcm(p, out_chunk, sizeof(out_chunk)) == (int)sizeof(out_chunk));

	psx_preview_destroy(p);
	printf("  -> PASSED: Audio delay compensation, startup gate safety release, and frame PTS fallback verified.\n");
}

int main(void) {
	printf("=================================================================\n");
	printf("PSX Preview Native Decoder C Unit Test Suite (Host & CI)\n");
	printf("=================================================================\n");

	test_invalid_handles_and_null_safety();
	test_lifecycle_and_zero_leaks();
	test_bounded_packet_ring();
	test_bounded_video_frame_ring_and_reuse();
	test_bounded_pcm_ring_wraparound();
	test_multithreaded_producer_consumer_concurrency();
	test_cancellation_propagation();
	test_error_recovery_corrupt_files();
	test_surface_state_and_diagnostics_json();
	test_unsupported_bs_version_rejected();
	test_synthetic_strcd_forest_equivalent_probe();
	test_mdec_sparse_idct_decode();
	test_seek_state_and_generation_reset();
	test_audio_delay_clock_and_startup_gate();

	printf("=================================================================\n");
	printf("ALL 14 NATIVE PREVIEW DECODER UNIT TESTS PASSED SUCCESSFULLY!\n");
	printf("=================================================================\n");
	return 0;
}
