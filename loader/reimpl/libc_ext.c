/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * printf family (this newlib prints "%zu" literally and does not consume the
 * argument, which shifts every later one) and allocator failure reporting.
 */
#include "reimpl/libc_ext.h"
#include "utils/logger.h"
#include "so_loader.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>

#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Returns fmt itself, or a copy without the z, j, t and hh modifiers. On this
 * ABI size_t and ptrdiff_t are 32 bit; char arguments are promoted anyway. */
static const char *fix(const char *fmt, char *buf, size_t n) {
    if (!fmt || (!strstr(fmt, "%") || strlen(fmt) >= n))
        return fmt;
    char *w = buf;
    int changed = 0;
    for (const char *p = fmt; *p;) {
        if (*p != '%') { *w++ = *p++; continue; }
        *w++ = *p++;
        while (*p && strchr("-+ #0123456789.*", *p)) *w++ = *p++;
        if ((*p == 'z' || *p == 't') && p[1] && strchr("diuxX", p[1])) { p++; changed = 1; }
        else if (p[0] == 'h' && p[1] == 'h') { p += 2; changed = 1; }
        if (*p) *w++ = *p++;
    }
    *w = 0;
    return changed ? buf : fmt;
}
#define FIX char _fb[2048]; fmt = fix(fmt, _fb, sizeof(_fb))

int vsnprintf_soloader(char *s, size_t n, const char *fmt, va_list ap) { FIX; return vsnprintf(s, n, fmt, ap); }
int vsprintf_soloader(char *s, const char *fmt, va_list ap) { FIX; return vsprintf(s, fmt, ap); }
int vasprintf_soloader(char **s, const char *fmt, va_list ap) { FIX; return vasprintf(s, fmt, ap); }
int snprintf_soloader(char *s, size_t n, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf_soloader(s, n, fmt, ap);
    va_end(ap);
    return r;
}
int sprintf_soloader(char *s, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsprintf_soloader(s, fmt, ap);
    va_end(ap);
    return r;
}

/* Return addresses found on the stack, as offsets into the game libraries. */
void log_stack_trace(void) {
    uint32_t mark;
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return;
    uint32_t *top = (uint32_t *) ((uintptr_t) info.stack + info.stackSize);
    int n = 0;
    for (uint32_t *p = &mark; p < top && n < 40; p++) {
        so_module *m[2] = { &so_mod_unity, &so_mod_mono };
        for (int i = 0; i < 2; i++) {
            uint32_t off = *p - m[i]->text_base;
            if ((*p & 3) || off < 4 || off >= m[i]->text_size) continue;
            uint32_t ins = *(uint32_t *) (*p - 4);
            if ((ins & 0x0f000000) != 0x0b000000 && (ins & 0x0ffffff0) != 0x012fff30) continue;
            l_info("  stack: %s+0x%x", i ? "libmono" : "libunity", (unsigned) off);
            n++;
        }
    }
}

static void *failed(const char *fn, size_t size) {
    struct mallinfo m = mallinfo();
    l_error("%s(%u) failed, caller %p: heap arena %u KB, in use %u KB", fn, (unsigned) size,
            __builtin_return_address(0), (unsigned) m.arena / 1024, (unsigned) m.uordblks / 1024);
    log_stack_trace();
    return NULL;
}
void *malloc_soloader(size_t n) { void *p = malloc(n); return p ? p : failed("malloc", n); }
void *calloc_soloader(size_t a, size_t b) { void *p = calloc(a, b); return p ? p : failed("calloc", a * b); }
void *realloc_soloader(void *o, size_t n) { void *p = realloc(o, n); return (p || !n) ? p : failed("realloc", n); }
void *memalign_soloader(size_t a, size_t n) { void *p = memalign(a, n); return p ? p : failed("memalign", n); }
