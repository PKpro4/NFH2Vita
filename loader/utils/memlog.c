/*
 * memlog.c -- log free memory and newlib heap figures at named stages.
 *
 * Gate 1 asks for free memory at every stage so the real numbers on hardware
 * can guide the Phase 3+ heap decisions (JIT pool, GC heap, newlib heap).
 * sceKernelGetFreeMemorySize reports the kernel's current free block bytes
 * per memory class; mallinfo reports this process's newlib heap usage.
 */

#include "utils/memlog.h"
#include "utils/logger.h"

#include <psp2/kernel/sysmem.h>
#include <malloc.h>
#include <stddef.h>

void memlog(const char *stage) {
    SceKernelFreeMemorySizeInfo fi = { .size = sizeof(fi) };
    int r = sceKernelGetFreeMemorySize(&fi);
    struct mallinfo mi = mallinfo();
    if (r >= 0) {
        l_info("mem[%s]: free_user=%uKB free_cdram=%uKB free_phycont=%uKB | newlib arena=%uKB used=%uKB free=%uKB",
               stage,
               (unsigned) (fi.size_user / 1024),
               (unsigned) (fi.size_cdram / 1024),
               (unsigned) (fi.size_phycont / 1024),
               (unsigned) (mi.arena / 1024),
               (unsigned) (mi.uordblks / 1024),
               (unsigned) (mi.fordblks / 1024));
    } else {
        l_warn("mem[%s]: sceKernelGetFreeMemorySize failed 0x%08x | newlib arena=%uKB used=%uKB free=%uKB",
               stage, (unsigned) r,
               (unsigned) (mi.arena / 1024),
               (unsigned) (mi.uordblks / 1024),
               (unsigned) (mi.fordblks / 1024));
    }
}
