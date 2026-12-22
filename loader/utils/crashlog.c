/*
 * crashlog.c -- log the registers of a data/prefetch abort to log.txt.
 *
 * Uses kubridge's user exception handlers (also emulated by Vita3K, where a
 * bad guest read otherwise kills the emulator without saying where). The
 * handler writes PC/LR/registers/fault address and the offset inside the
 * loaded module straight to log.txt, unregisters itself and returns: on a
 * real Vita the instruction faults again and the normal psp2core crash dump
 * is still written.
 */

#include "utils/crashlog.h"
#include "utils/logger.h"
#include "config.h"

#include <kubridge/kubridge.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <so_util/so_util.h>
#include <string.h>
#include "reimpl/jit.h"

extern so_module so_mod_mono;
extern so_module so_mod_unity;

#ifdef NFH2_VITA3K
/* kubridge exception handlers are not available under Vita3K; crash logging
 * there is left to the normal emulator backtrace. */
void crashlog_install(void) {
    l_warn("crashlog: disabled in the Vita3K build (no kubridge exception handlers)");
}
#else
static char g_buf[3072];

static void where(char *out, size_t n, uint32_t addr) {
    const so_module *mods[2] = {&so_mod_mono, &so_mod_unity};
    const char *names[2] = {"libmono.so", "libunity.so"};
    for (int i = 0; i < 2; i++) {
        uintptr_t base = mods[i]->load_addr;
        uintptr_t end = mods[i]->text_base + mods[i]->text_size;
        if (base && addr >= base && addr < end) {
            sceClibSnprintf(out, n, "%s+0x%x", names[i], (unsigned) (addr - base));
            return;
        }
    }
    if (jit_pool_contains((const void *) (uintptr_t) addr)) {
        sceClibSnprintf(out, n, "C# code 0x%x", (unsigned) addr);
        return;
    }
    if (addr >= 0x81000000u && addr < 0x81400000u) {
        sceClibSnprintf(out, n, "eboot+0x%x", (unsigned) (addr - 0x81000000u));
        return;
    }
    sceClibSnprintf(out, n, "?");
}

static void crash_handler(KuKernelExceptionContext *c) {
    char pcw[48], lrw[48];
    where(pcw, sizeof(pcw), c->pc);
    where(lrw, sizeof(lrw), c->lr);
    SceKernelThreadInfo ti;
    memset(&ti, 0, sizeof(ti));
    ti.size = sizeof(ti);
    const char *tname = "?";
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) >= 0)
        tname = ti.name;
    int n = sceClibSnprintf(g_buf, sizeof(g_buf),
        "[fatal] CRASH %s in thread \"%s\": PC=0x%08x (%s) LR=0x%08x (%s) FAR=0x%08x FSR=0x%08x\n"
        "[fatal]   r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x r5=%08x r6=%08x r7=%08x\n"
        "[fatal]   r8=%08x r9=%08x r10=%08x r11=%08x r12=%08x sp=%08x cpsr=%08x\n",
        c->exceptionType == KU_KERNEL_EXCEPTION_TYPE_DATA_ABORT ? "data abort" : "prefetch abort",
        tname, (unsigned) c->pc, pcw, (unsigned) c->lr, lrw, (unsigned) c->FAR, (unsigned) c->FSR,
        c->r0, c->r1, c->r2, c->r3, c->r4, c->r5, c->r6, c->r7,
        c->r8, c->r9, c->r10, c->r11, c->r12, c->sp, c->SPSR);
    /* Stack words that look like code addresses (the game's code is ARM, so
     * they are even). Stay inside this thread's stack. */
    uintptr_t top = (uintptr_t) ti.stack + ti.stackSize;
    const uint32_t *sp = (const uint32_t *) c->sp;
    int found = 0;
    for (int i = 0; i < 512 && found < 20 && (uintptr_t) (sp + i + 1) <= top && n < (int) sizeof(g_buf) - 80; i++) {
        char w[48];
        where(w, sizeof(w), sp[i]);
        if (w[0] != '?') {
            n += sceClibSnprintf(g_buf + n, sizeof(g_buf) - n, "[fatal]   stack[%d]=0x%08x (%s)\n", i, (unsigned) sp[i], w);
            found++;
        }
    }
    SceUID fd = sceIoOpen(LOG_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, g_buf, n);
        sceIoClose(fd);
    }
    sceClibPrintf("%s", g_buf);
    /* Let the fault happen again without us: normal crash handling/dump. */
    kuKernelReleaseExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_DATA_ABORT);
    kuKernelReleaseExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_PREFETCH_ABORT);
}

void crashlog_install(void) {
    int a = kuKernelRegisterExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_DATA_ABORT, crash_handler, NULL, NULL);
    int b = kuKernelRegisterExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_PREFETCH_ABORT, crash_handler, NULL, NULL);
    l_info("crashlog: exception handlers registered (data=0x%x prefetch=0x%x)", (unsigned) a, (unsigned) b);
}
#endif
