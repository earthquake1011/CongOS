#pragma once
// CongOS user runtime: system calls, strings, printf, malloc. Everything links statically against this only.
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#define MIN(a, b) ({ __auto_type a_ = (a); __auto_type b_ = (b); a_ < b_ ? a_ : b_; })      // each argument is evaluated once
#define MAX(a, b) ({ __auto_type c_ = (a); __auto_type d_ = (b); c_ > d_ ? c_ : d_; })
#define CLAMP(x, a, b) MIN(MAX(x, a), b)
#define NELEM(a) ((int)(sizeof(a) / sizeof *(a)))
static inline s64 sc(s64 n, s64 a, s64 b, s64 c, s64 d, s64 e, s64 f) {
    register s64 r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f; s64 r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory"); return r;
}
#define SC(n, a, b, c, d, e, f) sc(n, (s64)(a), (s64)(b), (s64)(c), (s64)(d), (s64)(e), (s64)(f))
// Every call returns -errno on failure; there is no errno variable.
enum { O_RDONLY = 0, O_WRONLY = 1, O_RDWR = 2, O_CREAT = 0100, O_EXCL = 0200, O_NOCTTY = 0400, O_TRUNC = 01000, O_APPEND = 02000, O_NONBLOCK = 04000, O_DIRECTORY = 0200000, O_CLOEXEC = 02000000 };
enum { EPERM = 1, ENOENT = 2, EINTR = 4, EIO = 5, EAGAIN = 11, EEXIST = 17, EPIPE = 32, SIGHUP = 1, SIGINT = 2, SIGQUIT = 3, SIGKILL = 9, SIGUSR1 = 10, SIGSEGV = 11, SIGPIPE = 13, SIGTERM = 15, SIGCHLD = 17, SIGCONT = 18, SIGTSTP = 20, SIGTTIN = 21, SIGTTOU = 22, SIGWINCH = 28 };
enum { POLLIN = 1, POLLOUT = 4, POLLERR = 8, POLLHUP = 16, S_MT = 0170000, S_DIR = 0040000, S_REG = 0100000, S_LNK = 0120000, S_CHR = 0020000, S_SOCK = 0140000, S_FIFO = 0010000 };
struct stat { u64 dev, ino, nlink; u32 mode, uid, gid, pad; u64 rdev; s64 size, blksize, blocks, atime, atn, mtime, mtn, ctime, ctn, un[3]; };
struct dirent { u64 ino; s64 off; u16 reclen; u8 type; char name[]; };
struct pollfd { int fd; s16 events, revents; };
struct iovec { void *base; u64 len; };
struct input { u64 sec, usec; u16 type, code; s32 val; };
struct sigact { void (*fn)(int); u64 flags; void (*restorer)(void); u64 mask; };
struct termios { u32 i, o, c, l; u8 line, cc[19]; };
static inline s64 read(int f, void *b, u64 n) { return SC(0, f, b, n, 0, 0, 0); }
static inline s64 write(int f, const void *b, u64 n) { return SC(1, f, b, n, 0, 0, 0); }
static inline int open(const char *p, int fl, int m) { return SC(2, p, fl, m, 0, 0, 0); }
static inline int close(int f) { return SC(3, f, 0, 0, 0, 0, 0); }
static inline int stat(const char *p, struct stat *s) { return SC(4, p, s, 0, 0, 0, 0); }
static inline int fstat(int f, struct stat *s) { return SC(5, f, s, 0, 0, 0, 0); }
static inline int lstat(const char *p, struct stat *s) { return SC(6, p, s, 0, 0, 0, 0); }
static inline int poll(struct pollfd *p, int n, int ms) { return SC(7, p, n, ms, 0, 0, 0); }
static inline s64 lseek(int f, s64 o, int w) { return SC(8, f, o, w, 0, 0, 0); }
static inline void *mmap(void *a, u64 l, int p, int fl, int fd, u64 o) { return (void *)SC(9, a, l, p, fl, fd, o); }
static inline int munmap(void *a, u64 l) { return SC(11, a, l, 0, 0, 0, 0); }
static inline int ioctl(int f, u32 c, void *a) { return SC(16, f, c, a, 0, 0, 0); }
static inline int pipe2(int *f, int fl) { return SC(293, f, fl, 0, 0, 0, 0); }
static inline int dup2(int a, int b) { return SC(33, a, b, 0, 0, 0, 0); }
static inline int getpid(void) { return SC(39, 0, 0, 0, 0, 0, 0); }
static inline int fork(void) { return SC(57, 0, 0, 0, 0, 0, 0); }
static inline int execve(const char *p, char **a, char **e) { return SC(59, p, a, e, 0, 0, 0); }
static inline _Noreturn void exit(int c) { SC(231, c, 0, 0, 0, 0, 0); __builtin_unreachable(); }
static inline int waitpid(int p, int *s, int o) { return SC(61, p, s, o, 0, 0, 0); }
static inline int kill(int p, int s) { return SC(62, p, s, 0, 0, 0, 0); }
static inline int fcntl(int f, int c, s64 a) { return SC(72, f, c, a, 0, 0, 0); }
static inline int ftruncate(int f, u64 n) { return SC(77, f, n, 0, 0, 0, 0); }
static inline s64 getcwd(char *b, u64 n) { return SC(79, b, n, 0, 0, 0, 0); }
static inline int chdir(const char *p) { return SC(80, p, 0, 0, 0, 0, 0); }
static inline int rename(const char *a, const char *b) { return SC(82, a, b, 0, 0, 0, 0); }
static inline int mkdir(const char *p, int m) { return SC(83, p, m, 0, 0, 0, 0); }
static inline int rmdir(const char *p) { return SC(84, p, 0, 0, 0, 0, 0); }
static inline int unlink(const char *p) { return SC(87, p, 0, 0, 0, 0, 0); }
static inline int symlink(const char *t, const char *p) { return SC(88, t, p, 0, 0, 0, 0); }
static inline s64 readlink(const char *p, char *b, u64 n) { return SC(89, p, b, n, 0, 0, 0); }
static inline int chmod(const char *p, int m) { return SC(90, p, m, 0, 0, 0, 0); }
static inline int setpgid(int p, int g) { return SC(109, p, g, 0, 0, 0, 0); }
static inline int setsid(void) { return SC(112, 0, 0, 0, 0, 0, 0); }
static inline s64 getdents(int f, void *b, u64 n) { return SC(217, f, b, n, 0, 0, 0); }
static inline int memfd(const char *n) { return SC(319, n, 1, 0, 0, 0, 0); }
u64 now_ns(void); u64 wall_s(void); s64 tz(void);                  // seconds east of UTC, from /etc/timezone
 void sleep_ms(u64 ms);
