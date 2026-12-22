/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2022      Rinnegatamante
 * Copyright (C) 2022-2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "reimpl/sys.h"
#include "reimpl/pthr.h"
#include <sys/time.h>
#include <time.h>
#include <signal.h>

#include <sys/errno.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/clib.h>
#include <string.h>
#include <stdint.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/rtc.h>
#include <stdio.h>
#include <stdlib.h>

#include "config.h"
#include "utils/utils.h"
#include "utils/logger.h"

#define BIONIC_CLOCK_REALTIME           0
#define BIONIC_CLOCK_MONOTONIC          1
#define BIONIC_CLOCK_PROCESS_CPUTIME_ID 2
#define BIONIC_CLOCK_THREAD_CPUTIME_ID  3
#define BIONIC_CLOCK_MONOTONIC_RAW      4
#define BIONIC_CLOCK_REALTIME_COARSE    5
#define BIONIC_CLOCK_MONOTONIC_COARSE   6
#define BIONIC_CLOCK_BOOTTIME           7
#define BIONIC_CLOCK_REALTIME_ALARM     8
#define BIONIC_CLOCK_BOOTTIME_ALARM     9
#define BIONIC_CLOCK_SGI_CYCLE         10
#define BIONIC_CLOCK_TAI               11

/* String forms of the Gate 1 heap sizes (see config.h). */
#define NFH2_STR_(x) #x
#define NFH2_STR(x) NFH2_STR_(x)
#define NFH2_GC_INITIAL_HEAP_SIZE_STR NFH2_STR(NFH2_GC_INITIAL_HEAP_SIZE)
#define NFH2_GC_MAXIMUM_HEAP_SIZE_STR NFH2_STR(NFH2_GC_MAXIMUM_HEAP_SIZE)

// SCE ticks (us since 0001-01-01) at the UNIX epoch
#define __epoch 62135596800000000ULL

/* The softfp newlib links getentropy() to its reentrant variant and expects
 * this syscall wrapper, which the SDK does not provide. */
int _getentropy_r(struct _reent *reent, void *buffer, size_t length) {
    if (sceKernelGetRandomNumber(buffer, length) < 0) {
        if (reent)
            reent->_errno = EIO;
        return -1;
    }
    return 0;
}

int clock_gettime_soloader(clockid_t clock_id, struct timespec * tp) {
    switch (clock_id) {
        case BIONIC_CLOCK_MONOTONIC:
        case BIONIC_CLOCK_MONOTONIC_RAW:
        case BIONIC_CLOCK_MONOTONIC_COARSE:
        case BIONIC_CLOCK_BOOTTIME:
        case BIONIC_CLOCK_BOOTTIME_ALARM:
        case BIONIC_CLOCK_SGI_CYCLE:
        case BIONIC_CLOCK_PROCESS_CPUTIME_ID:
        case BIONIC_CLOCK_THREAD_CPUTIME_ID: {
            uint64_t proctime = sceKernelGetProcessTimeWide();

            tp->tv_sec = (proctime / 1000000);
            tp->tv_nsec = ((proctime - (tp->tv_sec * 1000000)) * 1000);
            break;
        }
        case BIONIC_CLOCK_REALTIME:
        case BIONIC_CLOCK_REALTIME_COARSE:
        case BIONIC_CLOCK_REALTIME_ALARM:
        case BIONIC_CLOCK_TAI: {
            SceRtcTick tick;
            sceRtcGetCurrentTick(&tick);
            tick.tick -= __epoch;

            tp->tv_sec = (tick.tick / 1000000);
            tp->tv_nsec = ((tick.tick - (tp->tv_sec * 1000000)) * 1000);
            break;
        }
        default:
            l_error("clock_gettime / unexpected clock id %lu", (unsigned long) clock_id);
    }

    return 0;
}

int clock_getres_soloader(clockid_t clock_id, struct timespec * res) {
    res->tv_sec = 0;
    res->tv_nsec = 1000;
    return 0;
}

clock_t clock_soloader(void) {
    return sceKernelGetProcessTimeLow();
}

int sigaction(int signum, const struct sigaction * act, struct sigaction * oldact) {
    (void) act;
    if (oldact) memset(oldact, 0, 16);     /* bionic struct sigaction, 32 bit */
    l_debug("sigaction(%i): recorded only", signum);
    pthr_note_sigaction(signum);
    return 0;
}

int gettimeofday_soloader(struct timeval *tv, void *tz) {
    (void) tz;
    struct timespec ts;
    clock_gettime_soloader(BIONIC_CLOCK_REALTIME, &ts);
    ((int32_t *) tv)[0] = (int32_t) ts.tv_sec;
    ((int32_t *) tv)[1] = (int32_t) (ts.tv_nsec / 1000);
    return 0;
}

