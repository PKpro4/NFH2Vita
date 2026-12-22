/*
 * Neighbours from Hell: Season 2 — PS Vita loader.
 * JIT code pool for Mono.
 *
 * Mono allocates its JIT code pages with mmap(PROT_EXEC). On the Vita there
 * is no page-level permission model for newlib mmap(), so the loader hands
 * out chunks of one pre-allocated executable pool instead. On hardware the
 * pool is created with kuKernelAllocMemBlock and marked RWX through
 * kuKernelMemProtect; the Vita3K build uses ordinary heap memory.
 */
#ifndef NFH2_JIT_H
#define NFH2_JIT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Allocates the pool (idempotent). Returns 0 on success, -1 on failure. */
int jit_pool_init(size_t size);

/* Returns a 16-byte aligned chunk from the pool, or NULL when exhausted. */
void *jit_pool_alloc(size_t size);

/* 1 when the pointer belongs to the pool. */
int jit_pool_contains(const void *ptr);

/* Bytes handed out so far, and capacity. */
size_t jit_pool_used(void);
size_t jit_pool_size(void);

#ifdef __cplusplus
}
#endif

#endif /* NFH2_JIT_H */
