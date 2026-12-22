/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2021      Rinnegatamante
 * Copyright (C) 2022-2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "utils/glutil.h"

#include "config.h"
#include "utils/utils.h"
#include "utils/dialog.h"
#include "utils/logger.h"

#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include "utils/gltrace.h"
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/stat.h>

// Helpers for our handling of shaders
GLboolean skip_next_compile = GL_FALSE;
char next_shader_fname[256];
void load_shader(GLuint shader, const char * string, size_t length);

/* Last GLSL source submitted per shader object, kept so a failed compile can
 * be reported together with the original source. */
static struct {
    GLuint shader;
    char *src;
} shader_sources[64];

static void record_shader_source(GLuint shader, const char *src) {
    for (int i = 0; i < 64; i++) {
        if (shader_sources[i].shader == shader) {
            free(shader_sources[i].src);
            shader_sources[i].src = strdup(src ? src : "");
            return;
        }
    }
    for (int i = 0; i < 64; i++) {
        if (shader_sources[i].shader == 0) {
            shader_sources[i].shader = shader ? shader : 1;
            shader_sources[i].src = strdup(src ? src : "");
            return;
        }
    }
}

static const char *get_shader_source(GLuint shader) {
    for (int i = 0; i < 64; i++)
        if (shader_sources[i].shader == shader)
            return shader_sources[i].src;
    return NULL;
}

void gl_preload() {
    if (!file_exists("ur0:/data/libshacccg.suprx")
        && !file_exists("ur0:/data/external/libshacccg.suprx")) {
        fatal_error("Error: libshacccg.suprx is not installed. "
                    "Google \"ShaRKBR33D\" for quick installation.");
    }

#ifdef USE_GLSL_SHADERS
    vglSetSemanticBindingMode(VGL_MODE_POSTPONED);
#endif
}

void gl_init() {
    vglInitExtended(0, 960, 544, VGL_RAM_THRESHOLD, SCE_GXM_MULTISAMPLE_NONE);

    /* Open a scene before Unity changes any state: a GXM state change made
     * before the very first scene leaves Vita3K's screen black for good. */
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    vglSwapBuffers(GL_FALSE);
    gltrace_init_test();
}

/* --- Per-frame draw statistics (black-screen diagnosis) ---------------------
 * Counts what the game asks GL to do between two swaps and logs a summary for
 * the first frames and then periodically: draw calls, vertices, clears, the
 * framebuffer/program/viewport in use when drawing and GL errors after draws. */
static struct {
    unsigned draws, verts, clears, draws_prog0, draws_fbo_nonzero, draw_errors;
    GLuint last_prog, last_fbo;
    GLint vp[4];
    GLfloat clear_rgba[4];
} g_fs;
static GLuint g_bound_fbo = 0;
static GLuint g_cur_prog = 0;
static unsigned g_frame = 0;
static int g_draw_err_lines = 0;