/* bionic _SC_* numbers. Returning 0 for the page size breaks Mono and Boehm. */
long sysconf_soloader(int name) {
    switch (name) {
        case 0:  return 131072;              /* _SC_ARG_MAX */
        case 6:  return 100;                 /* _SC_CLK_TCK */
        case 11: return 256;                 /* _SC_OPEN_MAX */
        case 39: case 40: return PAGE_SIZE;
        case 96: case 97: return 3;          /* processors available to an app */
        case 98: return 256 * 1024 * 1024 / PAGE_SIZE;
        case 99: return 96 * 1024 * 1024 / PAGE_SIZE;
        default:
            l_warn("sysconf(%d): unknown, -1", name);
            return -1;
    }
}

int __system_property_get_soloader(const char *name, char *value) {
    static const char *t[][2] = {
        { "ro.product.cpu.abi", "armeabi-v7a" }, { "ro.product.cpu.abi2", "armeabi" },
        { "ro.product.model", "PS Vita" }, { "ro.product.manufacturer", "Sony" },
        { "ro.build.version.sdk", "16" }, { "ro.build.version.release", "4.1.2" },
    };
    value[0] = 0;
    for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
        if (!strcmp(name, t[i][0]))
            strcpy(value, t[i][1]);
    l_debug("__system_property_get(%s) = \"%s\"", name, value);
    return (int) strlen(value);
}

void assert2(const char* f, int l, const char* func, const char* msg) {
    l_fatal("[%s:%i][%s] Assertion failed: %s", f, l, func, msg);
}

/* bionic syscall(). It used to be `void`, so the caller got whatever r0 the
 * logger left behind: for gettid (224, the only number the game uses) that was
 * a garbage thread id. */
long syscall(long c, ...) {
    if (c == 224) /* __NR_gettid (ARM EABI) */
        return sceKernelGetThreadId();
    if (c == 241) return 0;   /* sched_setaffinity: the Vita scheduler decides */
    if (c == 0xf0002) { /* __ARM_NR_cacheflush: r0=start r1=end r2=flags */
        /* The only P1 cacheflush is hooked at the function entry, so this
         * path is a defensive fallback; report it loudly. */
        l_warn("syscall(cacheflush): reached generic syscall wrapper, no-op");
        return 0;
    }
    l_warn("syscall(%li): not implemented", c);
    errno = ENOSYS;
    return -1;
}

void __stack_chk_fail_soloader() {
    l_fatal("Stack collapsed at address %p", __builtin_return_address(0));
}

void abort_soloader() {
    l_fatal("Abort called from address %p", __builtin_return_address(0));
    abort();
}

void exit_soloader(int status) {
    l_fatal("Exit(%i) called from %p", status, __builtin_return_address(0));
    exit(status);
}

int __atomic_dec(volatile int *ptr) {
    return __sync_fetch_and_sub(ptr, 1);
}

int __atomic_inc(volatile int *ptr) {
    return __sync_fetch_and_add(ptr, 1);
}

int __atomic_swap(int new_value, volatile int *ptr) {
    int old_value;
    do {
        old_value = *ptr;
    } while (__sync_val_compare_and_swap(ptr, old_value, new_value) != old_value);
    return old_value;
}

int __atomic_cmpxchg(int old_value, int new_value, volatile int* ptr) {
    /* We must return 0 on success */
    return __sync_val_compare_and_swap(ptr, old_value, new_value) != old_value;
}

/* ------------------------------------------------------------------------- */
/* Environment table (Phase 2)                                               */
/*                                                                           */
/* Mono reads its runtime options and the Boehm GC reads its heap sizes from  */
/* getenv(). The Vita has no environment, so the loader provides a small      */
/* fixed table. Values can be overridden in ux0:data/nfh2/config.txt with     */
/* "NAME value" lines; every name is logged once so the hardware log shows    */
/* exactly what the engine asked for.                                        */
/* ------------------------------------------------------------------------- */

#define NFH2_ENV_MAX 32
#define NFH2_ENV_VALUE_MAX 128

typedef struct {
    char name[48];
    char value[NFH2_ENV_VALUE_MAX];
} nfh2_env_entry;

static nfh2_env_entry g_env[NFH2_ENV_MAX];
static int g_env_count;
static int g_env_loaded;
static char g_env_logged[NFH2_ENV_MAX][48];
static int g_env_logged_count;

static const char *env_default(const char *name) {
    if (strcmp(name, "MONO_DEBUG") == 0)
        return "explicit-null-checks";
    if (strcmp(name, "GC_INITIAL_HEAP_SIZE") == 0)
        return NFH2_GC_INITIAL_HEAP_SIZE_STR;
    if (strcmp(name, "GC_MAXIMUM_HEAP_SIZE") == 0)
        return NFH2_GC_MAXIMUM_HEAP_SIZE_STR;
    if (strcmp(name, "HOME") == 0)
        return "/data/data/" ANDROID_PACKAGE "/files";
    if (strcmp(name, "TMPDIR") == 0)
        return "/data/data/" ANDROID_PACKAGE "/cache";
    return NULL;
}

