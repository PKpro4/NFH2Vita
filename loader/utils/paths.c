/*
 * Earn to Die 2 — PS Vita so-loader port.
 * Asset / data path rewriting.
 */
#include "utils/paths.h"
#include "config.h"
#include "utils/logger.h"

#include <stdio.h>
#include <string.h>

#define PATHS_MAX_LOGGED 64
#define PATHS_MAX_LOGGED_LEN 256

static char g_logged[PATHS_MAX_LOGGED][PATHS_MAX_LOGGED_LEN];
static int g_logged_count = 0;

#ifdef ETD2_PATHS_HOST_TEST
void paths_reset_logged(void) {
    g_logged_count = 0;
}
#endif

/* NFH2 uses the single full asset tier; library_hi -> library_me was an
 * Earn to Die 2 low-end swap and is intentionally absent. */

static void log_rewrite_once(const char *in, const char *out) {
    for (int i = 0; i < g_logged_count; i++) {
        if (strcmp(g_logged[i], in) == 0)
            return;
    }
    if (g_logged_count < PATHS_MAX_LOGGED) {
        snprintf(g_logged[g_logged_count], sizeof(g_logged[0]), "%s", in);
        g_logged_count++;
    }
    l_debug("path redirect: %s -> %s", in, out);
}

const char *paths_rewrite(const char *in, char *out, size_t bufsize) {
    if (!out || bufsize == 0)
        return out;
    if (!in) {
        out[0] = '\0';
        return out;
    }

    snprintf(out, bufsize, "%s", in);

    static const struct {
        const char *prefix;
        const char *replacement;
    } maps[] = {
        { "/data/app/", DATA_PATH },
        { "/system/fonts/", "app0:fonts/" },   /* Russian and Chinese text */
        { "/etc/system_fonts.xml", "app0:fonts/system_fonts.xml" },
        { "/etc/fallback_fonts.xml", "app0:fonts/fallback_fonts.xml" },
        { "/proc/self/maps", DATA_PATH "proc/maps" },
        { "/sys/devices/system/cpu/present", DATA_PATH "proc/cpu_present" },
        { "/sys/devices/system/cpu/possible", DATA_PATH "proc/cpu_present" },
        { "/dev/null", DATA_PATH "proc/null" },
        { "/data/data/" ANDROID_PACKAGE "/", SAVE_DIR },
        { "/data/user/0/" ANDROID_PACKAGE "/", SAVE_DIR },
        { "/storage/emulated/0/", SAVE_DIR },
        { "/sdcard/", SAVE_DIR },
        { "/assets/", ASSET_DIR },
        { "assets/", ASSET_DIR },
    };

    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
        size_t plen = strlen(maps[i].prefix);
        /* "/sdcard" itself, without the trailing slash. */
        if (maps[i].prefix[plen - 1] == '/' && strlen(out) == plen - 1 &&
            maps[i].prefix[0] == '/' && strncmp(out, maps[i].prefix, plen - 1) == 0)
            snprintf(out, bufsize, "%s", maps[i].prefix);
        if (strncmp(out, maps[i].prefix, plen) == 0) {
            char tmp[1024];
            snprintf(tmp, sizeof(tmp), "%s%s", maps[i].replacement, out + plen);
            snprintf(out, bufsize, "%s", tmp);
            break;
        }
    }

    if (strcmp(out, in) != 0)
        log_rewrite_once(in, out);
    return out;
}
