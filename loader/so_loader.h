/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Loading of libmono.so and libunity.so at fixed addresses.
 */
#ifndef NFH2_SO_LOADER_H
#define NFH2_SO_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <so_util/so_util.h>

#ifdef __cplusplus
extern "C" {
#endif

extern so_module so_mod_mono;
extern so_module so_mod_unity;

/* Checks the files the loader needs before touching any game library.
 * Returns 0 when all are present, -1 with a user-facing message otherwise. */
int so_loader_check_files(char *errbuf, size_t errlen);

/* Reads the ELF header of a .so and verifies it is a 32-bit LE ARM DYN. */
int so_loader_check_elf(const char *path, char *errbuf, size_t errlen);

/* Loads libmono at LOAD_ADDR_MONO and libunity at LOAD_ADDR_UNITY, relocates,
 * cross-resolves libunity -> libmono imports, resolves the dynlib table,
 * installs the cacheflush hook (P1), flushes caches and runs init arrays. */
int so_loader_load_and_init(char *errbuf, size_t errlen);

/* Called by libmono's mono_arch_flush_icache through the P1 ARM hook. */
void nfh2_flush_icache(void *code, unsigned int size);

#ifdef __cplusplus
}
#endif

#endif /* NFH2_SO_LOADER_H */