static void env_set(const char *name, const char *value) {
    for (int i = 0; i < g_env_count; i++) {
        if (strcmp(g_env[i].name, name) == 0) {
            snprintf(g_env[i].value, sizeof(g_env[i].value), "%s", value);
            return;
        }
    }
    if (g_env_count >= NFH2_ENV_MAX)
        return;
    snprintf(g_env[g_env_count].name, sizeof(g_env[g_env_count].name), "%s", name);
    snprintf(g_env[g_env_count].value, sizeof(g_env[g_env_count].value), "%s", value);
    g_env_count++;
}

static void env_load(void) {
    if (g_env_loaded)
        return;
    g_env_loaded = 1;

    static const char *names[] = {
        "MONO_DEBUG", "GC_INITIAL_HEAP_SIZE",
        "GC_MAXIMUM_HEAP_SIZE", "HOME", "TMPDIR",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        env_set(names[i], env_default(names[i]));

    /* Optional overrides: one "NAME value" per line. */
    FILE *f = fopen(USER_CONFIG_PATH, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            char *p = line;
            while (*p == ' ' || *p == '\t')
                p++;
            if (*p == '#' || *p == '\n' || *p == '\0')
                continue;
            char *sep = p;
            while (*sep && *sep != ' ' && *sep != '\t' && *sep != '\n')
                sep++;
            if (!*sep)
                continue;
            *sep++ = '\0';
            while (*sep == ' ' || *sep == '\t')
                sep++;
            char *end = sep + strlen(sep);
            while (end > sep && (end[-1] == '\n' || end[-1] == '\r' ||
                                 end[-1] == ' ' || end[-1] == '\t'))
                *--end = '\0';
            env_set(p, sep);
        }
        fclose(f);
        l_info("[P2] environment overrides loaded from %s", USER_CONFIG_PATH);
    }

    for (int i = 0; i < g_env_count; i++)
        l_info("[P2] env default %s=%s", g_env[i].name, g_env[i].value);
}

char * getenv_soloader(const char * var) {
    if (!var)
        return NULL;
    env_load();
    for (int i = 0; i < g_env_count; i++) {
        if (strcmp(g_env[i].name, var) == 0) {
            int logged = 0;
            for (int j = 0; j < g_env_logged_count; j++) {
                if (strcmp(g_env_logged[j], var) == 0) {
                    logged = 1;
                    break;
                }
            }
            if (!logged && g_env_logged_count < NFH2_ENV_MAX) {
                snprintf(g_env_logged[g_env_logged_count],
                         sizeof(g_env_logged[0]), "%s", var);
                g_env_logged_count++;
                l_info("[P2] getenv %s -> %s", var, g_env[i].value);
            }
            return g_env[i].value;
        }
    }
    return NULL;
}

int setenv_soloader(const char * name, const char * value, int overwrite) {
    if (!name || !value)
        return -1;
    env_load();
    for (int i = 0; i < g_env_count; i++) {
        if (strcmp(g_env[i].name, name) == 0) {
            if (overwrite)
                snprintf(g_env[i].value, sizeof(g_env[i].value), "%s", value);
            return 0;
        }
    }
    env_set(name, value);
    l_info("[P2] setenv %s=%s", name, value);
    return 0;
}

int getpagesize(void) {
    return PAGE_SIZE;
}

/* --- Name resolution ------------------------------------------------------ */
#include <netdb.h>
/* Vita3K stubs the network resolver (fake ids, unfilled results) and the game's
 * background time request then crashed the emulator. In the Vita3K build the
 * lookups report "host not found", as on a Vita without network. On hardware
 * they go to newlib's resolver as before. */
int getaddrinfo_soloader(const char *node, const char *service,
                         const struct addrinfo *hints, struct addrinfo **res) {
#ifdef NFH2_VITA3K
    l_info("getaddrinfo(%s, %s): no network in Vita3K build -> EAI_FAIL", node ? node : "(null)", service ? service : "(null)");
    if (res)
        *res = NULL;
    return EAI_FAIL;
#else
    int r = getaddrinfo(node, service, hints, res);
    l_debug("getaddrinfo(%s, %s): %d", node ? node : "(null)", service ? service : "(null)", r);
    return r;
#endif
}

struct hostent *gethostbyname_soloader(const char *name) {
#ifdef NFH2_VITA3K
    l_info("gethostbyname(%s): no network in Vita3K build -> NULL", name ? name : "(null)");
    return NULL;
#else
    return gethostbyname(name);
#endif
}
