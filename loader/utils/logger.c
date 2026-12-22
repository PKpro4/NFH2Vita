/*
 * Copyright (C) 2022-2024 Volodymyr Atamanenko
 * Copyright (C) 2026 Neighbours from Hell 2 Vita port
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "utils/logger.h"
#include "config.h"

#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>

#define COLOR_RED    "\x1B[38;5;196m"
#define COLOR_PINK   "\x1B[38;5;212m"
#define COLOR_ORANGE "\x1B[38;5;202m"
#define COLOR_BLUE   "\x1B[38;5;32m"
#define COLOR_GREEN  "\x1B[32m"
#define COLOR_CYAN   "\x1B[36m"

#define COLOR_END    "\033[0m"

static SceKernelLwMutexWork _log_mutex;
static atomic_bool _log_mutex_ready = ATOMIC_VAR_INIT(false);

static int _log_file_fd = -1;
static atomic_bool _log_file_tried = ATOMIC_VAR_INIT(false);

static char buffer_msg[2048];
static char buffer_line[2240];
static char buffer_console[2304];

static void _log_ensure_mutex(void) {
    if (atomic_load_explicit(&_log_mutex_ready, memory_order_relaxed))
        return;
    int ret = sceKernelCreateLwMutex(&_log_mutex, "log_lock", 0, 0, NULL);
    if (ret < 0) {
        sceClibPrintf("Error: failed to create log mutex: 0x%x\n", ret);
        return;
    }
    atomic_store_explicit(&_log_mutex_ready, true, memory_order_relaxed);
}

/* First open is a truncation (each run starts with a fresh log.txt); any lazy
 * open after that appends. Called with the log mutex held or before threads. */
static void _log_open_file(bool truncate) {
    if (atomic_load_explicit(&_log_file_tried, memory_order_relaxed))
        return;
    atomic_store_explicit(&_log_file_tried, true, memory_order_relaxed);
    int flags = SCE_O_WRONLY | SCE_O_CREAT | (truncate ? SCE_O_TRUNC : SCE_O_APPEND);
    _log_file_fd = sceIoOpen(LOG_PATH, flags, 0777);
    if (_log_file_fd < 0)
        sceClibPrintf("Error: failed to open %s: 0x%x\n", LOG_PATH, _log_file_fd);
}

void logger_init(void) {
    _log_ensure_mutex();
    if (atomic_load_explicit(&_log_mutex_ready, memory_order_relaxed))
        sceKernelLockLwMutex(&_log_mutex, 1, NULL);
    _log_open_file(true);
    if (atomic_load_explicit(&_log_mutex_ready, memory_order_relaxed))
        sceKernelUnlockLwMutex(&_log_mutex, 1);
}

void _log_print(int t, const char* fmt, ...) {
    const char *file_tag;
    const char *level_color;
    const char *level_sym;

    switch (t) {
        case LT_DEBUG:   file_tag = "debug"; level_color = COLOR_PINK;   level_sym = "debug";   break;
        case LT_INFO:    file_tag = "info";  level_color = COLOR_BLUE;   level_sym = "info";    break;
        case LT_WARN:    file_tag = "warn";  level_color = COLOR_ORANGE; level_sym = "warning"; break;
        case LT_ERROR:   file_tag = "error"; level_color = COLOR_RED;    level_sym = "error";   break;
        case LT_FATAL:   file_tag = "fatal"; level_color = COLOR_RED;    level_sym = "fatal";   break;
        case LT_SUCCESS: file_tag = "ok";    level_color = COLOR_GREEN;  level_sym = "success"; break;
        case LT_WAIT:    file_tag = "wait";  level_color = COLOR_CYAN;   level_sym = "waiting"; break;
        default:         return;
    }

    /* The buffers are shared: format under the lock. */
    _log_ensure_mutex();
    if (atomic_load_explicit(&_log_mutex_ready, memory_order_relaxed))
        sceKernelLockLwMutex(&_log_mutex, 1, NULL);

    va_list list;
    va_start(list, fmt);
    int m = sceClibVsnprintf(buffer_msg, sizeof(buffer_msg), fmt, list);
    va_end(list);
    if (m < 0) {
        buffer_msg[0] = '\0';
    } else if (m >= (int) sizeof(buffer_msg)) {
        buffer_msg[sizeof(buffer_msg) - 1] = '\0';
    }

    /* Console line (colored, for VitaShell / udcd-uvc). */
    int c = sceClibSnprintf(buffer_console, sizeof(buffer_console), " %s%s%s  %s\n",
                            level_color, level_sym, COLOR_END, buffer_msg);
    if (c > 0) {
        if (c >= (int) sizeof(buffer_console))
            buffer_console[sizeof(buffer_console) - 1] = '\0';
        sceClibPrintf("%s", buffer_console);
    }

    /* Plain-text mirror for ux0:data/nfh2/log.txt: the file the user sends
     * back when reporting a problem on hardware. */
    _log_open_file(false);
    if (_log_file_fd >= 0) {
        int n = sceClibSnprintf(buffer_line, sizeof(buffer_line), "[%s] %s\n",
                                file_tag, buffer_msg);
        if (n > 0) {
            if (n >= (int) sizeof(buffer_line))
                n = (int) sizeof(buffer_line) - 1;
            sceIoWrite(_log_file_fd, buffer_line, (SceSize) n);
#ifdef NFH2_DEBUG
            /* Debug builds: keep the log even if the console is powered off. */
            static SceUInt64 last_sync;   /* a sync is slow: at most once a second */
            SceUInt64 now = sceKernelGetProcessTimeWide();
            if (t == LT_ERROR || t == LT_FATAL || now - last_sync > 1000000) {
                last_sync = now;
                sceIoSync("ux0:", 0);
            }
#endif
        }
    }

    if (atomic_load_explicit(&_log_mutex_ready, memory_order_relaxed))
        sceKernelUnlockLwMutex(&_log_mutex, 1);
}
