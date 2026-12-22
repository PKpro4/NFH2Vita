#ifndef NFH2_CRASHLOG_H
#define NFH2_CRASHLOG_H

/* Registers kubridge data/prefetch abort handlers that log the crash to log.txt.
 * No-op warning in the Vita3K build. */
void crashlog_install(void);

#endif
