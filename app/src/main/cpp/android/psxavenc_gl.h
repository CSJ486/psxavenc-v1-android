#ifndef PSXAVENC_GL_H
#define PSXAVENC_GL_H

#include <android/native_window.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	PSX_GL_SCALE_FIT = 0,
	PSX_GL_SCALE_ORIGINAL = 1,
	PSX_GL_SCALE_STRETCH = 2
} psx_gl_scale_mode_t;

typedef struct psx_gl_renderer_s psx_gl_renderer_t;

psx_gl_renderer_t *psx_gl_create(void);
void psx_gl_destroy(psx_gl_renderer_t *r);

/* Attaches or detaches (window == NULL) an ANativeWindow.
 * Caller retains ownership of window; renderer calls acquire/release internally.
 * Always pass an incrementing generation number when a Surface is recreated so
 * recycled ANativeWindow* addresses still rebuild the EGLSurface cleanly. */
bool psx_gl_set_window(psx_gl_renderer_t *r, ANativeWindow *window);
bool psx_gl_set_window_gen(psx_gl_renderer_t *r, ANativeWindow *window, uint64_t surface_gen);

/* Uploads and presents a planar YUV420P frame using reusable GL_LUMINANCE textures
 * and full-range/limited-range BT.601 YCbCr->RGB shader conversion. */
bool psx_gl_render_yuv420p(psx_gl_renderer_t *r,
                           const uint8_t *y, int y_stride,
                           const uint8_t *u, int u_stride,
                           const uint8_t *v, int v_stride,
                           int width, int height,
                           int scale_mode,
                           bool full_range,
                           bool *out_surface_lost);

void psx_gl_clear(psx_gl_renderer_t *r);
void psx_gl_release_thread(psx_gl_renderer_t *r);
int psx_gl_get_surface_width(const psx_gl_renderer_t *r);
int psx_gl_get_surface_height(const psx_gl_renderer_t *r);
bool psx_gl_is_ready(const psx_gl_renderer_t *r);
const char *psx_gl_get_surface_status(const psx_gl_renderer_t *r);
const char *psx_gl_get_egl_status(const psx_gl_renderer_t *r);
const char *psx_gl_get_renderer_name(const psx_gl_renderer_t *r);
const char *psx_gl_get_last_error(const psx_gl_renderer_t *r);

#ifdef __cplusplus
}
#endif

#endif /* PSXAVENC_GL_H */
