/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2022      Rinnegatamante
 * Copyright (C) 2022-2024 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

#include "reimpl/io.h"

#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include <stdlib.h>
#include <dirent.h>
#include <stdarg.h>
#include <psp2/kernel/threadmgr.h>

#ifdef USE_SCELIBC_IO
#include <libc_bridge/libc_bridge.h>
#endif

#include "utils/logger.h"
#include "utils/paths.h"
#include "utils/utils.h"

// Includes the following inline utilities:
// int oflags_musl_to_newlib(int flags);
// dirent64_bionic * dirent_newlib_to_bionic(struct dirent* dirent_newlib);
// void stat_newlib_to_bionic(struct stat * src, stat64_bionic * dst);
#include "reimpl/bits/_struct_converters.c"

FILE * fopen_soloader(const char * filename, const char * mode) {
    if (strcmp(filename, "/proc/cpuinfo") == 0) {
        return fopen_soloader(DATA_PATH "proc/cpuinfo", mode);
    } else if (strcmp(filename, "/proc/meminfo") == 0) {
        return fopen_soloader(DATA_PATH "proc/meminfo", mode);
    } else if (strcmp(filename, "/proc/self/maps") == 0) {
        return fopen_soloader(DATA_PATH "proc/maps", mode);
    } else if (strcmp(filename, "/proc/self/stat") == 0) {
        return fopen_soloader(DATA_PATH "proc/stat", mode);
    } else if (strcmp(filename, "/dev/urandom") == 0) {
        return fopen_soloader(DATA_PATH "proc/urandom", mode);
    }

    char rp_buf[1024];
    const char *rp = paths_rewrite(filename, rp_buf, sizeof(rp_buf));

#ifdef USE_SCELIBC_IO
    FILE* ret = sceLibcBridge_fopen(rp, mode);
#else
    FILE* ret = fopen(rp, mode);
#endif

    if (ret)
        l_debug("fopen(%s, %s): %p", rp, mode, ret);
    else
        l_warn("fopen(%s, %s): %p", rp, mode, ret);

    return ret;
}

int open_soloader(const char * path, int oflag, ...) {
    if (strcmp(path, "/proc/cpuinfo") == 0) {
        return open_soloader(DATA_PATH "proc/cpuinfo", oflag);
    } else if (strcmp(path, "/proc/meminfo") == 0) {
        return open_soloader(DATA_PATH "proc/meminfo", oflag);
    } else if (strcmp(path, "/proc/self/maps") == 0) {
        return open_soloader(DATA_PATH "proc/maps", oflag);
    } else if (strcmp(path, "/proc/self/stat") == 0) {
        return open_soloader(DATA_PATH "proc/stat", oflag);
    } else if (strcmp(path, "/dev/urandom") == 0) {
        return open_soloader(DATA_PATH "proc/urandom", oflag);
    } else if (strcmp(path, "/proc/self/exe") == 0) {
        return open_soloader(DATA_PATH "eboot.bin", oflag);
    }

    char rp_buf[1024];
    path = paths_rewrite(path, rp_buf, sizeof(rp_buf));

    mode_t mode = 0666;
    if (((oflag & BIONIC_O_CREAT) == BIONIC_O_CREAT) ||
        ((oflag & BIONIC_O_TMPFILE) == BIONIC_O_TMPFILE)) {
        va_list args;
        va_start(args, oflag);
        mode = (mode_t)(va_arg(args, int));
        va_end(args);
    }

    oflag = oflags_bionic_to_newlib(oflag);
    int ret = open(path, oflag, mode);
    if (ret >= 0)
        l_debug("open(%s, %x): %i", path, oflag, ret);
    else
        l_warn("open(%s, %x): %i", path, oflag, ret);
    return ret;
}

int fstat_soloader(int fd, stat64_bionic * buf) {
    struct stat st;
    int res = fstat(fd, &st);

    if (res == 0)
        stat_newlib_to_bionic(&st, buf);

    l_debug("fstat(%i): %i", fd, res);
    return res;
}

int stat_soloader(const char * path, stat64_bionic * buf) {
    if (strcmp(path, "/system/lib/libOpenSLES.so") == 0) {
        l_debug("stat(%s): returning 0 in case this is a check for OpenSLES support", path);
        return 0;
    }

    char rp_buf[1024];
    path = paths_rewrite(path, rp_buf, sizeof(rp_buf));

    struct stat st;
    int res = stat(path, &st);

    if (res == 0)
        stat_newlib_to_bionic(&st, buf);

    l_debug("stat(%s): %i", path, res);
    return res;
}

