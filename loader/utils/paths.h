/*
 * Earn to Die 2 — PS Vita so-loader port.
 * Asset / data path rewriting shared by the AAssetManager shim and the
 * POSIX file wrappers.
 */
#ifndef ETD2_PATHS_H
#define ETD2_PATHS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Rewrites an Android-style or APK-derived path into the Vita data layout:
 *   - any "library_hi" component becomes "library_me" (low-end asset tier)
 *   - /data/data/com.notdoppler.earntodie2/... (and /data/user/0/...,
 *     /sdcard/..., /storage/emulated/0/...) -> SAVE_DIR + remainder
 *   - /assets/... and assets/... -> ASSET_DIR + remainder
 * Returns `out` (always NUL-terminated for bufsize > 0).  Each distinct
 * rewritten path is logged once at info level.
 */
const char *paths_rewrite(const char *in, char *out, size_t bufsize);

#ifdef ETD2_PATHS_HOST_TEST
void paths_reset_logged(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ETD2_PATHS_H */
