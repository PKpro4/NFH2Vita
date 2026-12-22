/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Phase 2: load libmono.so and libunity.so at fixed addresses, resolve every
 * import, patch the Android cacheflush path (P1) and run init arrays.
 */
#include "so_loader.h"
#include "config.h"
#include "utils/logger.h"
#include "utils/memlog.h"
#include "utils/utils.h"

#include <psp2/kernel/clib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <elf.h>

#include <kubridge/kubridge.h>

so_module so_mod_mono;
so_module so_mod_unity;

/* Defined in imports.c; resolves a module's undefined symbols against
 * libmono exports (for libunity) and then the dynlib table. */
extern void resolve_imports(so_module *mod);

/*
 * P1: mono_arch_flush_icache in this libmono build is the PLATFORM_ANDROID
 * branch (`svc #0` with r7=0xf0002) at libmono+0x10dcf4. The SVC itself is
 * not patchable safely (no saved LR); instead the function entry at
 * libmono+0x10dcb0 is hooked with so_util's ARM entry hook. The replacement
 * has the exact two-argument ABI (r0=code, r1=size).
 */
void nfh2_flush_icache(void *code, unsigned int size) {
#ifdef NFH2_VITA3K
    extern void jit_sync(void *p, size_t n);
    jit_sync(code, size);
#else
    kuKernelFlushCaches(code, size);
#endif
}

static int check_arm_elf(const char *path, char *errbuf, size_t errlen) {
    Elf32_Ehdr eh;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(errbuf, errlen, "Cannot open %s", path);
        return -1;
    }
    size_t n = fread(&eh, 1, sizeof(eh), f);
    fclose(f);
    if (n != sizeof(eh) || memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0) {
        snprintf(errbuf, errlen, "%s is not an ELF file", path);
        return -1;
    }
    if (eh.e_ident[EI_CLASS] != ELFCLASS32 || eh.e_ident[EI_DATA] != ELFDATA2LSB ||
        eh.e_ident[EI_VERSION] != EV_CURRENT || eh.e_machine != EM_ARM ||
        eh.e_type != ET_DYN) {
        snprintf(errbuf, errlen,
                 "%s is not a 32-bit little-endian ARM shared object", path);
        return -1;
    }
    if (sizeof(Elf32_Ehdr) != 52) {
        snprintf(errbuf, errlen, "internal error: unexpected Elf32_Ehdr size");
        return -1;
    }
    return 0;
}

int so_loader_check_files(char *errbuf, size_t errlen) {
    const char *required[] = {
        MONO_SO_PATH,
        UNITY_SO_PATH,
        BASE_APK_PATH,
        OBB_PATH,
    };
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); i++) {
        if (!file_exists(required[i])) {
            snprintf(errbuf, errlen,
                     "Missing file:\n%s\n\nCopy the game files to ux0:data/nfh2/:\n"
                     " libmono.so, libunity.so,\n base.apk, main.14.*.obb",
                     required[i]);
            return -1;
        }
    }
    return 0;
}

int so_loader_check_elf(const char *path, char *errbuf, size_t errlen) {
    int r = check_arm_elf(path, errbuf, errlen);
    if (r == 0)
        l_info("ELF check: %s ok", path);
    return r;
}

static int patch_flush_icache(void) {
    /* Verify the known byte pattern before touching the SVC. libmono is
     * unmodified from APK 3.2.5; any other version is refused loudly. */
    const uintptr_t svc_addr = so_mod_mono.load_addr + 0x10dcf4u;
    const uint32_t svc_word = *(volatile uint32_t *) svc_addr;
    if (svc_word != 0xef000000u) {
        l_error("jit: cacheflush patch refused at libmono+0x10dcf4: "
                "expected 0xef000000, got 0x%08x (different APK version?)",
                (unsigned) svc_word);
        return -1;
    }

    /* Also check the ARM function prologue at 0x10dcb0 (push {r4,r7,fp}). */
    const uint32_t prologue = *(volatile uint32_t *) (so_mod_mono.load_addr + 0x10dcb0u);
    if ((prologue & 0xffff0000u) != 0xe92d0000u) {
        l_error("jit: cacheflush hook refused at libmono+0x10dcb0: "
                "unexpected prologue 0x%08x", (unsigned) prologue);
        return -1;
    }

    hook_arm(so_mod_mono.load_addr + 0x10dcb0u, (uintptr_t) &nfh2_flush_icache);
    l_info("jit: patched cacheflush svc at libmono+0x10dcf4");
    return 0;
}

