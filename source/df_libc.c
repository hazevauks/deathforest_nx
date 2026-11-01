/* df_libc.c -- the bionic functions Unity 6's libraries import and the runtime
 * has not got. Most of them are libMonoPosixHelper's and libmono-native's, wrappers
 * over system calls the game never reaches; those answer as a system without the
 * feature would. The ones that matter have a word on why. MIT.
 */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <time.h>

#include "bionic.h"
#include "bionic_io.h"
#include "imports.h"
#include "util.h"

void *b_mmap(void *addr, size_t len, int prot, int flags, int fd, b_off_t off);
int b_stat(const char *path, struct b_stat *out);
int b_lstat(const char *path, struct b_stat *out);
int b_mkdir(const char *path, b_mode_t mode);
int b_pipe(int fds[2]);
ssize_t b_write(int fd, const void *buf, size_t n);
int b_ftruncate(int fd, b_off_t len);
int b_strerror_r(int e, char *buf, size_t n);
int b___android_log_write(int prio, const char *tag, const char *text);
int b_fseek(void *fp, long off, int whence);
long b_ftell(void *fp);
struct b_passwd *b_getpwuid(b_uid_t uid);
int b_clock_gettime(int clk, struct b_timespec *ts);
int b_pthread_cond_timedwait(b_pthread_cond_t *c, b_pthread_mutex_t *m, const struct b_timespec *abstime);
int b_pthread_cond_timedwait_monotonic(b_pthread_cond_t *c, b_pthread_mutex_t *m, const struct b_timespec *abstime);

static int no_such_call(void) {
  b_set_errno(L_ENOSYS);
  return -1;
}
static int no_attr(void) {
  b_set_errno(L_EOPNOTSUPP);
  return -1;
}

/* ------------------------------------------------------------ stdin and co. */
/* bionic's __sF, as API 23 and up names it. */
void *b_stdout = &b___sF[B_FILE_SIZE];
void *b_stderr = &b___sF[2 * B_FILE_SIZE];

int b_fileno(void *fp) {
  const unsigned char *p = fp;
  if (p == &b___sF[0])
    return 0;
  if (p == &b___sF[B_FILE_SIZE])
    return 1;
  if (p == &b___sF[2 * B_FILE_SIZE])
    return 2;
  return fileno((FILE *)fp);
}
void b_rewind(void *fp) { b_fseek(fp, 0, 0); }
int b_fgetpos(void *fp, long *pos) {
  *pos = b_ftell(fp);
  return *pos < 0 ? -1 : 0;
}
int b_fsetpos(void *fp, const long *pos) { return b_fseek(fp, *pos, 0); }

/* -------------------------------------------------------- fortify's checks */
char *b___strchr_chk(const char *s, int c, size_t n) { return strchr(s, c); }
char *b___strrchr_chk(const char *s, int c, size_t n) { return strrchr(s, c); }
char *b___strcpy_chk(char *d, const char *s, size_t n) { return strcpy(d, s); }
size_t b___strlcpy_chk(char *d, const char *s, size_t n, size_t dn) { return strlcpy(d, s, n); }
size_t b___strlen_chk(const char *s, size_t n) { return strlen(s); }
int b___vsprintf_chk(char *d, int flags, size_t dn, const char *fmt, va_list ap) {
  return b_vsnprintf(d, dn > 0x7fffffffu ? 0x7fffffffu : dn, fmt, ap);
}
int b___open_2(const char *path, int flags) { return b_open(path, flags); }
/* Mono maps its code with this name too: PROT_EXEC must reach the JIT arena. */
void *b___mmap2(void *addr, size_t len, int prot, int flags, int fd, size_t pgoff) {
  return b_mmap(addr, len, prot, flags, fd, (b_off_t)(pgoff << 12));
}

/* ------------------------------------------------------------- misc bionic */
int b___android_log_buf_write(int buf, int prio, const char *tag, const char *text) {
  return b___android_log_write(prio, tag, text);
}
char *b___gnu_strerror_r(int e, char *buf, size_t n) {
  b_strerror_r(e, buf, n);
  return buf;
}
int b___register_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void), void *dso) { return 0; }
const void *b___system_property_find(const char *name) { return NULL; }
int b___system_property_read(const void *pi, char *name, char *value) {
  if (value)
    value[0] = 0;
  return 0;
}
/* SIGRTMIN and SIGRTMAX, for Mono's search of a free signal. Weak imports: left
 * NULL, Mono's first call would jump there. */
