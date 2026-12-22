/*
 * Earn to Die 2 — PS Vita so-loader port.
 * Missing bionic/newlib boundary helpers (Phase 2).
 */
#include "reimpl/missing.h"
#include "reimpl/pthr.h"
#include "config.h"

#include <errno.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/time.h>

#include "utils/logger.h"

/* ---- fortified (chk) variants ---- */
char *__strchr_chk(const char *s, int c, size_t slen) {
    (void) slen;
    return strchr(s, c);
}

size_t __strlen_chk(const char *s, size_t slen) {
    (void) slen;
    return strlen(s);
}

char *__strrchr_chk(const char *s, int c, size_t slen) {
    (void) slen;
    return strrchr(s, c);
}

/* ---- C++ thread-local destructors (libc++_shared imports this) ---- */
struct tls_dtor_node {
    void (*dtor)(void *);
    void *obj;
    void *dso;
    struct tls_dtor_node *next;
};

static pthread_key_t tls_key;
static pthread_once_t tls_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t tls_lock = PTHREAD_MUTEX_INITIALIZER;

static void tls_run_dtors(void *p) {
    struct tls_dtor_node *n = (struct tls_dtor_node *) p;
    while (n) {
        struct tls_dtor_node *next = n->next;
        if (n->dtor)
            n->dtor(n->obj);
        free(n);
        n = next;
    }
}

static void tls_key_init(void) {
    if (pthread_key_create(&tls_key, tls_run_dtors) != 0)
        l_warn("tls_key_create failed");
}

int __cxa_thread_atexit_impl(void (*dtor)(void *), void *obj, void *dso_handle) {
    if (!dtor)
        return 0;
    pthread_once(&tls_once, tls_key_init);
    struct tls_dtor_node *n = malloc(sizeof(*n));
    if (!n)
        return -1;
    n->dtor = dtor;
    n->obj = obj;
    n->dso = dso_handle;
    pthread_mutex_lock(&tls_lock);
    n->next = (struct tls_dtor_node *) pthread_getspecific(tls_key);
    pthread_setspecific(tls_key, n);
    pthread_mutex_unlock(&tls_lock);
    return 0;
}

/* ---- process / misc stubs ---- */
unsigned int alarm(unsigned int seconds) {
    (void) seconds;
    return 0;
}

int dladdr(const void *addr, void *info) {
    (void) addr;
    (void) info;
    return 0;
}

int dup2(int oldfd, int newfd) {
    if (oldfd == newfd)
        return newfd;
    errno = ENOSYS;
    return -1;
}

int execl(const char *path, const char *arg, ...) {
    (void) path;
    (void) arg;
    errno = ENOSYS;
    return -1;
}

unsigned int if_nametoindex(const char *ifname) {
    (void) ifname;
    return 0;
}

int mlock(const void *addr, size_t len) {
    (void) addr;
    (void) len;
    return 0;
}

int mprotect(void *addr, size_t len, int prot) {
    (void) addr;
    (void) len;
    (void) prot;
    return 0;
}

/* bionic's struct sysinfo (32-bit ARM). totalram/freeram report the low-end
 * profile so the game keeps the library_me asset tier. */
struct bionic_sysinfo {
    long uptime;
    unsigned long loads[3];
    unsigned long totalram;
    unsigned long freeram;
    unsigned long sharedram;
    unsigned long bufferram;
    unsigned long totalswap;
    unsigned long freeswap;
    unsigned short procs;
    unsigned long totalhigh;
    unsigned long freehigh;
    unsigned int mem_unit;
    char _pad[20 - 2 * sizeof(unsigned long) - sizeof(unsigned int)];
};

int sysinfo(void *info) {
    if (!info)
        return -1;
    struct bionic_sysinfo *si = (struct bionic_sysinfo *) info;
    memset(si, 0, sizeof(*si));
    si->uptime = 3600;
    si->totalram = 512UL * 1024 * 1024;
    si->freeram = 256UL * 1024 * 1024;
    si->totalswap = 0;
    si->procs = 1;
    si->mem_unit = 1;
    return 0;
}

/* ---- sigsetjmp / siglongjmp ----
 * Bionic arm32 sigjmp_buf is 65 longs (260 bytes); newlib's jmp_buf is
 * 20 long long (160 bytes), so storing a newlib context inside the caller's
 * bionic buffer is safe. The signal mask is not saved/restored. */