static void frame_stats_log_and_reset(void) {
    g_frame++;
    if (g_frame <= 5 || g_frame == 30 || g_frame == 60 || g_frame % 300 == 0) {
        l_info("drawstats frame %u: draws=%u verts=%u clears=%u prog0=%u fbo!=0=%u drawerr=%u "
               "last prog=%u fbo=%u viewport=%d,%d %dx%d clear=(%.2f %.2f %.2f %.2f)",
               g_frame, g_fs.draws, g_fs.verts, g_fs.clears, g_fs.draws_prog0,
               g_fs.draws_fbo_nonzero, g_fs.draw_errors, (unsigned) g_fs.last_prog,
               (unsigned) g_fs.last_fbo, g_fs.vp[0], g_fs.vp[1], g_fs.vp[2], g_fs.vp[3],
               g_fs.clear_rgba[0], g_fs.clear_rgba[1], g_fs.clear_rgba[2], g_fs.clear_rgba[3]);
        /* Read back what is actually in the framebuffer before the swap. */
        static const int pts[5][2] = {{480, 272}, {10, 10}, {950, 10}, {10, 534}, {950, 534}};
        char out[160];
        int n = 0;
        for (int i = 0; i < 5; i++) {
            uint8_t px[4] = {0, 0, 0, 0};
            glReadPixels(pts[i][0], pts[i][1], 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            n += snprintf(out + n, sizeof(out) - n, " (%d,%d)=%02x%02x%02x%02x",
                          pts[i][0], pts[i][1], px[0], px[1], px[2], px[3]);
        }
        GLenum e = glGetError();
        l_info("drawstats frame %u pixels:%s%s", g_frame, out, e ? " (glReadPixels GL error)" : "");

        /* GL state that can stop clears and draws from reaching the screen. */
        GLboolean cmask[4] = {0, 0, 0, 0};
        GLint sbox[4] = {0, 0, 0, 0};
        GLint fbo_now = -1;
        glGetBooleanv(GL_COLOR_WRITEMASK, cmask);
        glGetIntegerv(GL_SCISSOR_BOX, sbox);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo_now);
        l_info("drawstats frame %u state: colormask=%d%d%d%d scissor=%d box=%d,%d %dx%d "
               "blend=%d depth=%d stencil=%d cull=%d fbo=%d",
               g_frame, cmask[0], cmask[1], cmask[2], cmask[3],
               (int) glIsEnabled(GL_SCISSOR_TEST), sbox[0], sbox[1], sbox[2], sbox[3],
               (int) glIsEnabled(GL_BLEND), (int) glIsEnabled(GL_DEPTH_TEST),
               (int) glIsEnabled(GL_STENCIL_TEST), (int) glIsEnabled(GL_CULL_FACE), (int) fbo_now);
        while (glGetError() != GL_NO_ERROR) {}
    }
    GLint vp[4] = {g_fs.vp[0], g_fs.vp[1], g_fs.vp[2], g_fs.vp[3]};
    GLfloat cc[4] = {g_fs.clear_rgba[0], g_fs.clear_rgba[1], g_fs.clear_rgba[2], g_fs.clear_rgba[3]};
    memset(&g_fs, 0, sizeof(g_fs));
    memcpy(g_fs.vp, vp, sizeof(vp));
    memcpy(g_fs.clear_rgba, cc, sizeof(cc));
}

/* Step markers for the first frames (find where a frame dies under Vita3K). */
static int g_trace_steps = 0;
void gl_trace_steps(int on) { g_trace_steps = on; }
/* Called by the generated GL thunks (gltrace_thunks.S, Vita3K debug build). */
void gltrace_note(const char *name) { if (g_trace_steps) l_info("glcall: %s", name); }
#define STEP(...) do { if (g_trace_steps) l_info("glstep: " __VA_ARGS__); } while (0)

static void draw_note(const char *fn, GLenum mode, GLsizei count) {
    g_fs.draws++;
    g_fs.verts += (unsigned) count;
    g_fs.last_prog = g_cur_prog;
    g_fs.last_fbo = g_bound_fbo;
    if (g_cur_prog == 0)
        g_fs.draws_prog0++;
    if (g_bound_fbo != 0)
        g_fs.draws_fbo_nonzero++;
    GLenum e = glGetError();
    if (e != GL_NO_ERROR) {
        g_fs.draw_errors++;
        if (g_draw_err_lines < 30) {
            g_draw_err_lines++;
            l_error("drawstats: %s(mode=0x%x count=%d) prog=%u fbo=%u -> GL error 0x%x",
                    fn, (unsigned) mode, (int) count, (unsigned) g_cur_prog,
                    (unsigned) g_bound_fbo, (unsigned) e);
        }
    }
}

void glDrawArrays_soloader(GLenum mode, GLint first, GLsizei count) {
    STEP("glDrawArrays mode=0x%x first=%d count=%d prog=%u", (unsigned) mode, (int) first, (int) count, (unsigned) g_cur_prog);
    glDrawArrays(mode, first, count);
    draw_note("glDrawArrays", mode, count);
}

void glDrawElements_soloader(GLenum mode, GLsizei count, GLenum type, const void *indices) {
    STEP("glDrawElements mode=0x%x count=%d type=0x%x idx=%p prog=%u", (unsigned) mode, (int) count, (unsigned) type, indices, (unsigned) g_cur_prog);
    glDrawElements(mode, count, type, indices);
    draw_note("glDrawElements", mode, count);
}

