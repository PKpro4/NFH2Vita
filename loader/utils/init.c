/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2021-2022 Rinnegatamante
 * Copyright (C) 2022-2024 Volodymyr Atamanenko
 * Copyright (C) 2026 Neighbours from Hell 2 Vita port
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "utils/init.h"
#include <psp2/kernel/rng.h>
#include <psp2/power.h>

#include "config.h"
#include "utils/crashlog.h"
#include "utils/dialog.h"
#include "utils/logger.h"
#include "utils/memlog.h"
#include "utils/utils.h"

#include <stdio.h>
#include <string.h>

#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>

#include <kubridge/kubridge.h>

static void ensure_dir(const char *path) {
    if (!file_exists(path)) {
        int r = sceIoMkdir(path, 0777);
        if (r < 0)
            l_warn("could not create directory %s (0x%08x); it may already exist or ux0 is full", path, (unsigned) r);
        else
            l_info("created directory %s", path);
    }
}

/* Fake /proc and /dev files Mono's runtime and Boehm GC read. They are
 * written under ux0:data/nfh2/proc/ and io.c redirects the Android paths. */
static void write_fake_proc(const char *name, const char *contents) {
    char path[256];
    snprintf(path, sizeof(path), DATA_PATH "proc/%s", name);
    FILE *f = fopen(path, "r");
    if (f) {
        fclose(f);
        return;
    }
    f = fopen(path, "w");
    if (!f) {
        l_warn("could not write fake proc file %s", path);
        return;
    }
    fwrite(contents, 1, strlen(contents), f);
    fclose(f);
}

static void create_fake_proc_files(void) {
    ensure_dir(DATA_PATH "proc");
    write_fake_proc("cpuinfo",
        "Processor\t: ARMv7 Processor rev 0 (v7l)\n"
        "processor\t: 0\n"
        "processor\t: 1\n"
        "processor\t: 2\n"
        "BogoMIPS\t: 1000.00\n"
        "Features\t: swp half thumb fastmult vfp edsp neon\n"
        "CPU implementer\t: 0x41\n"
        "CPU architecture: 7\n"
        "CPU variant\t: 0x0\n"
        "CPU part\t: 0xc09\n"
        "Hardware\t: PS Vita\n");
    write_fake_proc("cpu_present", "0-2\n");  /* sizes Unity's worker pool */
    write_fake_proc("null", "");
    write_fake_proc("meminfo",
        "MemTotal:         212992 kB\n"
        "MemFree:           65536 kB\n"
        "Buffers:               0 kB\n"
        "Cached:                0 kB\n");
    write_fake_proc("stat",
        "1 (nfh2) R 1 1 1 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 1 0 0 0\n");
    char rnd[1025];
    for (unsigned i = 0; i < sizeof(rnd) - 1; i += 64)
        sceKernelGetRandomNumber(rnd + i, 64);
    for (unsigned i = 0; i < sizeof(rnd) - 1; i++)
        rnd[i] |= 1;                 /* the helper writes C strings */
    rnd[sizeof(rnd) - 1] = 0;
    write_fake_proc("urandom", rnd);
}

void soloader_init_all(void) {
    logger_init();

    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    l_success("Neighbours from Hell: Season 2 loader");
    l_info("build: title=%s data=%s", TITLE_ID, DATA_PATH);
    l_info("heap: newlib=%uMB (Gate 1 starting value)",
           (unsigned) (NEWLIB_HEAP_SIZE_USER / (1024 * 1024)));
#ifdef NFH2_DEBUG
    l_info("build flags: NFH2_DEBUG (verbose, per-line log flush)");
#endif
#ifdef NFH2_VITA3K
    l_warn("build flags: NFH2_VITA3K (emulator only — never install this build on hardware)");
#endif

    memlog("startup");

    ensure_dir(DATA_DIR);
    ensure_dir(SAVE_DIR);
    ensure_dir(SAVE_DIR "files");
    ensure_dir(SAVE_DIR "cache");
    ensure_dir(CACHE_DIR);
    ensure_dir(SHADER_CACHE_ROOT);
    ensure_dir(SHADER_CACHE_DIR);
    create_fake_proc_files();

#ifndef NFH2_VITA3K
    if (!module_loaded("kubridge"))
        l_warn("kubridge.skprx not detected — required on hardware from Phase 2 on (see README)");
    else
        l_success("kubridge module detected");
#else
    l_warn("Vita3K build: kubridge checks skipped (uses VM domain memory APIs)");
#endif

    if (!file_exists("ur0:/data/libshacccg.suprx") && !file_exists("ur0:/data/external/libshacccg.suprx"))
        l_warn("libshacccg.suprx not found — vitaGL needs it from Phase 2/6 on (see README)");
    else
        l_success("libshacccg.suprx present");

    crashlog_install();
    memlog("after kernel checks");

    l_success("loader init complete");
}
