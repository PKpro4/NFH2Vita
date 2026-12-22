#ifndef NFH2_GLTRACE_H
#define NFH2_GLTRACE_H
#include <stdint.h>
#ifdef NFH2_VITA3K
uintptr_t gltrace_wrap(const char *name, uintptr_t fn);
void gltrace_frame(unsigned frame);
void gltrace_before_swap(void);
void gltrace_init_test(void);
void gltrace_shader(unsigned id, const char *src);
char *gltrace_shader_override(unsigned id);
#else
#define gltrace_wrap(name, fn) (fn)
#define gltrace_frame(frame) ((void) 0)
#define gltrace_before_swap() ((void) 0)
#define gltrace_init_test() ((void) 0)
#define gltrace_shader(id, src) ((void) 0)
#define gltrace_shader_override(id) ((char *) 0)
#endif
#endif