/* sigsetjmp must run in the caller's frame, so it is a tail jump. */
__asm__(".text\n.arm\n.align 2\n.global sigsetjmp\n.type sigsetjmp, %function\n"
        "sigsetjmp: ldr pc, =setjmp\n.ltorg\n.size sigsetjmp, .-sigsetjmp\n");
extern int sigsetjmp(void *env, int savemask);

void siglongjmp(void *env, int val) {
    jmp_buf *b = (jmp_buf *) env;
    longjmp(*b, val);
}

/* ------------------------------------------------------------------------- */
/* NFH2 Phase 2: bionic/newlib boundary helpers                              */
/* ------------------------------------------------------------------------- */

#include <sys/types.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <math.h>


static int g_h_errno;
int *__get_h_errno(void) {
    return &g_h_errno;
}

/* Mono's compiler emits these around pthread cancellation points. The Vita
 * has no POSIX cancellation, so the cleanup chain is deliberately flat. */
void __pthread_cleanup_push(void *func, void *arg) {
    (void) func;
    (void) arg;
}
void __pthread_cleanup_pop(int execute) {
    (void) execute;
}

int epoll_create(int size) {
    (void) size;
    l_debug("epoll_create(%d): ENOSYS", size);
    errno = ENOSYS;
    return -1;
}
int epoll_ctl(int epfd, int op, int fd, void *event) {
    (void) epfd; (void) op; (void) fd; (void) event;
    errno = ENOSYS;
    return -1;
}
int epoll_wait(int epfd, void *events, int maxevents, int timeout) {
    (void) epfd; (void) events; (void) maxevents; (void) timeout;
    errno = ENOSYS;
    return -1;
}

int getdtablesize(void) {
    return 64;
}
int getresuid(uid_t *ruid, uid_t *euid, uid_t *suid) {
    if (ruid) *ruid = 0;
    if (euid) *euid = 0;
    if (suid) *suid = 0;
    return 0;
}
int setresuid(uid_t ruid, uid_t euid, uid_t suid) {
    (void) ruid; (void) euid; (void) suid;
    return 0;
}
int gettid(void) {
    return (int) sceKernelGetThreadId();
}
int madvise(void *addr, size_t length, int advice) {
    (void) addr; (void) length; (void) advice;
    return 0;
}
void *mremap(void *old_address, size_t old_size, size_t new_size, int flags, ...) {
    (void) old_size; (void) new_size; (void) flags;
    l_warn("mremap(%p): returning the old mapping unchanged", old_address);
    return old_address;
}
FILE *popen(const char *command, const char *type) {
    l_warn("popen(%s, %s): not supported", command ? command : "(null)",
           type ? type : "(null)");
    return NULL;
}
int pclose(FILE *stream) {
    (void) stream;
    errno = ENOSYS;
    return -1;
}
int pthread_getattr_np(pthread_t thread, pthread_attr_t *attr) {
    (void) thread; (void) attr;
    return ENOSYS;
}
ssize_t readlink(const char *path, char *buf, size_t bufsiz) {
    static const char fake_exe[] = "ux0:data/nfh2/eboot.bin";
    if (!path || !buf || bufsiz == 0) {
        errno = EINVAL;
        return -1;
    }
    if (strcmp(path, "/proc/self/exe") != 0) {
        l_debug("readlink(%s): ENOENT", path);
        errno = ENOENT;
        return -1;
    }
    size_t n = sizeof(fake_exe) - 1;
    if (n > bufsiz) n = bufsiz;
    memcpy(buf, fake_exe, n);
    l_debug("readlink(/proc/self/exe) -> %s", fake_exe);
    return (ssize_t) n;
}
ssize_t sendfile(int out_fd, int in_fd, off_t *offset, size_t count) {
    (void) out_fd; (void) in_fd; (void) offset; (void) count;
    errno = ENOSYS;
    return -1;
}
int setitimer(int which, const struct itimerval *restrict new_value,
              struct itimerval *restrict old_value) {
    (void) which; (void) new_value; (void) old_value;
    return 0;
}
int sigprocmask(int how, const sigset_t *set, sigset_t *oldset) {
    (void) how; (void) set; (void) oldset;
    l_debug("sigprocmask: record-only on Vita");
    return 0;
}
int sigsuspend(const sigset_t *mask) {
    (void) mask;
    errno = EINTR;
    return -1;
}
int clearerr_soloader(FILE *stream) {
    clearerr(stream);
    return 0;
}
int flock(int fd, int operation) {
    (void) fd; (void) operation;
    return 0;
}
int ptrace(int request, int pid, void *addr, void *data) {
    (void) request; (void) pid; (void) addr; (void) data;
    errno = ENOSYS;
    return -1;
}
ssize_t writev_soloader(int fd, const void *iov, int iovcnt) {
    typedef struct { void *iov_base; size_t iov_len; } nfh2_iovec;
    const nfh2_iovec *v = (const nfh2_iovec *) iov;
    ssize_t total = 0;
    for (int i = 0; i < iovcnt; i++) {
        ssize_t n = write(fd, v[i].iov_base, v[i].iov_len);
        if (n < 0) return total ? total : -1;
        total += n;
    }
    return total;
}
float nfh2_fabsf(float x) { return __builtin_fabsf(x); }
int nfh2_isnan(double x) { return __builtin_isnan(x) ? 1 : 0; }
float nfh2_isfinitef(float x) { return __builtin_isfinite(x) ? 1.0f : 0.0f; }
float nfh2_modff(float x, float *iptr) { return modff(x, iptr); }

