/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2022      Rinnegatamante
 * Copyright (C) 2022-2024 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

/**
 * @file  io.h
 * @brief Wrappers and implementations for some of the IO functions.
 */

#ifndef SOLOADER_IO_H
#define SOLOADER_IO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdint.h>
#include <sys/dirent.h>
#include <sys/syslimits.h>
#include <sys/fcntl.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

#ifndef DT_DIR
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#define DT_WHT 14
#endif

/* Android (bionic) 32-bit ARM `struct stat` (== stat64), 104 bytes. Uses
 * fixed-width types: newlib's nlink_t/uid_t/gid_t are 16-bit on the Vita, and the
 * old packed definition put st_size at offset 38 instead of 48, so the game read
 * garbage file sizes (SDFont "Can't load font substitutions" -> crash). */
typedef struct stat64_bionic {
    uint64_t st_dev;            /*   0 */
    unsigned char __pad0[4];    /*   8 */
    uint32_t __st_ino;          /*  12 */
    uint32_t st_mode;           /*  16 */
    uint32_t st_nlink;          /*  20 */
    uint32_t st_uid;            /*  24 */
    uint32_t st_gid;            /*  28 */
    uint64_t st_rdev;           /*  32 */
    unsigned char __pad3[4];    /*  40 */
    int64_t st_size;            /*  48 (8-aligned, 4 bytes padding before) */
    uint32_t st_blksize;        /*  56 */
    uint64_t st_blocks;         /*  64 */
    struct { int32_t tv_sec; int32_t tv_nsec; } st_atim; /* 72 */
    struct { int32_t tv_sec; int32_t tv_nsec; } st_mtim; /* 80 */
    struct { int32_t tv_sec; int32_t tv_nsec; } st_ctim; /* 88 */
    uint64_t st_ino;            /*  96 */
} stat64_bionic;

_Static_assert(__builtin_offsetof(stat64_bionic, st_mode) == 16, "bionic stat st_mode");
_Static_assert(__builtin_offsetof(stat64_bionic, st_rdev) == 32, "bionic stat st_rdev");
_Static_assert(__builtin_offsetof(stat64_bionic, st_size) == 48, "bionic stat st_size");
_Static_assert(__builtin_offsetof(stat64_bionic, st_blocks) == 64, "bionic stat st_blocks");
_Static_assert(__builtin_offsetof(stat64_bionic, st_atim) == 72, "bionic stat st_atim");
_Static_assert(__builtin_offsetof(stat64_bionic, st_ino) == 96, "bionic stat st_ino");
_Static_assert(sizeof(stat64_bionic) == 104, "bionic stat size");

typedef struct __attribute__((__packed__)) dirent64_bionic {
    int16_t d_ino; // 2 bytes // offset 0x0
    int64_t d_off; // 8 bytes // offset 0x2
    uint64_t d_reclen; // 8 bytes // 0xA
    unsigned char d_type; // 1 byte // offset 0x12
    char d_name[256]; // 256 bytes // offset 0x13
} dirent64_bionic;

int open_soloader(const char * path, int oflag, ...);

FILE * fopen_soloader(const char * filename, const char * mode);

DIR *opendir_soloader(char *name);

int stat_soloader(const char * path, stat64_bionic * buf);

int fstat_soloader(int fd, stat64_bionic * buf);

struct dirent64_bionic * readdir_soloader(DIR *dir);

int readdir_r_soloader(DIR * dirp, dirent64_bionic * entry,
                       dirent64_bionic ** result);

int close_soloader(int fd);

int fclose_soloader(FILE *f);

int closedir_soloader(DIR *dir);

int fcntl_soloader(int fd, int cmd, ...);

int ioctl_soloader(int fd, int request, ... /* arg */);

int fsync_soloader(int fd);

struct utimbuf;
int access_soloader(const char *path, int mode);
int mkdir_soloader(const char *path, mode_t mode);
int rmdir_soloader(const char *path);
int unlink_soloader(const char *path);
int remove_soloader(const char *path);
int rename_soloader(const char *from, const char *to);
int truncate_soloader(const char *path, off_t len);
int utime_soloader(const char *path, const struct utimbuf *times);
int lstat_soloader(const char *path, stat64_bionic *buf);

#ifdef __cplusplus
};
#endif

#endif // SOLOADER_IO_H
