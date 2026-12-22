#ifndef NFH2_LIBC_EXT_H
#define NFH2_LIBC_EXT_H
#include <stdarg.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int vsnprintf_soloader(char *s, size_t n, const char *fmt, va_list ap);
int vsprintf_soloader(char *s, const char *fmt, va_list ap);
int vasprintf_soloader(char **s, const char *fmt, va_list ap);
int snprintf_soloader(char *s, size_t n, const char *fmt, ...);
int sprintf_soloader(char *s, const char *fmt, ...);
void log_stack_trace(void);
void *malloc_soloader(size_t n);
void *calloc_soloader(size_t a, size_t b);
void *realloc_soloader(void *o, size_t n);
void *memalign_soloader(size_t a, size_t n);
#ifdef __cplusplus
}
#endif
#endif
