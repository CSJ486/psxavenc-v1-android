#include "psxavenc_gl.h"
#include "psxavenc_log.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include <stdlib.h>
#include <string.h>

struct psx_gl_renderer_s {
	ANativeWindow *window;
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

static GLuint compile_shader(GLenum type, const char *src) {
	GLuint sh = glCreateShader(type);
	if (!sh) return 0;
	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	GLint ok = 0;
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static void destroy_gl_objects(psx_gl_renderer_t *r) {
	if (r->tex_y) { glDeleteTextures(1, &r->tex_y); r->tex_y = 0; }
	if (r->tex_u) { glDeleteTextures(1, &r->tex_u); r->tex_u = 0; }
	if (r->tex_v) { glDeleteTextures(1, &r->tex_v); r->tex_v = 0; }
	if (r->program) { glDeleteProgram(r->program); r->program = 0; }
	r->tex_w = 0;
	r->tex_h = 0;
}

static void destroy_egl_surface(psx_gl_renderer_t *r) {
	if (r->display != EGL_NO_DISPLAY) {
		if (r->surface != EGL_NO_SURFACE) {
			eglMakeCurrent(r->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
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
			eglMakeCurrent(r->display, r->surface, r->surface, r->context);
			destroy_gl_objects(r);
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
	r->tex_y = r->tex_u = r->tex_v = 0;
	r->program = 0;
	r->tex_w = r->tex_h = 0;
}

static bool ensure_program_and_textures(psx_gl_renderer_t *r, int w, int h) {
	if (!r->program) {
		GLuint vs = compile_shader(GL_VERTEX_SHADER, VERT_SHADER_SRC);
		GLuint fs = compile_shader(GL_FRAGMENT_SHADER, FRAG_SHADER_SRC);
		if (!vs || !fs) {
			if (vs) glDeleteShader(vs);
			if (fs) glDeleteShader(fs);
			return false;
		}
		GLuint prog = glCreateProgram();
		if (!prog) {
			glDeleteShader(vs);
			glDeleteShader(fs);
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
			glDeleteProgram(prog);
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
	}

	if (!r->tex_y || r->tex_w != w || r->tex_h != h) {
		if (!r->tex_y) glGenTextures(1, &r->tex_y);
		if (!r->tex_u) glGenTextures(1, &r->tex_u);
		if (!r->tex_v) glGenTextures(1, &r->tex_v);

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
		r->tex_w = w;
		r->tex_h = h;
	}
	return true;
}

static bool init_egl_for_window(psx_gl_renderer_t *r) {
	if (!r->window) return false;
	if (r->display == EGL_NO_DISPLAY) {
		r->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
		if (r->display == EGL_NO_DISPLAY) return false;
		EGLint maj = 0, min = 0;
		if (!eglInitialize(r->display, &maj, &min)) {
			r->display = EGL_NO_DISPLAY;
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
			destroy_egl(r);
			return false;
		}
		const EGLint ctx_attrs[] = {
			EGL_CONTEXT_CLIENT_VERSION, 2,
			EGL_NONE
		};
		r->context = eglCreateContext(r->display, r->config, EGL_NO_CONTEXT, ctx_attrs);
		if (r->context == EGL_NO_CONTEXT) {
			destroy_egl(r);
			return false;
		}
	}

	destroy_egl_surface(r);
	EGLint fmt = 0;
	eglGetConfigAttrib(r->display, r->config, EGL_NATIVE_VISUAL_ID, &fmt);
	ANativeWindow_setBuffersGeometry(r->window, 0, 0, fmt);
	r->surface = eglCreateWindowSurface(r->display, r->config, r->window, NULL);
	if (r->surface == EGL_NO_SURFACE) return false;
	if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) {
		destroy_egl_surface(r);
		return false;
	}
	eglSwapInterval(r->display, 1);
	eglQuerySurface(r->display, r->surface, EGL_WIDTH, &r->surface_w);
	eglQuerySurface(r->display, r->surface, EGL_HEIGHT, &r->surface_h);
	return true;
}

psx_gl_renderer_t *psx_gl_create(void) {
	psx_gl_renderer_t *r = calloc(1, sizeof(*r));
	if (!r) return NULL;
	r->display = EGL_NO_DISPLAY;
	r->context = EGL_NO_CONTEXT;
	r->surface = EGL_NO_SURFACE;
	return r;
}

void psx_gl_destroy(psx_gl_renderer_t *r) {
	if (!r) return;
	destroy_egl(r);
	if (r->window) {
		ANativeWindow_release(r->window);
		r->window = NULL;
	}
	free(r);
}

bool psx_gl_set_window(psx_gl_renderer_t *r, ANativeWindow *window) {
	if (!r) return false;
	if (r->window == window && r->surface != EGL_NO_SURFACE) return true;
	destroy_egl_surface(r);
	if (r->window) {
		ANativeWindow_release(r->window);
		r->window = NULL;
	}
	if (!window) return true;
	ANativeWindow_acquire(window);
	r->window = window;
	return init_egl_for_window(r);
}

static void upload_plane(GLuint tex, const uint8_t *data, int stride, int w, int h) {
	glBindTexture(GL_TEXTURE_2D, tex);
	if (stride == w) {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
	} else {
		for (int row = 0; row < h; row++) {
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, row, w, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE,
			                data + (size_t)row * (size_t)stride);
		}
	}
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
	if (!r || !r->window || !y || !u || !v || width <= 0 || height <= 0) return false;
	if (r->surface == EGL_NO_SURFACE) {
		if (!init_egl_for_window(r)) return false;
	}
	if (eglGetCurrentContext() != r->context || eglGetCurrentSurface(EGL_DRAW) != r->surface) {
		if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) {
			if (out_surface_lost) *out_surface_lost = true;
			return false;
		}
	}

	eglQuerySurface(r->display, r->surface, EGL_WIDTH, &r->surface_w);
	eglQuerySurface(r->display, r->surface, EGL_HEIGHT, &r->surface_h);
	if (r->surface_w <= 0 || r->surface_h <= 0) return false;

	if (!ensure_program_and_textures(r, width, height)) return false;

	glViewport(0, 0, r->surface_w, r->surface_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	glActiveTexture(GL_TEXTURE0);
	upload_plane(r->tex_y, y, y_stride, width, height);
	glActiveTexture(GL_TEXTURE1);
	upload_plane(r->tex_u, u, u_stride, width / 2, height / 2);
	glActiveTexture(GL_TEXTURE2);
	upload_plane(r->tex_v, v, v_stride, width / 2, height / 2);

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
		if (e == EGL_BAD_SURFACE || e == EGL_CONTEXT_LOST) {
			if (out_surface_lost) *out_surface_lost = true;
			destroy_egl_surface(r);
		}
		return false;
	}
	return true;
}

void psx_gl_clear(psx_gl_renderer_t *r) {
	if (!r || !r->window || r->surface == EGL_NO_SURFACE) return;
	if (!eglMakeCurrent(r->display, r->surface, r->surface, r->context)) return;
	glViewport(0, 0, r->surface_w, r->surface_h);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	eglSwapBuffers(r->display, r->surface);
}

int psx_gl_get_surface_width(const psx_gl_renderer_t *r) {
	return r ? r->surface_w : 0;
}

int psx_gl_get_surface_height(const psx_gl_renderer_t *r) {
	return r ? r->surface_h : 0;
}