void glClear_soloader(GLbitfield mask) {
    STEP("glClear 0x%x", (unsigned) mask);
    g_fs.clears++;
    glClear(mask);
}

void glClearColor_soloader(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    g_fs.clear_rgba[0] = r; g_fs.clear_rgba[1] = g; g_fs.clear_rgba[2] = b; g_fs.clear_rgba[3] = a;
#ifdef ETD2_MAGENTA_CLEAR
    /* Diagnostic: a visible clear colour shows whether frames reach the screen. */
    (void) r; (void) g; (void) b; (void) a;
    glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
#else
    glClearColor(r, g, b, a);
#endif
}

void glViewport_soloader(GLint x, GLint y, GLsizei w, GLsizei h) {
    g_fs.vp[0] = x; g_fs.vp[1] = y; g_fs.vp[2] = w; g_fs.vp[3] = h;
    glViewport(x, y, w, h);
}

void glBindFramebuffer_soloader(GLenum target, GLuint fb) {
    static int logged = 0;
    if (fb != 0 && logged < 20) {
        logged++;
        l_info("drawstats: glBindFramebuffer(0x%x, %u) (frame %u)", (unsigned) target, (unsigned) fb, g_frame);
    }
    g_bound_fbo = fb;
    glBindFramebuffer(target, fb);
}

void glUseProgram_soloader(GLuint prog) {
    STEP("glUseProgram %u", (unsigned) prog);
    g_cur_prog = prog;
    glUseProgram(prog);
}

static void loc_reset(GLuint prog);
void glLinkProgram_soloader(GLuint prog) {
    loc_reset(prog);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char info[1024];
        GLsizei n = 0;
        info[0] = '\0';
        glGetProgramInfoLog(prog, (GLsizei) sizeof(info) - 1, &n, info);
        if (n < 0 || n >= (GLsizei) sizeof(info))
            n = (GLsizei) sizeof(info) - 1;
        info[n] = '\0';
        l_error("program %u link failed: %s", (unsigned) prog, n > 0 ? info : "(no info log)");
        GLuint shads[4];
        GLsizei cnt = 0;
        glGetAttachedShaders(prog, 4, &cnt, shads);
        for (GLsizei i = 0; i < cnt; i++) {
            const char *src = get_shader_source(shads[i]);
            l_error("program %u shader %u source:\n%s", (unsigned) prog, (unsigned) shads[i],
                    src ? src : "(not recorded)");
        }
    } else {
        static int linked = 0;
        linked++;
        if (linked <= 40)
            l_info("program %u linked (%d so far)", (unsigned) prog, linked);
    }
}

void gl_swap() {
    STEP("stats");
    frame_stats_log_and_reset();
    extern void input_draw_pointer(void);
    input_draw_pointer();
    STEP("vglSwapBuffers");
    gltrace_before_swap();
    vglSwapBuffers(GL_FALSE);
    gltrace_frame(g_frame + 1);
}

void glShaderSource_soloader(GLuint shader, GLsizei count,
                             const GLchar **string, const GLint *_length) {
#ifdef DEBUG_OPENGL
    sceClibPrintf("[gl_dbg] glShaderSource<%p>(shader: %i, count: %i, string: %p, length: %p)\n", __builtin_return_address(0), shader, count, string, _length);
#endif
    if (!string) {
        l_error("<%p> Shader source string is NULL, count: %i",
                   __builtin_return_address(0), count);
        skip_next_compile = GL_TRUE;
        return;
    } else if (!*string) {
        l_error("<%p> Shader source *string is NULL, count: %i",
                   __builtin_return_address(0), count);
        skip_next_compile = GL_TRUE;
        return;
    }

    size_t total_length = 0;

    for (int i = 0; i < count; ++i) {
        if (!_length) {
            total_length += strlen(string[i]);
        } else {
            total_length += _length[i];
        }
    }

    char * str = malloc(total_length+1);
    size_t l = 0;

    for (int i = 0; i < count; ++i) {
        if (!_length) {
            memcpy(str + l, string[i], strlen(string[i]));
            l += strlen(string[i]);
        } else {
            memcpy(str + l, string[i], _length[i]);
            l += _length[i];
        }
    }
    str[total_length] = '\0';

    /* The video player's shader samples an Android external (SurfaceTexture)
     * texture. vitaGL has no GL_OES_EGL_image_external, so the compile failed
     * and Cocos then crashed in glGetUniformLocation on the broken program when
     * Story started the intro video. Turn it into a plain sampler2D shader
     * (same-length edits in place); the loader's MediaPlayerBridge reports the
     * video as finished, so nothing is ever sampled from it. */
    {
        static const char ext[] = "#extension GL_OES_EGL_image_external";
        char *p;
        while ((p = strstr(str, ext)) != NULL) {
            while (*p && *p != '\n')
                *p++ = ' ';
        }
        while ((p = strstr(str, "samplerExternalOES")) != NULL)
            memcpy(p, "sampler2D         ", 18);
    }

    record_shader_source(shader, str);
    gltrace_shader(shader, str);
    char *over = gltrace_shader_override(shader);
    if (over) {
        free(str);
        str = over;
        total_length = strlen(str);
    }
    load_shader(shader, str, total_length);

    free(str);
}