int fclose_soloader(FILE * f) {
#ifdef USE_SCELIBC_IO
    int ret = sceLibcBridge_fclose(f);
#else
    int ret = fclose(f);
#endif

    l_debug("fclose(%p): %i", f, ret);
    return ret;
}

int close_soloader(int fd) {
    int ret = close(fd);
    l_debug("close(%i): %i", fd, ret);
    return ret;
}

DIR* opendir_soloader(char* _pathname) {
    char rp_buf[1024];
    const char *path = paths_rewrite(_pathname, rp_buf, sizeof(rp_buf));
    DIR* ret = opendir(path);
    l_debug("opendir(\"%s\"): %p", path, ret);
    return ret;
}

struct dirent64_bionic * readdir_soloader(DIR * dir) {
    static struct dirent64_bionic dirent_tmp;

    struct dirent* ret = readdir(dir);
    l_debug("readdir(%p): %p", dir, ret);

    if (ret) {
        dirent64_bionic* entry_tmp = dirent_newlib_to_bionic(ret);
        memcpy(&dirent_tmp, entry_tmp, sizeof(dirent64_bionic));
        free(entry_tmp);
        return &dirent_tmp;
    }

    return NULL;
}

int readdir_r_soloader(DIR * dirp, dirent64_bionic * entry,
                       dirent64_bionic ** result) {
    struct dirent dirent_tmp;
    struct dirent * pdirent_tmp;

    int ret = readdir_r(dirp, &dirent_tmp, &pdirent_tmp);

    if (ret == 0) {
        dirent64_bionic* entry_tmp = dirent_newlib_to_bionic(&dirent_tmp);
        memcpy(entry, entry_tmp, sizeof(dirent64_bionic));
        *result = (pdirent_tmp != NULL) ? entry : NULL;
        free(entry_tmp);
    }

    l_debug("readdir_r(%p, %p, %p): %i", dirp, entry, result, ret);
    return ret;
}

int closedir_soloader(DIR * dir) {
    int ret = closedir(dir);
    l_debug("closedir(%p): %i", dir, ret);
    return ret;
}

int fcntl_soloader(int fd, int cmd, ...) {
    l_warn("fcntl(%i, %i, ...): not implemented", fd, cmd);
    return 0;
}

int ioctl_soloader(int fd, int request, ...) {
    l_warn("ioctl(%i, %i, ...): not implemented", fd, request);
    return 0;
}

int fsync_soloader(int fd) {
    int ret = fsync(fd);
    l_debug("fsync(%i): %i", fd, ret);
    return ret;
}

/* ------------------------------------------------------------------------- */
/* Path-translating wrappers for the remaining POSIX file functions.         */
/* The game is given Android-style absolute paths (/data/data/<pkg>/...),    */
/* exactly like on a phone, so every function that takes a path must map     */
/* them to ux0:data/earntodie2/... via paths_rewrite().                       */
/* ------------------------------------------------------------------------- */

#include <utime.h>

#define REWRITE(p) char _rp_##p[1024]; p = paths_rewrite(p, _rp_##p, sizeof(_rp_##p))

int access_soloader(const char *path, int mode) {
    REWRITE(path);
    int ret = access(path, mode);
    l_debug("access(%s, %i): %i", path, mode, ret);
    return ret;
}

int mkdir_soloader(const char *path, mode_t mode) {
    REWRITE(path);
    int ret = mkdir(path, mode);
    l_debug("mkdir(%s): %i", path, ret);
    return ret;
}

int rmdir_soloader(const char *path) {
    REWRITE(path);
    return rmdir(path);
}

int unlink_soloader(const char *path) {
    REWRITE(path);
    return unlink(path);
}

int remove_soloader(const char *path) {
    REWRITE(path);
    return remove(path);
}

int rename_soloader(const char *from, const char *to) {
    REWRITE(from);
    REWRITE(to);
    /* sceIoRename fails if the destination exists; POSIX rename replaces it. */
    remove(to);
    int ret = rename(from, to);
    l_debug("rename(%s, %s): %i", from, to, ret);
    return ret;
}

int truncate_soloader(const char *path, off_t len) {
    REWRITE(path);
    return truncate(path, len);
}

int utime_soloader(const char *path, const struct utimbuf *times) {
    REWRITE(path);
    return utime(path, times);
}

/* No symlinks on the Vita: lstat == stat, including the bionic struct conversion
 * (newlib's struct stat layout differs from bionic's). */
int lstat_soloader(const char *path, stat64_bionic *buf) {
    return stat_soloader(path, buf);
}