int sigaction(int s, void (*fn)(int), int restart);
extern char **environ; char *getenv(const char *); void setenv(const char *, const char *); void unsetenv(const char *);
int execvp(const char *file, char **argv);

void *memset(void *, int, size_t); void *memcpy(void *, const void *, size_t); void *memmove(void *, const void *, size_t); int memcmp(const void *, const void *, size_t);
size_t strlen(const char *); int strcmp(const char *, const char *); int strncmp(const char *, const char *, size_t); char *strchr(const char *, int); char *strrchr(const char *, int); char *strstr(const char *, const char *);
size_t strlcpy(char *, const char *, size_t); size_t strlcat(char *, const char *, size_t); char *strdup(const char *); s64 strtol(const char *, char **, int);
int vsnprintf(char *, size_t, const char *, va_list); int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int dprintf(int fd, const char *, ...) __attribute__((format(printf, 2, 3))); void printf(const char *, ...) __attribute__((format(printf, 1, 2))); void flush(void);
void *malloc(size_t); void *calloc(size_t, size_t); void *realloc(void *, size_t); void free(void *);
const char *strerr(int e);                                          // takes a positive or negative errno
char *read_file(const char *path, u64 *len);                        // malloc'd and NUL-terminated; NULL on failure
int utf8_get(const char **s); int utf8_put(char *b, u32 c);
void sort(void *base, int n, int size, int (*cmp)(const void *, const void *));