/* --- GL_UNPACK_ALIGNMENT ----------------------------------------------------
 * vitaGL's glPixelStorei() only accepts GL_UNPACK_ROW_LENGTH and raises
 * GL_INVALID_ENUM for GL_UNPACK_ALIGNMENT. Cocos2d-x 3.17 sets the alignment
 * before every upload and Texture2D::initWithMipmaps() then sees that error via
 * glGetError() and discards the texture -> every texture failed -> black screen.
 * The loader keeps the alignment itself (GL default 4) and, because vitaGL always
 * reads rows tightly packed, repacks uploads whose rows really are padded. */
static GLint g_unpack_alignment = 4;

static int gl_bytes_per_pixel(GLenum format, GLenum type) {
    switch (type) {
    case GL_UNSIGNED_SHORT_5_6_5:
    case GL_UNSIGNED_SHORT_4_4_4_4:
    case GL_UNSIGNED_SHORT_5_5_5_1:
        return 2;
    case GL_UNSIGNED_BYTE:
        switch (format) {
        case GL_RGBA: return 4;
        case GL_RGB: return 3;
        case GL_LUMINANCE_ALPHA: return 2;
        case GL_ALPHA:
        case GL_LUMINANCE: return 1;
        }
    }
    return 0; /* unknown: pass through untouched */
}

/* Returns a tightly packed copy (caller frees) if the source rows are padded
 * for the current GL_UNPACK_ALIGNMENT, else NULL (use the data as is). */
static void *unpack_tight(GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    int bpp = gl_bytes_per_pixel(format, type);
    if (!data || bpp == 0 || w <= 0 || h <= 0 || g_unpack_alignment <= 1)
        return NULL;
    size_t row = (size_t) w * bpp;
    size_t a = (size_t) g_unpack_alignment;
    size_t stride = (row + a - 1) / a * a;
    if (stride == row)
        return NULL;
    uint8_t *out = malloc(row * h);
    if (!out)
        return NULL;
    for (GLsizei y = 0; y < h; y++)
        memcpy(out + y * row, (const uint8_t *) data + y * stride, row);
    return out;
}

void glTexImage2D_soloader(GLenum target, GLint level, GLint internalFormat,
                           GLsizei width, GLsizei height, GLint border,
                           GLenum format, GLenum type, const GLvoid *data) {
    if (width > MAX_TEXTURE_SIZE_LOG || height > MAX_TEXTURE_SIZE_LOG) {
        /* Report each distinct oversized dimension once to keep the log short. */
        static struct { GLsizei w, h; } seen[16];
        static int seen_count = 0;
        int duplicate = 0;
        for (int i = 0; i < seen_count; i++) {
            if (seen[i].w == width && seen[i].h == height) {
                duplicate = 1;
                break;
            }
        }
        if (!duplicate) {
            if (seen_count < 16) {
                seen[seen_count].w = width;
                seen[seen_count].h = height;
                seen_count++;
            }
            l_warn("oversized texture: glTexImage2D %dx%d exceeds %dx%d limit "
                   "(level=%d internalfmt=0x%x format=0x%x type=0x%x)",
                   (int) width, (int) height, MAX_TEXTURE_SIZE_LOG,
                   MAX_TEXTURE_SIZE_LOG, (int) level, (unsigned) internalFormat,
                   (unsigned) format, (unsigned) type);
        }
    }
    void *packed = unpack_tight(width, height, format, type, data);
    gltrace_pre("glTexImage2D");
    glTexImage2D(target, level, internalFormat, width, height, border,
                 format, type, packed ? packed : data);
    gltrace_post("glTexImage2D", "level=%d ifmt=0x%x %dx%d border=%d fmt=0x%x type=0x%x data=%p",
                 (int) level, (unsigned) internalFormat, (int) width, (int) height,
                 (int) border, (unsigned) format, (unsigned) type, data);
    free(packed);
}

