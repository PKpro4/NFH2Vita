/*
 * Neighbours from Hell: Season 2 — PS Vita so-loader port.
 * Missing bionic/newlib boundary helpers (Phase 2).
 */
#ifndef NFH2_REIMPL_MISSING_H
#define NFH2_REIMPL_MISSING_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <pthread.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/types.h>
#include <so_util/so_util.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- fortified (chk) variants ---- */
void *__memcpy_chk(void *dst, const void *src, size_t len, size_t dstlen);
char *__strcat_chk(char *dst, const char *src, size_t dstlen);
char *__strcpy_chk(char *dst, const char *src, size_t dstlen);
int __vsnprintf_chk(char *s, size_t maxlen, int flag, size_t slen,
                    const char *fmt, __builtin_va_list ap);
int __vsprintf_chk(char *s, int flag, size_t slen, const char *fmt,
                   __builtin_va_list ap);
char *__strchr_chk(const char *s, int c, size_t slen);
size_t __strlen_chk(const char *s, size_t slen);
char *__strrchr_chk(const char *s, int c, size_t slen);

/* ---- C++ TLS destructors ---- */
int __cxa_thread_atexit_impl(void (*dtor)(void *), void *obj, void *dso_handle);

/* ---- miscellaneous libc gaps ---- */
int dladdr(const void *addr, void *info);
int sysinfo(void *info);
unsigned int if_nametoindex(const char *ifname);
int mlock(const void *addr, size_t len);
int mprotect(void *addr, size_t len, int prot);
int dup2(int oldfd, int newfd);
int execl(const char *path, const char *arg, ...);
struct passwd *getpwuid(uid_t uid);

/* ---- sigsetjmp / siglongjmp (bionic-sized buffers) ---- */
int sigsetjmp(void *env, int savemask);
void siglongjmp(void *env, int val);

/* ---- bionic boundary helpers used by libmono.so ---- */
extern char __nfh2_data_start[];
extern char __nfh2_data_start2[];
extern so_default_dynlib nfh2_missing_dynlib[];
extern const int nfh2_missing_dynlib_count;

int *__get_h_errno(void);
void __pthread_cleanup_push(void *func, void *arg);
void __pthread_cleanup_pop(int execute);

int epoll_create(int size);
int epoll_ctl(int epfd, int op, int fd, void *event);
int epoll_wait(int epfd, void *events, int maxevents, int timeout);

int getdtablesize(void);
int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid);
int setresuid(uid_t ruid, uid_t euid, uid_t suid);
int gettid(void);
int madvise(void *addr, size_t length, int advice);
void *mremap(void *old_address, size_t old_size, size_t new_size, int flags, ...);
FILE *popen(const char *command, const char *type);
int pclose(FILE *stream);
int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr);
int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *detachstate);
int pthread_attr_getstack(const pthread_attr_t *attr, void **stackaddr, size_t *stacksize);
int pthread_attr_getdetachstate_bionic(void *attr, int *detachstate);
int pthread_attr_getstack_bionic(void *attr, void **stackaddr, size_t *stacksize);
int pthread_getattr_np_bionic(pthread_t thread, void *attr);
ssize_t readlink(const char *path, char *buf, size_t bufsiz);
ssize_t sendfile(int out_fd, int in_fd, off_t *offset, size_t count);
int setitimer(int which, const struct itimerval *restrict new_value,
              struct itimerval *restrict old_value);
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset);
int sigsuspend(const sigset_t *mask);
int tkill(pid_t tid, int sig);
int unsetenv_noop(const char *name);
int clearerr_soloader(FILE *stream);
int flock(int fd, int operation);
int ptrace(int request, int pid, void *addr, void *data);
ssize_t writev_soloader(int fd, const void *iov, int iovcnt);
float nfh2_fabsf(float x);
int nfh2_isnan(double x);
float nfh2_isfinitef(float x);
float nfh2_modff(float x, float *iptr);
double nfh2_div(int numer, int denom);

#ifdef __cplusplus
}
#endif

#endif /* NFH2_REIMPL_MISSING_H */
