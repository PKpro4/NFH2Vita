/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Emulator build only: logs every GL call (arguments, GL errors) of the frames
 * named in ux0:data/nfh2/gltrace.txt ("FIRST COUNT") and saves shader sources
 * to ux0:data/nfh2/glsl/. Does nothing when that file is missing.
 */
#ifdef NFH2_VITA3K
#include "utils/gltrace.h"
#include "utils/logger.h"
#include "config.h"

#include <psp2/io/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

#define MAX_THUNKS 256
#define THUNK_SIZE 32

static const char *g_name[MAX_THUNKS];
static uintptr_t g_real[MAX_THUNKS];
static int g_n, g_first = -1, g_count, g_on, g_test;

void gltrace_before_swap(void);
/* TEST = 3: at GL call number COUNT, hold the magenta clear (bisection aid). */
static void hold(const char *name) {
    static int calls;
    if (++calls != g_count) return;
    l_info("gl: hold before call %d (%s)", calls, name);
    g_test = 1;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (int i = 0; i < 900; i++) {
        gltrace_before_swap();
        vglSwapBuffers(GL_FALSE);
    }
}

__attribute__((used)) uintptr_t gltrace_call(int i, const uint32_t *r) {
    if (g_test == 3) hold(g_name[i]);
    if (g_on || (g_first >= 0 && !strncmp(g_name[i], "glCompressedTex", 15))) {
        GLenum e = glGetError();
        if (e) l_info("gl:    ^ GL error 0x%x", (unsigned) e);
        l_info("gl: %s(%x, %x, %x, %x | %x, %x, %x, %x, %x)", g_name[i], (unsigned) r[0], (unsigned) r[1], (unsigned) r[2],
               (unsigned) r[3], (unsigned) r[6], (unsigned) r[7], (unsigned) r[8], (unsigned) r[9], (unsigned) r[10]);
        if (!strncmp(g_name[i], "glUniform", 9) && strstr(g_name[i], "fv")) {
            const float *f = (const float *) (!strncmp(g_name[i], "glUniformMatrix", 15) ? r[3] : r[2]);
            int n = strstr(g_name[i], "4fv") ? (strstr(g_name[i], "Matrix") ? 16 : 4) : 1;
            for (int k = 0; k + 3 < n; k += 4)
                l_info("gl:      %.4f %.4f %.4f %.4f", (double) f[k], (double) f[k + 1], (double) f[k + 2], (double) f[k + 3]);
        }
    }
    return g_real[i];
}

__asm__(
    ".arm\n.balign 32\n.global gltrace_thunks\n.type gltrace_thunks, %function\ngltrace_thunks:\n"
    ".set i, 0\n.rept 256\n"
    "push {r0-r3, ip, lr}\nmov r0, #i\nmov r1, sp\nbl gltrace_call\n"
    "str r0, [sp, #16]\npop {r0-r3, ip, lr}\nbx ip\nnop\n.set i, i + 1\n.endr\n");
extern char gltrace_thunks[];

uintptr_t gltrace_wrap(const char *name, uintptr_t fn) {
    if (g_first == -1) {
        g_first = -2;
        FILE *f = fopen(DATA_PATH "gltrace.txt", "r");
        if (f) {
            if (fscanf(f, "%d %d %d", &g_first, &g_count, &g_test) < 2) g_first = -2;
            fclose(f);
        }
        g_on = g_first == 0;
    }
    if (g_first < 0 || strncmp(name, "gl", 2) || g_n >= MAX_THUNKS || !strcmp(name, "glGetError"))
        return fn;
    g_name[g_n] = name;
    g_real[g_n] = fn;
    return (uintptr_t) gltrace_thunks + THUNK_SIZE * g_n++;
}

/* TEST = 1: magenta clear before each swap; does anything reach the screen? */
void gltrace_before_swap(void) {
    if (g_test != 1) return;
    glDisable(GL_SCISSOR_TEST);
    glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

/* TEST = 2: only that clear, right after vitaGL starts, for ten seconds. */
void gltrace_init_test(void) {
    gltrace_wrap("", 0);
    if (g_test != 2) return;
    g_test = 1;
    l_info("gl: clear test");
    for (int i = 0; i < 600; i++) {
        gltrace_before_swap();
        vglSwapBuffers(GL_FALSE);
    }
    g_test = 0;
}

void gltrace_frame(unsigned frame) {
    g_on = g_first >= 0 && frame >= (unsigned) g_first && frame < (unsigned) (g_first + g_count);
    if (g_on) l_info("gl: ===== frame %u =====", frame);
}

void gltrace_shader(unsigned id, const char *src) {
    if (g_first < 0) return;
    char p[128];
    sceIoMkdir(DATA_PATH "glsl", 0777);
    snprintf(p, sizeof(p), DATA_PATH "glsl/%u.glsl", id);
    FILE *f = fopen(p, "w");
    if (f) { fputs(src, f); fclose(f); }
}

/* Experiments: glsl_override/<id>.glsl replaces shader <id>. */
char *gltrace_shader_override(unsigned id) {
    if (g_first < 0) return NULL;
    char p[128];
    snprintf(p, sizeof(p), DATA_PATH "glsl_override/%u.glsl", id);
    FILE *f = fopen(p, "r");
    if (!f) return NULL;
    char *b = calloc(1, 16384);
    fread(b, 1, 16383, f);
    fclose(f);
    l_warn("gl: shader %u replaced from %s", id, p);
    return b;
}
#endif
