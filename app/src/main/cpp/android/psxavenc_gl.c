#include "psxavenc_gl.h"
#include "psxavenc_log.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct psx_gl_renderer_s {
	ANativeWindow *window;
	uint64_t surface_gen;
	EGLDisplay display;
	EGLConfig config;
	EGLContext context;
	EGLSurface surface;
	int surface_w;
	int surface_h;

	GLuint program;
	GLint loc_pos;
	GLint loc_tex;
	GLint loc_tex_y;
	GLint loc_tex_u;
	GLint loc_tex_v;
	GLint loc_full_range;

	GLuint tex_y;
	GLuint tex_u;
	GLuint tex_v;
	int tex_w;
	int tex_h;

	/* Reusable tightly-packed staging buffer for strided planes */
	uint8_t *staging;
	size_t staging_cap;

	/* Diagnostic state */
	char surface_status[32];
	char egl_status[32];
	char renderer_name[96];
	char last_error[160];
};

static const char *VERT_SHADER_SRC =
	"attribute vec2 aPos;\n"
	"attribute vec2 aTex;\n"
	"varying vec2 vTex;\n"
	"void main() {\n"
	"  gl_Position = vec4(aPos, 0.0, 1.0);\n"
	"  vTex = aTex;\n"
	"}\n";

static const char *FRAG_SHADER_SRC =
	"precision mediump float;\n"
	"varying vec2 vTex;\n"
	"uniform sampler2D uTexY;\n"
	"uniform sampler2D uTexU;\n"
	"uniform sampler2D uTexV;\n"
	"uniform float uFullRange;\n"
	"void main() {\n"
	"  float y = texture2D(uTexY, vTex).r;\n"
	"  float u = texture2D(uTexU, vTex).r - 0.5;\n"
	"  float v = texture2D(uTexV, vTex).r - 0.5;\n"
	"  if (uFullRange < 0.5) {\n"
	"    y = (y - 0.0627451) * 1.1643836;\n"
	"    u = u * 1.1383929;\n"
	"    v = v * 1.1383929;\n"
	"  }\n"
	"  float r = clamp(y + 1.402 * v, 0.0, 1.0);\n"
	"  float g = clamp(y - 0.344136 * u - 0.714136 * v, 0.0, 1.0);\n"
	"  float b = clamp(y + 1.772 * u, 0.0, 1.0);\n"
	"  gl_FragColor = vec4(r, g, b, 1.0);\n"
	"}\n";

static const char *egl_err_str(EGLint err) {
	switch (err) {
		case EGL_SUCCESS: return "EGL_SUCCESS";
		case EGL_NOT_INITIALIZED: return "EGL_NOT_INITIALIZED";
		case EGL_BAD_ACCESS: return "EGL_BAD_ACCESS";
		case EGL_BAD_ALLOC: return "EGL_BAD_ALLOC";
		case EGL_BAD_ATTRIBUTE: return "EGL_BAD_ATTRIBUTE";
		case EGL_BAD_CONFIG: return "EGL_BAD_CONFIG";
		case EGL_BAD_CONTEXT: return "EGL_BAD_CONTEXT";
		case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
		case EGL_BAD_DISPLAY: return "EGL_BAD_DISPLAY";
		case EGL_BAD_MATCH: return "EGL_BAD_MATCH";
		case EGL_BAD_NATIVE_PIXMAP: return "EGL_BAD_NATIVE_PIXMAP";
		case EGL_BAD_NATIVE_WINDOW: return "EGL_BAD_NATIVE_WINDOW";
		case EGL_BAD_PARAMETER: return "EGL_BAD_PARAMETER";
		case EGL_BAD_SURFACE: return "EGL_BAD_SURFACE";
		case EGL_CONTEXT_LOST: return "EGL_CONTEXT_LOST";
		default: return "EGL_UNKNOWN_ERROR";
	}
}

static void set_str(char *dst, size_t dst_sz, const char *val) {
	if (!dst || dst_sz == 0) return;
	snprintf(dst, dst_sz, "%s", val ? val : "");
}

static void record_egl_error(psx_gl_renderer_t *r, const char *where, EGLint err) {
	snprintf(r->last_error, sizeof(r->last_error), "%s: %s (0x%x)", where, egl_err_str(err), (unsigned)err);
	psxavenc_log_msg(2, NULL, NULL, "GL %s", r->last_error);
}