/* --- GL error tracer for the texture path ---------------------------------
 * Cocos2d-x reports "OpenGL error 0x0500 in CCTexture2D.cpp initWithMipmaps"
 * without saying which call or value vitaGL rejected. Each wrapper below checks
 * glGetError() before (a stale error from an earlier call) and after the call,
 * and logs the call with its arguments. Capped at GLTRACE_MAX lines. */
#define GLTRACE_MAX 80
static int gltrace_lines = 0;

void gltrace_pre(const char *fn) {
    GLenum e = glGetError();
    if (e != GL_NO_ERROR && gltrace_lines < GLTRACE_MAX) {
        gltrace_lines++;
        l_warn("gltrace: stale GL error 0x%x pending before %s (from an untraced call)", (unsigned) e, fn);
    }
}

void gltrace_post(const char *fn, const char *fmt, ...) {
    GLenum e = glGetError();
    if (e == GL_NO_ERROR || gltrace_lines >= GLTRACE_MAX)
        return;
    gltrace_lines++;
    char args[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(args, sizeof(args), fmt, ap);
    va_end(ap);
    l_error("gltrace: %s(%s) -> GL error 0x%x", fn, args, (unsigned) e);
}

void glTexParameteri_soloader(GLenum target, GLenum pname, GLint param) {
    gltrace_pre("glTexParameteri");
    glTexParameteri(target, pname, param);
    gltrace_post("glTexParameteri", "target=0x%x pname=0x%x param=0x%x", (unsigned) target, (unsigned) pname, (unsigned) param);
}

void glPixelStorei_soloader(GLenum pname, GLint param) {
    if (pname == GL_UNPACK_ALIGNMENT || pname == GL_PACK_ALIGNMENT) {
        if (param == 1 || param == 2 || param == 4 || param == 8) {
            if (pname == GL_UNPACK_ALIGNMENT)
                g_unpack_alignment = param;
        } else {
            l_warn("glPixelStorei: invalid alignment %d ignored", (int) param);
        }
        return; /* handled here; vitaGL would raise GL_INVALID_ENUM */
    }
    gltrace_pre("glPixelStorei");
    glPixelStorei(pname, param);
    gltrace_post("glPixelStorei", "pname=0x%x param=%d", (unsigned) pname, (int) param);
}

void glTexSubImage2D_soloader(GLenum target, GLint level, GLint xoff, GLint yoff, GLsizei w, GLsizei h,
                              GLenum format, GLenum type, const GLvoid *data) {
    void *packed = unpack_tight(w, h, format, type, data);
    gltrace_pre("glTexSubImage2D");
    glTexSubImage2D(target, level, xoff, yoff, w, h, format, type, packed ? packed : data);
    free(packed);
    gltrace_post("glTexSubImage2D", "level=%d %d,%d %dx%d fmt=0x%x type=0x%x", (int) level, (int) xoff, (int) yoff,
                 (int) w, (int) h, (unsigned) format, (unsigned) type);
}

void glCompressedTexImage2D_soloader(GLenum target, GLint level, GLenum ifmt, GLsizei w, GLsizei h,
                                     GLint border, GLsizei size, const GLvoid *data) {
    gltrace_pre("glCompressedTexImage2D");
    glCompressedTexImage2D(target, level, ifmt, w, h, border, size, data);
    gltrace_post("glCompressedTexImage2D", "level=%d ifmt=0x%x %dx%d size=%d", (int) level, (unsigned) ifmt,
                 (int) w, (int) h, (int) size);
}

void glGenerateMipmap_soloader(GLenum target) {
    gltrace_pre("glGenerateMipmap");
    glGenerateMipmap(target);
    gltrace_post("glGenerateMipmap", "target=0x%x", (unsigned) target);
}

void glCompileShader_soloader(GLuint shader) {
#ifdef DEBUG_OPENGL
    sceClibPrintf("[gl_dbg] glCompileShader<%p>(shader: %i)\n", __builtin_return_address(0), shader);
#endif

#ifndef USE_GXP_SHADERS
    if (!skip_next_compile) {
        glCompileShader(shader);
        GLint compiled = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (!compiled) {
            char info[1024];
            GLsizei info_len = 0;
            info[0] = '\0';
            glGetShaderInfoLog(shader, (GLsizei) sizeof(info) - 1, &info_len, info);
            if (info_len < 0 || info_len >= (GLsizei) sizeof(info))
                info_len = (GLsizei) sizeof(info) - 1;
            info[info_len] = '\0';
            l_error("shader %u compile failed: %s", (unsigned) shader,
                    info_len > 0 ? info : "(no info log)");
            const char *src = get_shader_source(shader);
            if (src)
                l_error("shader %u source:\n%s", (unsigned) shader, src);
        }
#ifdef DUMP_COMPILED_SHADERS
        void *bin = vglMalloc(32 * 1024);
        GLsizei len;
        vglGetShaderBinary(shader, 32 * 1024, &len, bin);
        file_save(next_shader_fname, bin, len);
        vglFree(bin);
#endif
    }
    skip_next_compile = GL_FALSE;
#endif
}

#if defined(USE_GLSL_SHADERS) && defined(DUMP_COMPILED_SHADERS)
void load_shader(GLuint shader, const char * string, size_t length) {
    char* sha_name = str_sha1sum(string, length);

    char gxp_path[256];
    snprintf(gxp_path, sizeof(gxp_path), DATA_PATH"gxp/%s.gxp", sha_name);

    if (file_exists(gxp_path)) {
        uint8_t *buffer;
        size_t size;

        file_load(gxp_path, &buffer, &size);

        glShaderBinary(1, &shader, 0, buffer, (int32_t) size);

        free(buffer);
        skip_next_compile = GL_TRUE;
    } else {
        glShaderSource(shader, 1, &string, &length);
        strcpy(next_shader_fname, gxp_path);
    }

    free(sha_name);
}
#elif defined(USE_GLSL_SHADERS)
void load_shader(GLuint shader, const char * string, size_t length) {
    GLint len = (GLint) length;
    glShaderSource(shader, 1, &string, &len);
}
#elif defined(USE_CG_SHADERS) && defined(DUMP_COMPILED_SHADERS)
void load_shader(GLuint shader, const char * string, size_t length) {
    char* sha_name = str_sha1sum(string, length);

    char gxp_path[256];
    char cg_path[256];
    snprintf(gxp_path, sizeof(gxp_path), DATA_PATH"gxp/%s.gxp", sha_name);
    snprintf(cg_path, sizeof(cg_path), DATA_PATH"cg/%s.cg", sha_name);

    if (file_exists(gxp_path)) {
        uint8_t *buffer;
        size_t size;

        file_load(gxp_path, &buffer, &size);

        glShaderBinary(1, &shader, 0, buffer, (int32_t) size);

        free(buffer);
        skip_next_compile = GL_TRUE;
    } else if (file_exists(cg_path)) {
        char *buffer;
        size_t size;

        file_load(cg_path, (uint8_t **) &buffer, &size);

        glShaderSource(shader, 1, &string, &size);
        strcpy(next_shader_fname, gxp_path);

        free(buffer);
        skip_next_compile = GL_FALSE;
    } else {
        l_warn("Encountered an untranslated shader %s, saving GLSL "
               "and using a dummy shader.", sha_name);

        char glsl_path[256];
        snprintf(glsl_path, sizeof(glsl_path), DATA_PATH"glsl/%s.glsl", sha_name);
        file_mkpath(glsl_path, 0777);
        file_save(glsl_path, (const uint8_t *) string, length);

        if (strstr(string, "gl_FragColor")) {
            const char *dummy_shader = "float4 main() { return float4(1.0,1.0,1.0,1.0); }";
            int32_t dummy_shader_len = (int32_t) strlen(dummy_shader);
            glShaderSource(shader, 1, &dummy_shader, &dummy_shader_len);
        } else {
            const char *dummy_shader = "void main(float4 out gl_Position : POSITION ) { gl_Position = float4(1.0,1.0,1.0,1.0); }";
            int32_t dummy_shader_len = (int32_t) strlen(dummy_shader);
            glShaderSource(shader, 1, &dummy_shader, &dummy_shader_len);
        }

        skip_next_compile = GL_FALSE;
    }

    free(sha_name);
}
#elif defined(USE_CG_SHADERS) || defined(USE_GXP_SHADERS)
void load_shader(GLuint shader, const char * string, size_t length) {
    char* sha_name = str_sha1sum(string, length);

    char path[256];
#ifdef USE_CG_SHADERS
    snprintf(path, sizeof(path), DATA_PATH"cg/%s.cg", sha_name);
#else
    snprintf(path, sizeof(path), DATA_PATH"gxp/%s.gxp", sha_name);
#endif

    if (file_exists(path)) {
#ifdef USE_CG_SHADERS
        char *buffer;
        size_t size;

        file_load(path, (uint8_t **) &buffer, &size);

        glShaderSource(shader, 1, &string, &size);

        free(buffer);
#else
        uint8_t *buffer;
        size_t size;

        file_load(path, &buffer, &size);

        glShaderBinary(1, &shader, 0, buffer, (int32_t) size);

        free(buffer);
#endif
    } else {
        l_warn("Encountered an untranslated shader %s, saving GLSL "
               "and using a dummy shader.", sha_name);

        char glsl_path[256];
        snprintf(glsl_path, sizeof(glsl_path), DATA_PATH"glsl/%s.glsl", sha_name);
        file_mkpath(glsl_path, 0777);
        file_save(glsl_path, (const uint8_t *) string, length);

        if (strstr(string, "gl_FragColor")) {
            const char *dummy_shader = "float4 main() { return float4(1.0,1.0,1.0,1.0); }";
            int32_t dummy_shader_len = (int32_t) strlen(dummy_shader);
            glShaderSource(shader, 1, &dummy_shader, &dummy_shader_len);
        } else {
            const char *dummy_shader = "void main(float4 out gl_Position : POSITION ) { gl_Position = float4(1.0,1.0,1.0,1.0); }";
            int32_t dummy_shader_len = (int32_t) strlen(dummy_shader);
            glShaderSource(shader, 1, &dummy_shader, &dummy_shader_len);
        }
    }

    free(sha_name);
}
#else
#error "Define one of (USE_GLSL_SHADERS, USE_CG_SHADERS, USE_GXP_SHADERS)"
#endif

/* vitaGL's uniform locations are raw pointers. Unity sizes a table by the
 * largest sampler location, so it gets small per-program numbers instead. */
#define MAX_PROGS 1025
static struct { GLint *loc; int n; } g_locs[MAX_PROGS];

static void loc_reset(GLuint prog) {
    if (prog < MAX_PROGS) {
        free(g_locs[prog].loc);
        g_locs[prog].loc = NULL;
        g_locs[prog].n = 0;
    }
}
static GLint loc_virtual(GLuint prog, GLint real) {
    if (real == -1 || prog >= MAX_PROGS)
        return -1;
    for (int i = 0; i < g_locs[prog].n; i++)
        if (g_locs[prog].loc[i] == real)
            return i;
    GLint *l = realloc(g_locs[prog].loc, (g_locs[prog].n + 1) * sizeof(GLint));
    if (!l)
        return -1;
    g_locs[prog].loc = l;
    l[g_locs[prog].n] = real;
    return g_locs[prog].n++;
}
static GLint loc_real(GLint v) {
    return (v >= 0 && g_cur_prog < MAX_PROGS && v < g_locs[g_cur_prog].n) ? g_locs[g_cur_prog].loc[v] : -1;
}
#define UNI1(N, T) void glUniform1##N##_soloader(GLint l, T a) { l = loc_real(l); if (l != -1) glUniform1##N(l, a); }
#define UNI2(N, T) void glUniform2##N##_soloader(GLint l, T a, T b) { l = loc_real(l); if (l != -1) glUniform2##N(l, a, b); }
#define UNI3(N, T) void glUniform3##N##_soloader(GLint l, T a, T b, T c) { l = loc_real(l); if (l != -1) glUniform3##N(l, a, b, c); }
#define UNI4(N, T) void glUniform4##N##_soloader(GLint l, T a, T b, T c, T d) { l = loc_real(l); if (l != -1) glUniform4##N(l, a, b, c, d); }
#define UNIV(N, T) void glUniform##N##_soloader(GLint l, GLsizei n, const T *v) { l = loc_real(l); if (l != -1) glUniform##N(l, n, v); }
#define UNIM(N) void glUniformMatrix##N##_soloader(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { l = loc_real(l); if (l != -1) glUniformMatrix##N(l, n, t, v); }
UNI1(f, GLfloat) UNI2(f, GLfloat) UNI3(f, GLfloat) UNI4(f, GLfloat)
UNI1(i, GLint) UNI2(i, GLint) UNI3(i, GLint) UNI4(i, GLint)
UNIV(1fv, GLfloat) UNIV(2fv, GLfloat) UNIV(3fv, GLfloat) UNIV(4fv, GLfloat)
UNIV(1iv, GLint) UNIV(2iv, GLint) UNIV(3iv, GLint) UNIV(4iv, GLint)
UNIM(2fv) UNIM(3fv) UNIM(4fv)
void glDeleteProgram_soloader(GLuint prog) { loc_reset(prog); glDeleteProgram(prog); }

/* vitaGL dereferences the program's compiled shaders in glGetUniformLocation;
 * for a program whose link failed those are missing and it crashed (seen with
 * the video shader). GL says a failed program has no uniforms: return -1. */
GLint glGetUniformLocation_soloader(GLuint program, const GLchar *name) {
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        l_warn("glGetUniformLocation(%u, %s): program not linked, returning -1", program, name ? name : "(null)");
        return -1;
    }
    return loc_virtual(program, glGetUniformLocation(program, name));
}