/* P10: each open compressed file holds two 256 KB buffers in Unity's zip reader,
 * and a level opens ~400 files. 32 KB each saves about 170 MB. */
static void patch_zip_buffers(void) {
    static const uint32_t at[2] = { 0x406dd8u, 0x4075e4u };
    for (int i = 0; i < 2; i++) {
        volatile uint32_t *p = (volatile uint32_t *) (so_mod_unity.load_addr + at[i]);
        if (*p == 0xe3a02701u)       /* mov r2, #0x40000 */
            *p = 0xe3a02902u;        /* mov r2, #0x8000 */
        else
            l_error("zip buffer patch refused at libunity+0x%x: 0x%08x", (unsigned) at[i], (unsigned) *p);
    }
}

/* Boehm registers writable file mappings from here as root sets. */
static void write_proc_maps(void) {
    FILE *f = fopen(DATA_PATH "proc/maps", "w");
    if (!f) return;
    so_module *m[2] = { &so_mod_mono, &so_mod_unity };
    const char *n[2] = { "libmono.so", "libunity.so" };
    for (int i = 0; i < 2; i++) {
        fprintf(f, "%08x-%08x r-xp 00000000 b3:10 %d         /data/app-lib/" ANDROID_PACKAGE "/%s\n",
                (unsigned) m[i]->text_base, (unsigned) ((m[i]->text_base + m[i]->text_size + 0xfff) & ~0xfffu), 100 + i, n[i]);
        for (int d = 0; d < m[i]->n_data; d++)
            fprintf(f, "%08x-%08x rw-p 00000000 b3:10 %d         /data/app-lib/" ANDROID_PACKAGE "/%s\n",
                    (unsigned) m[i]->data_base[d], (unsigned) (m[i]->data_base[d] + m[i]->data_size[d]) & ~3u, 100 + i, n[i]);
    }
    fclose(f);
}

int so_loader_load_and_init(char *errbuf, size_t errlen) {
    if (so_loader_check_files(errbuf, errlen) < 0)
        return -1;
    if (so_loader_check_elf(MONO_SO_PATH, errbuf, errlen) < 0)
        return -1;
    if (so_loader_check_elf(UNITY_SO_PATH, errbuf, errlen) < 0)
        return -1;

    l_info("loading libmono.so at 0x%08x", (unsigned) LOAD_ADDR_MONO);
    if (so_file_load(&so_mod_mono, MONO_SO_PATH, LOAD_ADDR_MONO) < 0) {
        snprintf(errbuf, errlen, "so_file_load failed for %s", MONO_SO_PATH);
        return -1;
    }
    l_info("loaded libmono: text 0x%08x size 0x%x", (unsigned) so_mod_mono.text_base,
           (unsigned) so_mod_mono.text_size);

    l_info("loading libunity.so at 0x%08x", (unsigned) LOAD_ADDR_UNITY);
    if (so_file_load(&so_mod_unity, UNITY_SO_PATH, LOAD_ADDR_UNITY) < 0) {
        snprintf(errbuf, errlen, "so_file_load failed for %s", UNITY_SO_PATH);
        return -1;
    }
    l_info("loaded libunity: text 0x%08x size 0x%x", (unsigned) so_mod_unity.text_base,
           (unsigned) so_mod_unity.text_size);

    if (so_relocate(&so_mod_mono) < 0) {
        snprintf(errbuf, errlen, "so_relocate failed for libmono.so");
        return -1;
    }
    if (so_relocate(&so_mod_unity) < 0) {
        snprintf(errbuf, errlen, "so_relocate failed for libunity.so");
        return -1;
    }

    if (patch_flush_icache() < 0) {
        snprintf(errbuf, errlen, "libmono cacheflush patch refused (see log.txt)");
        return -1;
    }

    patch_zip_buffers();

    extern void nfh2_set_data_start(uintptr_t addr);
    nfh2_set_data_start(so_mod_mono.data_base[0]);
    write_proc_maps();
    resolve_imports(&so_mod_mono);
    resolve_imports(&so_mod_unity);

    so_flush_caches(&so_mod_mono);
    so_flush_caches(&so_mod_unity);

    l_info("libmono init arrays: %u", (unsigned) so_mod_mono.num_init_array);
    so_initialize(&so_mod_mono);
    l_info("libunity init arrays: %u", (unsigned) so_mod_unity.num_init_array);
    so_initialize(&so_mod_unity);

    l_success("libraries loaded: libmono=0x%08x libunity=0x%08x",
              (unsigned) so_mod_mono.load_addr, (unsigned) so_mod_unity.load_addr);
    return 0;
}
