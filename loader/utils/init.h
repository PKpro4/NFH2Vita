/*
 * @file  init.h
 * @brief Loader startup: logging, directories, kernel checks, crash logger.
 */

#ifndef NFH2_INIT_H
#define NFH2_INIT_H

#ifdef __cplusplus
extern "C" {
#endif

/* First call of main(): opens a fresh log.txt, creates the data folders,
 * checks kubridge / libshacccg and registers the crash logger. */
void soloader_init_all(void);

#ifdef __cplusplus
};
#endif

#endif /* NFH2_INIT_H */