/* ------------------------------------------------------------------------- */
/* Extra dynlib table (libmono boundary)                                     */
/* ------------------------------------------------------------------------- */

#include <so_util/so_util.h>
#include <signal.h>
#include <pwd.h>
#include <grp.h>
#include <sys/resource.h>
#include <sys/utsname.h>

extern char **environ;
void _exit(int status);
int execve(const char *path, char *const argv[], char *const envp[]);
int isatty(int fd);

/* Mono's file-helper code checks the process user/home; the Vita has one
 * fixed user in the loader's world. */
static struct passwd g_dummy_pw = {
    (char *) "user", (char *) "x", 0, 0,
    NULL, (char *) "Vita user", (char *) DATA_PATH, (char *) "/bin/sh"
};
struct passwd *getpwuid(uid_t uid) {
    (void) uid;
    return &g_dummy_pw;
}
struct passwd *getpwnam(const char *name) {
    (void) name;
    return &g_dummy_pw;
}
int getpwnam_r(const char *name, struct passwd *pwd, char *buf, size_t buflen,
               struct passwd **result) {
    (void) name; (void) buf; (void) buflen;
    if (pwd) *pwd = g_dummy_pw;
    if (result) *result = pwd ? &g_dummy_pw : NULL;
    return 0;
}

/* GL queries vitaGL does not have. Attribute state is not tracked. */
static void glGetFramebufferAttachmentParameteriv_fake(unsigned target, unsigned att, unsigned pname, int *v) {
    (void) target;
    int color = att != 0x8D00 && att != 0x8D20 && att != 0x1801 && att != 0x1802 && att != 0x821A;
    switch (pname) {
        case 0x8212: case 0x8213: case 0x8214: case 0x8215: *v = color ? 8 : 0; break;
        case 0x8216: *v = color ? 0 : 24; break;       /* DEPTH_SIZE */
        case 0x8217: *v = color ? 0 : 8; break;        /* STENCIL_SIZE */
        case 0x8210: *v = 0x2601; break;               /* COLOR_ENCODING = LINEAR */
        case 0x8211: *v = 0x8C17; break;               /* COMPONENT_TYPE = UNSIGNED_NORMALIZED */
        default: *v = 0; break;
    }
}
static void glGetUniformiv_fake(unsigned prog, int loc, int *v) { (void) prog; (void) loc; *v = 0; }
static void glGetVertexAttrib_fake(unsigned i, unsigned pname, int *v) { (void) i; (void) pname; *v = 0; }