int b___libc_current_sigrtmin(void) { return 34; }
int b___libc_current_sigrtmax(void) { return 64; }
const char *const b_sys_signame[65] = {
    "NULL", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV", "USR2",
    "PIPE", "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU", "URG", "XCPU", "XFSZ",
    "VTALRM", "PROF", "WINCH", "IO", "PWR", "SYS",
};
void b_psignal(int sig, const char *s) {}
void b_vsyslog(int prio, const char *fmt, va_list ap) {}

/* ------------------------------------------------------------------- files */
int b_creat(const char *path, b_mode_t mode) { return b_open(path, L_O_CREAT | L_O_WRONLY | L_O_TRUNC, mode); }
int b_ftruncate64(int fd, b_off64_t len) { return b_ftruncate(fd, (b_off_t)len); }
int b_futimens(int fd, const void *times) { return 0; }
int b_utimes(const char *path, const void *times) { return 0; }
int b_fstatat(int dirfd, const char *path, struct b_stat *st, int flags) {
  const int L_AT_FDCWD = -100, L_AT_SYMLINK_NOFOLLOW = 0x100;
  if (dirfd != L_AT_FDCWD && path[0] != '/')
    return no_such_call();
  return flags & L_AT_SYMLINK_NOFOLLOW ? b_lstat(path, st) : b_stat(path, st);
}
int b_fstatvfs(int fd, void *buf) { return no_such_call(); }
long b_fpathconf(int fd, int name) { return no_such_call(); }
void b_sync(void) {}
int b_msync(void *a, size_t n, int fl) { return 0; }
int b_mlock(const void *a, size_t n) { return 0; }
int b_munlock(const void *a, size_t n) { return 0; }
int b_mincore(void *a, size_t n, unsigned char *vec) { return no_such_call(); }
int b_pipe2(int fds[2], int flags) { return b_pipe(fds); }
ssize_t b_pread64(int fd, void *buf, size_t n, b_off64_t off) { return (ssize_t)b_pread_all(fd, buf, n, off); }
/* Not atomic with another thread's writes to the same fd; nothing here does that. */
ssize_t b_pwrite64(int fd, const void *buf, size_t n, b_off64_t off) {
  const b_off64_t was = b_lseek64(fd, 0, 1);
  if (was < 0 || b_lseek64(fd, off, 0) < 0)
    return -1;
  ssize_t w = b_write(fd, buf, n);
  b_lseek64(fd, was, 0);
  return w;
}
ssize_t b_pwrite(int fd, const void *buf, size_t n, b_off_t off) { return b_pwrite64(fd, buf, n, off); }
struct b_iovec {
  void *base;
  size_t len;
};
ssize_t b_readv(int fd, const struct b_iovec *iov, int n) {
  ssize_t total = 0;
  for (int i = 0; i < n; i++) {
    ssize_t r = b_read(fd, iov[i].base, iov[i].len);
    if (r < 0)
      return total ? total : -1;
    total += r;
    if ((size_t)r < iov[i].len)
      break;
  }
  return total;
}
char *b_mkdtemp(char *tmpl) {
  size_t n = strlen(tmpl);
  if (n < 6 || strcmp(tmpl + n - 6, "XXXXXX")) {
    b_set_errno(L_EINVAL);
    return NULL;
  }
  static const char k[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  for (int tries = 0; tries < 64; tries++) {
    u64 r;
    randomGet(&r, sizeof r);
    for (int i = 0; i < 6; i++, r >>= 5)
      tmpl[n - 6 + i] = k[(r & 31) % (sizeof k - 1)];
    if (b_mkdir(tmpl, 0700) == 0)
      return tmpl;
  }
  return NULL;
}
int b_mkstemps(char *tmpl, int suffix) { return no_such_call(); }
/* opendir's handle starts with the DIR (bionic_io.c). */
void b_rewinddir(void *h) {
  if (h)
    rewinddir(*(DIR **)h);
}
int b_ttyname_r(int fd, char *buf, size_t n) { return L_ENOTTY; }

/* extended attributes: none */
ssize_t b_getxattr(const char *p, const char *n, void *v, size_t s) { return no_attr(); }
ssize_t b_lgetxattr(const char *p, const char *n, void *v, size_t s) { return no_attr(); }
ssize_t b_fgetxattr(int f, const char *n, void *v, size_t s) { return no_attr(); }
int b_setxattr(const char *p, const char *n, const void *v, size_t s, int fl) { return no_attr(); }
int b_lsetxattr(const char *p, const char *n, const void *v, size_t s, int fl) { return no_attr(); }
int b_fsetxattr(int f, const char *n, const void *v, size_t s, int fl) { return no_attr(); }
ssize_t b_listxattr(const char *p, char *l, size_t s) { return no_attr(); }
ssize_t b_llistxattr(const char *p, char *l, size_t s) { return no_attr(); }
ssize_t b_flistxattr(int f, char *l, size_t s) { return no_attr(); }
int b_removexattr(const char *p, const char *n) { return no_attr(); }
int b_lremovexattr(const char *p, const char *n) { return no_attr(); }
int b_fremovexattr(int f, const char *n) { return no_attr(); }

int b_inotify_init(void) { return no_such_call(); }
int b_inotify_add_watch(int fd, const char *p, uint32_t m) { return no_such_call(); }
int b_inotify_rm_watch(int fd, int wd) { return no_such_call(); }

/* ---------------------------------------------------------------- processes */
int b_execvp(const char *f, char *const argv[]) { return no_such_call(); }
int b_seteuid(b_uid_t u) { return 0; }
int b_setgroups(size_t n, const b_gid_t *g) { return 0; }
int b_setpgid(b_pid_t p, b_pid_t g) { return 0; }
int b_settimeofday(const struct b_timeval *t, const void *z) {
  b_set_errno(L_EPERM);
  return -1;
}
ssize_t b_process_vm_readv(b_pid_t p, const void *l, unsigned long ln, const void *r, unsigned long rn,
                           unsigned long fl) {
  return no_such_call();
}
int b_sigaltstack(const void *ss, void *old) { return 0; }
int b_sched_getcpu(void) { return (int)svcGetCurrentProcessorNumber(); }
int b_sched_setaffinity(b_pid_t p, size_t n, const void *mask) { return 0; }
/* Mono's w32socket and PosixHelper only. */
int b_socketpair(int d, int t, int proto, int fds[2]) {
  b_set_errno(L_EAFNOSUPPORT);
  return -1;
}
void *b_getprotobyname(const char *name) { return NULL; }
unsigned b_if_nametoindex(const char *name) { return 0; }
int b_getpwuid_r(b_uid_t uid, struct b_passwd *pw, char *buf, size_t n, struct b_passwd **out) {
  *pw = *b_getpwuid(uid);
  *out = pw;
  return 0;
}
int b_clock_nanosleep(int clk, int flags, const struct b_timespec *req, struct b_timespec *rem) {
  const int L_TIMER_ABSTIME = 1;
  s64 ns = (s64)req->tv_sec * 1000000000ll + req->tv_nsec;
  if (flags & L_TIMER_ABSTIME) {
    struct b_timespec now;
    b_clock_gettime(clk, &now);
    ns -= (s64)now.tv_sec * 1000000000ll + now.tv_nsec;
  }
  if (ns > 0)
    svcSleepThread(ns);
  return 0;
}

/* ----------------------------------------------------- EGL, the one left out */
unsigned b_eglSurfaceAttrib(void *d, void *s, int attr, int value) { return 1; }

/* ------------------------------------------------------------------ pthreads */
int b_pthread_condattr_setclock(int32_t *a, int clk) { return 0; }

/* A condition set up with pthread_condattr_setclock(CLOCK_MONOTONIC) waits until
 * a time on that clock. bionic keeps the choice in the condition's one word,
 * where the runtime keeps its counter, and the two clocks cannot be mistaken for
 * each other: this one counts from the start of the program, the other from 1970. */
static int cond_timedwait(b_pthread_cond_t *c, b_pthread_mutex_t *m, const struct b_timespec *abstime) {
  if (abstime && abstime->tv_sec < 1000000000)
    return b_pthread_cond_timedwait_monotonic(c, m, abstime);
  return b_pthread_cond_timedwait(c, m, abstime);
}

/* libunity carries its libraries' short names ("monobdwgc-2.0", "libmono-native"),
 * and the runtime's dlopen knows a module by its file name. */
void *b_dlopen(const char *name, int flags);

static void *short_name_dlopen(const char *name, int flags) {
  void *h = b_dlopen(name, flags);
  if (h || !name || strstr(name, ".so"))
    return h;
  const char *base = strrchr(name, '/') ? strrchr(name, '/') + 1 : name;
  char full[128];
  snprintf(full, sizeof full, "%s%s.so", strncmp(base, "lib", 3) ? "lib" : "", base);
  return b_dlopen(full, flags);
}

const DynLibFunction port_imports[] = {
    {"pthread_cond_timedwait", (uintptr_t)cond_timedwait},
    {"dlopen", (uintptr_t)short_name_dlopen},
};
const int port_imports_count = sizeof port_imports / sizeof port_imports[0];