static GLuint compile_shader(psx_gl_renderer_t *r, GLenum type, const char *src) {
	GLuint sh = glCreateShader(type);
	if (!sh) {
		snprintf(r->last_error, sizeof(r->last_error), "glCreateShader failed (0x%x)", (unsigned)glGetError());
		psxavenc_log_msg(2, NULL, NULL, "GL %s", r->last_error);
		return 0;
	}
	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	GLint ok = 0;
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[128] = {0};
		glGetShaderInfoLog(sh, (GLsizei)sizeof(log), NULL, log);
		snprintf(r->last_error, sizeof(r->last_error), "Shader compile failed: %.120s", log);
		psxavenc_log_msg(2, NULL, NULL, "GL %s", r->last_error);
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static void reset_gl_handles(psx_gl_renderer_t *r) {
	r->tex_y = 0;
	r->tex_u = 0;
	r->tex_v = 0;
	r->program = 0;
	r->tex_w = 0;
	r->tex_h = 0;
}

static void destroy_gl_objects(psx_gl_renderer_t *r) {
	if (r->tex_y) glDeleteTextures(1, &r->tex_y);
	if (r->tex_u) glDeleteTextures(1, &r->tex_u);
	if (r->tex_v) glDeleteTextures(1, &r->tex_v);
	if (r->program) glDeleteProgram(r->program);
	reset_gl_handles(r);
}

static void destroy_egl_surface(psx_gl_renderer_t *r) {
	if (r->display != EGL_NO_DISPLAY) {
		eglMakeCurrent(r->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (r->surface != EGL_NO_SURFACE) {
			eglDestroySurface(r->display, r->surface);
			r->surface = EGL_NO_SURFACE;
		}
	}
	r->surface_w = 0;
	r->surface_h = 0;
}

static void destroy_egl(psx_gl_renderer_t *r) {
	if (r->display != EGL_NO_DISPLAY) {
		if (r->context != EGL_NO_CONTEXT && r->surface != EGL_NO_SURFACE) {
			if (eglMakeCurrent(r->display, r->surface, r->surface, r->context)) {
				destroy_gl_objects(r);
			}
		}
		eglMakeCurrent(r->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (r->surface != EGL_NO_SURFACE) {
			eglDestroySurface(r->display, r->surface);
			r->surface = EGL_NO_SURFACE;
		}
		if (r->context != EGL_NO_CONTEXT) {
			eglDestroyContext(r->display, r->context);
			r->context = EGL_NO_CONTEXT;
		}
		eglTerminate(r->display);
		r->display = EGL_NO_DISPLAY;
	}
	r->surface_w = 0;
	r->surface_h = 0;
	reset_gl_handles(r);
}

static bool ensure_program_and_textures(psx_gl_renderer_t *r, int w, int h) {
	if (!r->program) {
		GLuint vs = compile_shader(r, GL_VERTEX_SHADER, VERT_SHADER_SRC);
		GLuint fs = compile_shader(r, GL_FRAGMENT_SHADER, FRAG_SHADER_SRC);
		if (!vs || !fs) {
			if (vs) glDeleteShader(vs);
			if (fs) glDeleteShader(fs);
			set_str(r->egl_status, sizeof(r->egl_status), "SHADER_ERROR");
			return false;
		}
		GLuint prog = glCreateProgram();
		if (!prog) {
			glDeleteShader(vs);
			glDeleteShader(fs);
			set_str(r->egl_status, sizeof(r->egl_status), "SHADER_ERROR");
			return false;
		}
		glAttachShader(prog, vs);
		glAttachShader(prog, fs);
		glLinkProgram(prog);
		glDeleteShader(vs);
		glDeleteShader(fs);
		GLint linked = 0;
		glGetProgramiv(prog, GL_LINK_STATUS, &linked);
		if (!linked) {
			char log[128] = {0};
			glGetProgramInfoLog(prog, (GLsizei)sizeof(log), NULL, log);
			snprintf(r->last_error, sizeof(r->last_error), "Program link failed: %.120s", log);
			psxavenc_log_msg(2, NULL, NULL, "GL %s", r->last_error);
			glDeleteProgram(prog);
			set_str(r->egl_status, sizeof(r->egl_status), "SHADER_ERROR");
			return false;
		}
		r->program = prog;
		r->loc_pos = glGetAttribLocation(prog, "aPos");
		r->loc_tex = glGetAttribLocation(prog, "aTex");
		r->loc_tex_y = glGetUniformLocation(prog, "uTexY");
		r->loc_tex_u = glGetUniformLocation(prog, "uTexU");
		r->loc_tex_v = glGetUniformLocation(prog, "uTexV");
		r->loc_full_range = glGetUniformLocation(prog, "uFullRange");
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

		const GLubyte *gl_ren = glGetString(GL_RENDERER);
		if (gl_ren && gl_ren[0]) {
			snprintf(r->renderer_name, sizeof(r->renderer_name), "%s", (const char *)gl_ren);
		}
	}

	if (w < 2 || h < 2) {
		set_str(r->egl_status, sizeof(r->egl_status), "GL_ERROR");
		return false;
	}
	if (!r->tex_y || !r->tex_u || !r->tex_v || r->tex_w != w || r->tex_h != h) {
		if (!r->tex_y) glGenTextures(1, &r->tex_y);
		if (!r->tex_u) glGenTextures(1, &r->tex_u);
		if (!r->tex_v) glGenTextures(1, &r->tex_v);
		if (!r->tex_y || !r->tex_u || !r->tex_v) {
			snprintf(r->last_error, sizeof(r->last_error), "glGenTextures failed (0x%x)", (unsigned)glGetError());
			set_str(r->egl_status, sizeof(r->egl_status), "GL_ERROR");
			return false;
		}

		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		GLuint texs[3] = { r->tex_y, r->tex_u, r->tex_v };
		int tw[3] = { w, w / 2, w / 2 };
		int th[3] = { h, h / 2, h / 2 };
		for (int i = 0; i < 3; i++) {
			glBindTexture(GL_TEXTURE_2D, texs[i]);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, tw[i], th[i], 0,
			             GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
		}
		GLenum gerr = glGetError();
		if (gerr != GL_NO_ERROR) {
			snprintf(r->last_error, sizeof(r->last_error), "glTexImage2D failed (0x%x)", (unsigned)gerr);
			set_str(r->egl_status, sizeof(r->egl_status), "GL_ERROR");
			return false;
		}
		r->tex_w = w;
		r->tex_h = h;
	}
	return true;
}

static bool init_egl_display_and_context(psx_gl_renderer_t *r) {
	if (r->display == EGL_NO_DISPLAY) {
		r->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
		if (r->display == EGL_NO_DISPLAY) {
			record_egl_error(r, "eglGetDisplay", eglGetError());
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
			return false;
		}
		EGLint maj = 0, min = 0;
		if (!eglInitialize(r->display, &maj, &min)) {
			record_egl_error(r, "eglInitialize", eglGetError());
			r->display = EGL_NO_DISPLAY;
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
			return false;
		}
		const EGLint cfg_attrs[] = {
			EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
			EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
			EGL_RED_SIZE, 8,
			EGL_GREEN_SIZE, 8,
			EGL_BLUE_SIZE, 8,
			EGL_NONE
		};
		EGLint num_cfg = 0;
		if (!eglChooseConfig(r->display, cfg_attrs, &r->config, 1, &num_cfg) || num_cfg < 1) {
			record_egl_error(r, "eglChooseConfig", eglGetError());
			destroy_egl(r);
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
			return false;
		}
	}
	if (r->context == EGL_NO_CONTEXT) {
		const EGLint ctx_attrs[] = {
			EGL_CONTEXT_CLIENT_VERSION, 2,
			EGL_NONE
		};
		r->context = eglCreateContext(r->display, r->config, EGL_NO_CONTEXT, ctx_attrs);
		if (r->context == EGL_NO_CONTEXT) {
			record_egl_error(r, "eglCreateContext", eglGetError());
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
			return false;
		}
		reset_gl_handles(r);
	}
	return true;
}

static bool init_egl_for_window(psx_gl_renderer_t *r) {
	if (!r->window) {
		set_str(r->surface_status, sizeof(r->surface_status), "NONE");
		set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
		return false;
	}
	if (!init_egl_display_and_context(r)) {
		set_str(r->surface_status, sizeof(r->surface_status), "ERROR");
		return false;
	}

	destroy_egl_surface(r);
	EGLint fmt = 0;
	if (eglGetConfigAttrib(r->display, r->config, EGL_NATIVE_VISUAL_ID, &fmt) && fmt != 0) {
		ANativeWindow_setBuffersGeometry(r->window, 0, 0, fmt);
	}
	r->surface = eglCreateWindowSurface(r->display, r->config, r->window, NULL);
	if (r->surface == EGL_NO_SURFACE) {
		EGLint err = eglGetError();
		record_egl_error(r, "eglCreateWindowSurface", err);
		set_str(r->surface_status, sizeof(r->surface_status), "ERROR");
		set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
		return false;
	}
	if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) {
		EGLint err = eglGetError();
		record_egl_error(r, "eglMakeCurrent", err);
		destroy_egl_surface(r);
		if (err == EGL_CONTEXT_LOST) {
			/* Rebuild context and GL objects cleanly on next attempt */
			if (r->context != EGL_NO_CONTEXT) {
				eglDestroyContext(r->display, r->context);
				r->context = EGL_NO_CONTEXT;
			}
			reset_gl_handles(r);
			set_str(r->egl_status, sizeof(r->egl_status), "CONTEXT_LOST");
		} else {
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
		}
		set_str(r->surface_status, sizeof(r->surface_status), "LOST");
		return false;
	}
	eglSwapInterval(r->display, 1);
	eglQuerySurface(r->display, r->surface, EGL_WIDTH, &r->surface_w);
	eglQuerySurface(r->display, r->surface, EGL_HEIGHT, &r->surface_h);
	if (r->renderer_name[0] == '\0') {
		const GLubyte *gl_ren = glGetString(GL_RENDERER);
		if (gl_ren && gl_ren[0]) {
			snprintf(r->renderer_name, sizeof(r->renderer_name), "%s", (const char *)gl_ren);
		}
	}
	r->last_error[0] = '\0';
	set_str(r->surface_status, sizeof(r->surface_status), "ATTACHED");
	set_str(r->egl_status, sizeof(r->egl_status), "READY");
	return true;
}

psx_gl_renderer_t *psx_gl_create(void) {
	psx_gl_renderer_t *r = calloc(1, sizeof(*r));
	if (!r) return NULL;
	r->display = EGL_NO_DISPLAY;
	r->context = EGL_NO_CONTEXT;
	r->surface = EGL_NO_SURFACE;
	set_str(r->surface_status, sizeof(r->surface_status), "NONE");
	set_str(r->egl_status, sizeof(r->egl_status), "UNINIT");
	set_str(r->renderer_name, sizeof(r->renderer_name), "unknown");
	return r;
}

void psx_gl_destroy(psx_gl_renderer_t *r) {
	if (!r) return;
	destroy_egl(r);
	if (r->window) {
		ANativeWindow_release(r->window);
		r->window = NULL;
	}
	free(r->staging);
	r->staging = NULL;
	r->staging_cap = 0;
	free(r);
}

bool psx_gl_set_window_gen(psx_gl_renderer_t *r, ANativeWindow *window, uint64_t surface_gen) {
	if (!r) return false;
	if (!window) {
		destroy_egl_surface(r);
		if (r->window) {
			ANativeWindow_release(r->window);
			r->window = NULL;
		}
		r->surface_gen = surface_gen;
		set_str(r->surface_status, sizeof(r->surface_status), "NONE");
		if (r->display != EGL_NO_DISPLAY && r->context != EGL_NO_CONTEXT) {
			set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
		}
		return true;
	}

	/* Verify generation AND surface validity; never blindly reuse a recycled ANativeWindow*. */
	if (r->window == window && r->surface_gen == surface_gen && r->surface != EGL_NO_SURFACE) {
		EGLint sw = 0, sh = 0;
		if (eglQuerySurface(r->display, r->surface, EGL_WIDTH, &sw) &&
		    eglQuerySurface(r->display, r->surface, EGL_HEIGHT, &sh) &&
		    sw > 0 && sh > 0) {
			r->surface_w = sw;
			r->surface_h = sh;
			set_str(r->surface_status, sizeof(r->surface_status), "ATTACHED");
			set_str(r->egl_status, sizeof(r->egl_status), "READY");
			return true;
		}
	}

	destroy_egl_surface(r);
	if (r->window) {
		ANativeWindow_release(r->window);
		r->window = NULL;
	}
	ANativeWindow_acquire(window);
	r->window = window;
	r->surface_gen = surface_gen;

	if (!init_egl_for_window(r)) {
		/* If context was lost during init, retry once immediately with a fresh context. */
		if (strcmp(r->egl_status, "CONTEXT_LOST") == 0) {
			return init_egl_for_window(r);
		}
		return false;
	}
	return true;
}

bool psx_gl_set_window(psx_gl_renderer_t *r, ANativeWindow *window) {
	if (!r) return false;
	uint64_t next_gen = (window == NULL) ? (r->surface_gen + 1) : (r->surface_gen == 0 ? 1 : r->surface_gen + 1);
	return psx_gl_set_window_gen(r, window, next_gen);
}

static bool upload_plane(psx_gl_renderer_t *r, GLuint tex, const uint8_t *data, int stride, int w, int h) {
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glBindTexture(GL_TEXTURE_2D, tex);
	if (stride == w) {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
		return true;
	}
	/* Pack strided rows into reusable staging buffer for a single fast glTexSubImage2D upload. */
	size_t need = (size_t)w * (size_t)h;
	if (need > r->staging_cap) {
		uint8_t *nb = realloc(r->staging, need);
		if (!nb) {
			for (int row = 0; row < h; row++) {
				glTexSubImage2D(GL_TEXTURE_2D, 0, 0, row, w, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE,
				                data + (size_t)row * (size_t)stride);
			}
			return true;
		}
		r->staging = nb;
		r->staging_cap = need;
	}
	for (int row = 0; row < h; row++) {
		memcpy(r->staging + (size_t)row * (size_t)w,
		       data + (size_t)row * (size_t)stride,
		       (size_t)w);
	}
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, r->staging);
	return true;
}

bool psx_gl_render_yuv420p(psx_gl_renderer_t *r,
                           const uint8_t *y, int y_stride,
                           const uint8_t *u, int u_stride,
                           const uint8_t *v, int v_stride,
                           int width, int height,
                           int scale_mode,
                           bool full_range,
                           bool *out_surface_lost) {
	if (out_surface_lost) *out_surface_lost = false;
	if (!r || !y || !u || !v || width <= 0 || height <= 0) return false;
	if (!r->window) {
		if (out_surface_lost) *out_surface_lost = true;
		set_str(r->surface_status, sizeof(r->surface_status), "NONE");
		set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
		return false;
	}
	if (r->surface == EGL_NO_SURFACE) {
		if (!init_egl_for_window(r)) {
			if (out_surface_lost) *out_surface_lost = true;
			return false;
		}
	}
	if (eglGetCurrentContext() != r->context || eglGetCurrentSurface(EGL_DRAW) != r->surface) {
		if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) {
			EGLint e = eglGetError();
			record_egl_error(r, "eglMakeCurrent(render)", e);
			if (e == EGL_CONTEXT_LOST || e == EGL_BAD_CONTEXT || e == EGL_BAD_ACCESS) {
				destroy_egl_surface(r);
				if (e != EGL_BAD_ACCESS && r->context != EGL_NO_CONTEXT) {
					eglDestroyContext(r->display, r->context);
				}
				r->context = EGL_NO_CONTEXT;
				reset_gl_handles(r);
				set_str(r->egl_status, sizeof(r->egl_status), "CONTEXT_LOST");
			} else {
				destroy_egl_surface(r);
				set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
			}
			set_str(r->surface_status, sizeof(r->surface_status), "LOST");
			if (out_surface_lost) *out_surface_lost = true;
			return false;
		}
	}

	if (!eglQuerySurface(r->display, r->surface, EGL_WIDTH, &r->surface_w) ||
	    !eglQuerySurface(r->display, r->surface, EGL_HEIGHT, &r->surface_h) ||
	    r->surface_w <= 0 || r->surface_h <= 0) {
		set_str(r->surface_status, sizeof(r->surface_status), "LOST");
		if (out_surface_lost) *out_surface_lost = true;
		return false;
	}

	if (!ensure_program_and_textures(r, width, height)) return false;

	glViewport(0, 0, r->surface_w, r->surface_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	glActiveTexture(GL_TEXTURE0);
	upload_plane(r, r->tex_y, y, y_stride, width, height);
	glActiveTexture(GL_TEXTURE1);
	upload_plane(r, r->tex_u, u, u_stride, width / 2, height / 2);
	glActiveTexture(GL_TEXTURE2);
	upload_plane(r, r->tex_v, v, v_stride, width / 2, height / 2);

	float sx = 1.0f, sy = 1.0f;
	if (scale_mode == PSX_GL_SCALE_ORIGINAL && r->surface_w > width && r->surface_h > height) {
		sx = (float)width / (float)r->surface_w;
		sy = (float)height / (float)r->surface_h;
	} else if (scale_mode != PSX_GL_SCALE_STRETCH) {
		float video_ar = (float)width / (float)height;
		float surf_ar = (float)r->surface_w / (float)r->surface_h;
		if (surf_ar > video_ar) {
			sx = video_ar / surf_ar;
		} else {
			sy = surf_ar / video_ar;
		}
	}

	const GLfloat verts[8] = {
		-sx, -sy,
		 sx, -sy,
		-sx,  sy,
		 sx,  sy
	};
	const GLfloat texcoords[8] = {
		0.0f, 1.0f,
		1.0f, 1.0f,
		0.0f, 0.0f,
		1.0f, 0.0f
	};

	glUseProgram(r->program);
	glUniform1i(r->loc_tex_y, 0);
	glUniform1i(r->loc_tex_u, 1);
	glUniform1i(r->loc_tex_v, 2);
	glUniform1f(r->loc_full_range, full_range ? 1.0f : 0.0f);

	glEnableVertexAttribArray((GLuint)r->loc_pos);
	glVertexAttribPointer((GLuint)r->loc_pos, 2, GL_FLOAT, GL_FALSE, 0, verts);
	glEnableVertexAttribArray((GLuint)r->loc_tex);
	glVertexAttribPointer((GLuint)r->loc_tex, 2, GL_FLOAT, GL_FALSE, 0, texcoords);

	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

	glDisableVertexAttribArray((GLuint)r->loc_pos);
	glDisableVertexAttribArray((GLuint)r->loc_tex);

	if (!eglSwapBuffers(r->display, r->surface)) {
		EGLint e = eglGetError();
		record_egl_error(r, "eglSwapBuffers", e);
		if (e == EGL_CONTEXT_LOST) {
			destroy_egl_surface(r);
			if (r->context != EGL_NO_CONTEXT) {
				eglDestroyContext(r->display, r->context);
				r->context = EGL_NO_CONTEXT;
			}
			reset_gl_handles(r);
			set_str(r->egl_status, sizeof(r->egl_status), "CONTEXT_LOST");
			set_str(r->surface_status, sizeof(r->surface_status), "LOST");
			if (out_surface_lost) *out_surface_lost = true;
		} else if (e == EGL_BAD_SURFACE || e == EGL_BAD_NATIVE_WINDOW || e == EGL_BAD_ALLOC) {
			destroy_egl_surface(r);
			set_str(r->egl_status, sizeof(r->egl_status), "NO_SURFACE");
			set_str(r->surface_status, sizeof(r->surface_status), "LOST");
			if (out_surface_lost) *out_surface_lost = true;
		} else {
			set_str(r->egl_status, sizeof(r->egl_status), "ERROR");
		}
		return false;
	}
	set_str(r->surface_status, sizeof(r->surface_status), "ATTACHED");
	set_str(r->egl_status, sizeof(r->egl_status), "READY");
	return true;
}

void psx_gl_release_thread(psx_gl_renderer_t *r) {
	if (!r || r->display == EGL_NO_DISPLAY) return;
	if (eglGetCurrentContext() == r->context && r->context != EGL_NO_CONTEXT) {
		eglMakeCurrent(r->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	}
}

void psx_gl_clear(psx_gl_renderer_t *r) {
	if (!r || !r->window || r->surface == EGL_NO_SURFACE) return;
	if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) return;
	glViewport(0, 0, r->surface_w, r->surface_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	eglSwapBuffers(r->display, r->surface);
	psx_gl_release_thread(r);
}

int psx_gl_get_surface_width(const psx_gl_renderer_t *r) {
	return r ? r->surface_w : 0;
}

int psx_gl_get_surface_height(const psx_gl_renderer_t *r) {
	return r ? r->surface_h : 0;
}

bool psx_gl_is_ready(const psx_gl_renderer_t *r) {
	return r && r->window != NULL && r->surface != EGL_NO_SURFACE && r->context != EGL_NO_CONTEXT;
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
