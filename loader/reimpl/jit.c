/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * JIT code pool for Mono (see jit.h).
 */
#include "reimpl/jit.h"
#include "config.h"
#include "utils/logger.h"

#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#ifndef NFH2_VITA3K
#include <kubridge/kubridge.h>
#endif

#define JIT_ALIGN 4096u
#define JIT_POOL_ADDR 0x9e000000u /* after libunity (0x9c000000 + 17 MB) */

static uintptr_t g_pool_base;
static size_t g_pool_size;
static size_t g_pool_used;
static int g_pool_inited;
#ifndef NFH2_VITA3K
static SceUID g_pool_block = -1;
#endif

#ifdef NFH2_VITA3K
static SceUID g_vm_uid;
void jit_sync(void *p, size_t n) { sceKernelSyncVMDomain(g_vm_uid, p, n); }
#endif

int jit_pool_init(size_t size) {
    if (g_pool_inited)
        return 0;

    size = (size + 0xfffu) & ~(size_t) 0xfffu;
    if (size == 0)
        return -1;

    uintptr_t base = 0;
#ifdef NFH2_VITA3K
    /* Vita3K: code must be in a VM block, because only there does
     * sceKernelSyncVMDomain drop the emulator's translated code. 16 MB max. */
    if (size > 16 * 1024 * 1024)
        size = 16 * 1024 * 1024;
    g_vm_uid = sceKernelAllocMemBlockForVM("nfh2_jit", size);
    void *vm = NULL;
    if (g_vm_uid < 0 || sceKernelGetMemBlockBase(g_vm_uid, &vm) < 0) {
        l_error("[P3] jit pool: sceKernelAllocMemBlockForVM 0x%x", g_vm_uid);
        return -1;
    }
    base = (uintptr_t) vm;
#else
    /* kubridge always reads the options: NULL gives 0x80022005 on hardware.
     * First at a fixed address, as so_util does; then anywhere. */
    SceKernelAllocMemBlockKernelOpt opt;
    memset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.attr = 0x1;
    opt.field_C = JIT_POOL_ADDR;
    SceUID uid = kuKernelAllocMemBlock("nfh2_jit", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                                       (SceSize) size, &opt);
    if (uid < 0) {
        l_warn("[P3] jit pool: fixed address refused (0x%08x), trying any", (unsigned) uid);
        opt.attr = 0;
        opt.field_C = 0;
        uid = kuKernelAllocMemBlock("nfh2_jit", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (SceSize) size, &opt);
    }
    if (uid < 0)
        uid = sceKernelAllocMemBlock("nfh2_jit", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (SceSize) size, NULL);
    if (uid < 0) {
        l_error("[P3] jit pool: kuKernelAllocMemBlock(%u) failed: 0x%08x",
                (unsigned) size, (unsigned) uid);
        return -1;
    }
    void *ptr = NULL;
    if (sceKernelGetMemBlockBase(uid, &ptr) < 0 || !ptr) {
        l_error("[P3] jit pool: sceKernelGetMemBlockBase failed");
        sceKernelFreeMemBlock(uid);
        return -1;
    }
    int prot = kuKernelMemProtect(ptr, (SceSize) size,
                                  KU_KERNEL_PROT_READ | KU_KERNEL_PROT_WRITE |
                                      KU_KERNEL_PROT_EXEC);
    if (prot < 0) {
        l_error("[P3] jit pool: kuKernelMemProtect(RWX) failed: 0x%08x",
                (unsigned) prot);
        sceKernelFreeMemBlock(uid);
        return -1;
    }
    g_pool_block = uid;
    base = (uintptr_t) ptr;
#endif

    g_pool_base = base;
    g_pool_size = size;
    g_pool_used = 0;
    g_pool_inited = 1;
    l_success("[P3] jit pool ready: base=0x%08x size=%u MB (RWX)",
              (unsigned) base, (unsigned) (size / (1024 * 1024)));
    return 0;
}

void *jit_pool_alloc(size_t size) {
    if (!g_pool_inited || size == 0)
        return NULL;

    size_t aligned = (size + (JIT_ALIGN - 1)) & ~(size_t) (JIT_ALIGN - 1);
    if (aligned < size || g_pool_used > g_pool_size ||
        aligned > g_pool_size - g_pool_used) {
        l_error("[P3] jit pool exhausted: request %u used %u/%u",
                (unsigned) size, (unsigned) g_pool_used, (unsigned) g_pool_size);
        return NULL;
    }

    void *p = (void *) (g_pool_base + g_pool_used);
    g_pool_used += aligned;
    return p;
}

int jit_pool_contains(const void *ptr) {
    uintptr_t a = (uintptr_t) ptr;
    return g_pool_inited && a >= g_pool_base && a < g_pool_base + g_pool_size;
}

size_t jit_pool_used(void) { return g_pool_used; }
size_t jit_pool_size(void) { return g_pool_size; }
