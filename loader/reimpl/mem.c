/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * Memory-related bionic wrappers: mmap/munmap over the JIT pool or heap.
 */
#include "reimpl/mem.h"
#include "reimpl/jit.h"
#include "config.h"
#include "utils/logger.h"

#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <unistd.h>
#ifndef PROT_NONE
#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#endif
#include <psp2/kernel/clib.h>

void *sceClibMemclr(void *dst, size_t len) {
    return sceClibMemset(dst, 0, len);
}

/* Mono maps JIT code with PROT_READ|PROT_WRITE|PROT_EXEC. The pool is bump
 * allocated and never recycled; Mono's code manager owns the chunks for the
 * life of the process. */
#define B_MAP_FIXED 0x10
#define B_MAP_ANON  0x20

void *mmap(void *addr, size_t length, int prot, int flags, int fd, off_t offs) {
    if (length == 0)
        return MAP_FAILED;
    /* A non-NULL addr is only a hint (Boehm passes the end of its last block)
     * unless MAP_FIXED is given. */
    if (flags & B_MAP_FIXED) {
        l_warn("mmap(%p, %u, MAP_FIXED): keeping existing memory", addr, (unsigned) length);
        return addr;
    }
    size_t size = (length + 0xfff) & ~(size_t) 0xfff;
    void *p = (prot & PROT_EXEC) ? jit_pool_alloc(size) : memalign(4096, size);
    if (!p) {
        l_error("mmap(%u, prot %d): out of memory", (unsigned) length, prot);
        return MAP_FAILED;
    }
    memset(p, 0, size);
    if (!(flags & B_MAP_ANON) && fd >= 0) {
        off_t old = lseek(fd, 0, SEEK_CUR);
        lseek(fd, offs, SEEK_SET);
        size_t got = 0;
        while (got < length) {
            int n = read(fd, (char *) p + got, length - got);
            if (n <= 0) break;
            got += n;
        }
        lseek(fd, old, SEEK_SET);
        l_debug("mmap(fd %d, off 0x%x, %u) -> %p (%u read)", fd, (unsigned) offs,
                (unsigned) length, p, (unsigned) got);
    }
    return p;
}

/* Blocks handed out above are whole; a partial unmap keeps the memory. */
int munmap(void *addr, size_t length) {
    (void) length;
    if (!addr || jit_pool_contains(addr))
        return 0;
    free(addr);
    return 0;
}