/* Only what Unity 5.3's GLES2 path needs and vitaGL really implements. The
 * full vitaGL list advertises sampler objects, VAOs and more whose entry
 * points Unity then calls through NULL pointers. ATC goes by its ATI name. */
const GLubyte *glGetString_soloader(GLenum name) {
    if (name == GL_EXTENSIONS)
        return (const GLubyte *)
            "GL_ATI_texture_compression_atitc GL_AMD_compressed_ATC_texture "
            "GL_EXT_texture_compression_dxt1 GL_EXT_texture_compression_s3tc "
            "GL_OES_compressed_ETC1_RGB8_texture GL_OES_packed_depth_stencil "
            "GL_OES_depth24 GL_OES_rgb8_rgba8 GL_OES_texture_npot GL_OES_vertex_half_float ";
    return glGetString(name);
}

/* Program binaries stay off: vitaGL's serialised size is not reliable here and
 * its own on-disk shader cache already covers the job. Queries vitaGL rejects
 * leave the output untouched, so it is cleared first. */
void glGetProgramiv_soloader(GLuint prog, GLenum pname, GLint *v) {
    *v = 0;
    if (pname == 0x8741 /* GL_PROGRAM_BINARY_LENGTH */)
        return;
    glGetProgramiv(prog, pname, v);
}
void glGetShaderiv_soloader(GLuint shader, GLenum pname, GLint *v) {
    *v = 0;
    glGetShaderiv(shader, pname, v);
}
void glGetIntegerv_soloader(GLenum pname, GLint *v) {
    *v = 0;
    if (pname == 0x87FE /* GL_NUM_PROGRAM_BINARY_FORMATS */)
        return;
    glGetIntegerv(pname, v);
    GLenum e = glGetError();
    if (e)
        l_warn("glGetIntegerv(0x%x): GL error 0x%x, returning 0", (unsigned) pname, (unsigned) e);
}

unsigned eglSwapBuffers_soloader(void *dpy, void *surface) {
    (void) dpy; (void) surface;
    gl_swap();
    return 1;
}