so_default_dynlib nfh2_missing_dynlib[] = {
    /* Boehm scans [__data_start, _end): both must lie in libmono, so
     * so_loader.c fills these in once libmono is mapped. */
    { "__data_start", 0 },
    { "data_start", 0 },
    { "glGetFramebufferAttachmentParameteriv", (uintptr_t) &glGetFramebufferAttachmentParameteriv_fake },
    { "glGetUniformiv", (uintptr_t) &glGetUniformiv_fake },
    { "glGetVertexAttribfv", (uintptr_t) &glGetVertexAttrib_fake },
    { "glGetVertexAttribiv", (uintptr_t) &glGetVertexAttrib_fake },
    { "glGetVertexAttribPointerv", (uintptr_t) &glGetVertexAttrib_fake },
    { "__get_h_errno", (uintptr_t) &__get_h_errno },
    { "__pthread_cleanup_pop", (uintptr_t) &__pthread_cleanup_pop },
    { "__pthread_cleanup_push", (uintptr_t) &__pthread_cleanup_push },
    { "_exit", (uintptr_t) &_exit },
    { "div", (uintptr_t) &div },
    { "environ", (uintptr_t) &environ },
    { "epoll_create", (uintptr_t) &epoll_create },
    { "epoll_ctl", (uintptr_t) &epoll_ctl },
    { "epoll_wait", (uintptr_t) &epoll_wait },
    { "execve", (uintptr_t) &execve },
    { "getdtablesize", (uintptr_t) &getdtablesize },
    { "getgrgid", (uintptr_t) &getgrgid },
    { "getgrnam", (uintptr_t) &getgrnam },
    { "getpriority", (uintptr_t) &getpriority },
    { "getpwnam", (uintptr_t) &getpwnam },
    { "getresuid", (uintptr_t) &getresuid },
    { "getrusage", (uintptr_t) &getrusage },
    { "gettid", (uintptr_t) &gettid },
    { "isatty", (uintptr_t) &isatty },
    { "madvise", (uintptr_t) &madvise },
    { "mremap", (uintptr_t) &mremap },
    { "pclose", (uintptr_t) &pclose },
    { "popen", (uintptr_t) &popen },
    { "pthread_attr_getdetachstate", (uintptr_t) &pthread_attr_getdetachstate_bionic },
    { "pthread_attr_getstack", (uintptr_t) &pthread_attr_getstack_bionic },
    { "pthread_getattr_np", (uintptr_t) &pthread_getattr_np_bionic },
    { "readlink", (uintptr_t) &readlink },
    { "sendfile", (uintptr_t) &sendfile },
    { "setitimer", (uintptr_t) &setitimer },
    { "setpriority", (uintptr_t) &setpriority },
    { "setresuid", (uintptr_t) &setresuid },
    { "sigprocmask", (uintptr_t) &sigprocmask },
    { "sigsuspend", (uintptr_t) &sigsuspend },
    { "tkill", (uintptr_t) &tkill_soloader },
    { "uname", (uintptr_t) &uname },
    { "unsetenv", (uintptr_t) &unsetenv },
};

const int nfh2_missing_dynlib_count =
    (int) (sizeof(nfh2_missing_dynlib) / sizeof(nfh2_missing_dynlib[0]));

void nfh2_set_data_start(uintptr_t addr) {
    nfh2_missing_dynlib[0].func = addr;
    nfh2_missing_dynlib[1].func = addr;
}

/* C++ exception tables of every module, including the loader itself (this
 * strong definition replaces the unwinder's own lookup). */
extern char __exidx_start[], __exidx_end[];
extern so_module so_mod_mono, so_mod_unity;
void *__gnu_Unwind_Find_exidx(void *pc, int *count) {
    so_module *mods[2] = { &so_mod_mono, &so_mod_unity };
    uintptr_t a = (uintptr_t) pc;
    for (int i = 0; i < 2; i++) {
        if (mods[i]->text_size && a >= mods[i]->text_base &&
            a < mods[i]->text_base + mods[i]->text_size) {
            *count = (int) (mods[i]->exidx_size / 8);
            return (void *) mods[i]->exidx_base;
        }
    }
    *count = (int) ((__exidx_end - __exidx_start) / 8);
    return __exidx_start;
}

#ifdef NFH2_VITA3K
size_t __real_strlen(const char *s);
size_t __wrap_strlen(const char *s) {
    if ((uintptr_t) s < 0x1000) {
        l_error("strlen(%p) from %p", s, __builtin_return_address(0));
        return 0;
    }
    return __real_strlen(s);
}
#endif
