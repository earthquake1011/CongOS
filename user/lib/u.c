#include "u.h"
char **environ; int main(int, char **, char **);
__asm__(".globl _start\n_start: xor %ebp,%ebp; mov %rsp,%rdi; and $-16,%rsp; call start_c\n.globl sigret\nsigret: mov $15,%eax; syscall");
void sigret(void);
__attribute__((used)) void start_c(u64 *sp) { int c = sp[0]; char **v = (char **)sp + 1; environ = v + c + 1; int r = main(c, v, environ); flush(); exit(r); }
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n)::"memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    if ((u64)d - (u64)s >= n) return memcpy(d, s, n);
    u8 *a = d; const u8 *b = s; while (n >= 8) { n -= 8; u64 t; __builtin_memcpy(&t, b + n, 8); __builtin_memcpy(a + n, &t, 8); } while (n--) a[n] = b[n]; return d;
}
int memcmp(const void *a, const void *b, size_t n) { const u8 *x = a, *y = b; for (; n--; x++, y++) if (*x != *y) return *x - *y; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
int strncmp(const char *a, const char *b, size_t n) { while (n && *a && *a == *b) a++, b++, n--; return n ? (u8)*a - (u8)*b : 0; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { char *r = 0; for (;; s++) { if (*s == (char)c) r = (char *)s; if (!*s) return r; } }
char *strstr(const char *s, const char *t) { size_t n = strlen(t); for (;; s++) { if (!strncmp(s, t, n)) return (char *)s; if (!*s) return 0; } }
size_t strlcpy(char *d, const char *s, size_t n) { size_t l = strlen(s); if (n) { size_t c = MIN(l, n - 1); memcpy(d, s, c); d[c] = 0; } return l; }
size_t strlcat(char *d, const char *s, size_t n) { size_t l = strlen(d); return l >= n ? l : l + strlcpy(d + l, s, n - l); }
char *strdup(const char *s) { size_t n = strlen(s) + 1; return memcpy(malloc(n), s, n); }
s64 strtol(const char *s, char **e, int b) {
    while (*s == ' ' || *s == '\t') s++;
    bool neg = *s == '-'; if (*s == '-' || *s == '+') s++;
    if ((b == 0 || b == 16) && s[0] == '0' && (s[1] | 32) == 'x') s += 2, b = 16; else if (!b) b = *s == '0' ? 8 : 10;
    s64 v = 0; for (;; s++) { int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'z' ? (*s | 32) - 'a' + 10 : 99; if (d >= b) break; v = v * b + d; }
    if (e) *e = (char *)s;
    return neg ? -v : v;
}
int vsnprintf(char *out, size_t cap, const char *f, va_list ap) {
    size_t n = 0;
#define PUT(c) do { char c_ = (c); if (n + 1 < cap) out[n] = c_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        bool left = false, zero = false; int width = 0, prec = -1, lng = 0; f++;
        for (;; f++) { if (*f == '-') left = true; else if (*f == '0') zero = true; else break; }
        if (*f == '*') { width = va_arg(ap, int); f++; if (width < 0) left = true, width = -width; } else while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') { f++; prec = 0; if (*f == '*') { prec = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        while (*f == 'l' || *f == 'z') lng++, f++;
        char tmp[24], *s = tmp; int len = 0; char sign = 0;
        if (*f == 's') { s = va_arg(ap, char *); if (!s) s = "(null)"; while (len != prec && s[len]) len++; zero = false; }
        else if (*f == 'c') { tmp[0] = va_arg(ap, int); len = 1; }
        else if (*f == '%') { tmp[0] = '%'; len = 1; }
        else {
            u64 v; u32 base = *f == 'x' || *f == 'p' ? 16 : *f == 'o' ? 8 : 10;
            if (*f == 'p') v = (u64)va_arg(ap, void *);
            else if (*f == 'd' || *f == 'i') { s64 x = lng ? va_arg(ap, s64) : va_arg(ap, int); if (x < 0) sign = '-', v = -(u64)x; else v = x; }
            else v = lng ? va_arg(ap, u64) : va_arg(ap, u32);
            s = tmp + sizeof tmp; do *--s = "0123456789abcdef"[v % base], len++; while (v /= base);
        }
        int pad = width - len - !!sign;
        if (!left && !zero) while (pad-- > 0) PUT(' ');
        if (sign) PUT(sign);
        if (!left && zero) while (pad-- > 0) PUT('0');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (cap) out[MIN(n, cap - 1)] = 0;
    return n;
}
int snprintf(char *b, size_t n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(b, n, f, a); va_end(a); return r; }
static void write_all(int fd, const char *b, u64 n) { while (n) { s64 r = write(fd, b, n); if (r == -EINTR) continue; if (r <= 0) return; b += r; n -= r; } }
int dprintf(int fd, const char *f, ...) { char b[1024]; va_list a; va_start(a, f); int r = vsnprintf(b, sizeof b, f, a); va_end(a); write_all(fd, b, MIN(r, 1023)); return r; }
static char obuf[8192]; static u32 olen;
void flush(void) { write_all(1, obuf, olen); olen = 0; }
void printf(const char *f, ...) {
    va_list a, c; va_start(a, f); va_copy(c, a); int r = vsnprintf(obuf + olen, sizeof obuf - olen, f, a); va_end(a);
    if (r >= (int)(sizeof obuf - olen)) { flush(); if (r < (int)sizeof obuf) r = vsnprintf(obuf, sizeof obuf, f, c); else { char *b = malloc(r + 1); vsnprintf(b, r + 1, f, c); write_all(1, b, r); free(b); r = 0; } }
    va_end(c); olen += r;
}
// malloc: power-of-two size classes up to 64 KiB, mmap above. A 16-byte header holds the size.
static void *bins[17]; static u8 *arena, *arena_end; static int mlock;
static void lk(void) { while (__atomic_exchange_n(&mlock, 1, __ATOMIC_ACQUIRE)) SC(24, 0, 0, 0, 0, 0, 0); }
static void ulk(void) { __atomic_store_n(&mlock, 0, __ATOMIC_RELEASE); }
void *malloc(size_t n) {
    n = MAX(n, 1) + 16;
    if (n > 65536) { n = (n + 4095) & ~4095ull; u64 *p = mmap(0, n, 3, 0x22, -1, 0); if ((s64)p < 0 && (s64)p > -4096) { dprintf(2, "out of memory\n"); exit(127); } p[0] = n; return p + 2; }
    int c = 5; while ((1ull << c) < n) c++;
    lk(); u64 *p = bins[c];
    if (p) bins[c] = *(void **)(p + 2);
    else {
        if (arena + (1ull << c) > arena_end) { u8 *a = mmap(0, 1 << 20, 3, 0x22, -1, 0); if ((s64)a < 0 && (s64)a > -4096) { dprintf(2, "out of memory\n"); exit(127); } arena = a; arena_end = a + (1 << 20); }
        p = (u64 *)arena; arena += 1ull << c;
    }
    ulk(); p[0] = 1ull << c; return p + 2;
}
void free(void *v) { if (!v) return; u64 *p = (u64 *)v - 2, n = p[0]; if (n > 65536) { munmap(p, n); return; } int c = __builtin_ctzll(n); lk(); *(void **)v = bins[c]; bins[c] = p; ulk(); }
void *calloc(size_t a, size_t b) { void *p = malloc(a * b); return memset(p, 0, a * b); }
void *realloc(void *v, size_t n) { if (!v) return malloc(n); u64 o = ((u64 *)v)[-2] - 16; if (n <= o) return v; void *q = malloc(n); memcpy(q, v, o); free(v); return q; }
u64 now_ns(void) { u64 t[2]; SC(228, 1, t, 0, 0, 0, 0); return t[0] * 1000000000 + t[1]; }
u64 wall_s(void) { u64 t[2]; SC(228, 0, t, 0, 0, 0, 0); return t[0]; }
void sleep_ms(u64 ms) { u64 t[2] = {ms / 1000, ms % 1000 * 1000000}; SC(35, t, t, 0, 0, 0, 0); }
int sigaction(int s, void (*fn)(int), int restart) { struct sigact a = {fn, 0x04000000 | (restart ? 0x10000000 : 0), sigret, 0}; return SC(13, s, &a, 0, 8, 0, 0); }
static char **env_find(const char *k) { size_t n = strlen(k); for (char **e = environ; *e; e++) if (!strncmp(*e, k, n) && (*e)[n] == '=') return e; return 0; }
char *getenv(const char *k) { char **e = env_find(k); return e ? *e + strlen(k) + 1 : 0; }
void unsetenv(const char *k) { char **e = env_find(k); if (e) do e[0] = e[1]; while (*++e); }
void setenv(const char *k, const char *v) {
    size_t n = strlen(k) + strlen(v) + 2; char *s = malloc(n); snprintf(s, n, "%s=%s", k, v); char **e = env_find(k); if (e) { *e = s; return; }
    int c = 0; while (environ[c]) c++;
    char **a = malloc((c + 2) * 8); memcpy(a, environ, c * 8); a[c] = s; a[c + 1] = 0; environ = a;
}
int execvp(const char *f, char **argv) {
    if (strchr(f, '/')) return execve(f, argv, environ);
    const char *p = getenv("PATH"); if (!p) p = "/bin"; int e = -ENOENT;
    while (*p) { char b[512]; const char *q = strchr(p, ':'); int l = q ? q - p : (int)strlen(p); snprintf(b, sizeof b, "%.*s/%s", l, p, f); int r = execve(b, argv, environ); if (r != -ENOENT) e = r; p += l + !!q; }
    return e;
}
const char *strerr(int e) {
    static const struct { int e; const char *s; } t[] = {{1, "Not permitted"}, {2, "No such file or directory"}, {3, "No such process"}, {4, "Interrupted"}, {5, "I/O error"}, {7, "Argument list too long"}, {8, "Not an executable"}, {9, "Bad file descriptor"}, {10, "No children"}, {11, "Try again"}, {12, "Out of memory"}, {13, "Permission denied"}, {16, "Busy"}, {17, "File exists"}, {20, "Not a directory"}, {21, "Is a directory"}, {22, "Invalid argument"}, {25, "Not a terminal"}, {28, "No space left"}, {30, "Read-only file system"}, {32, "Broken pipe"}, {38, "Not implemented"}, {39, "Directory not empty"}, {40, "Too many symbolic links"}, {101, "Network unreachable"}, {110, "Timed out"}, {111, "Connection refused"}};
    if (e < 0) e = -e;
    for (int i = 0; i < NELEM(t); i++) if (t[i].e == e) return t[i].s;
    static char b[24]; snprintf(b, sizeof b, "Error %d", e); return b;
}
char *read_file(const char *path, u64 *len) {
    int f = open(path, O_RDONLY, 0); if (f < 0) return 0;
    u64 cap = 4096, n = 0; struct stat s; if (!fstat(f, &s) && s.size > 0) cap = s.size + 1;
    char *b = malloc(cap); s64 r;
    while ((r = read(f, b + n, cap - n - 1)) > 0) { n += r; if (n + 1 == cap) b = realloc(b, cap *= 2); }
    close(f); if (r < 0) { free(b); return 0; }
    b[n] = 0; if (len) *len = n;
    return b;
}
int utf8_get(const char **s) {
    const u8 *p = (const u8 *)*s; if (!*p) return 0;
    int n = *p < 0x80 ? 0 : *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc0 ? 1 : -1; if (n < 0) { ++*s; return 0xfffd; }
    u32 c = n ? *p & (0x3f >> n) : *p; for (int i = 1; i <= n; i++) { if ((p[i] & 0xc0) != 0x80) { *s += i; return 0xfffd; } c = c << 6 | (p[i] & 0x3f); }
    *s += n + 1; return c;
}
int utf8_put(char *b, u32 c) {
    if (c < 0x80) { b[0] = c; return 1; }
    if (c < 0x800) { b[0] = 0xc0 | c >> 6; b[1] = 0x80 | (c & 63); return 2; }
    if (c < 0x10000) { b[0] = 0xe0 | c >> 12; b[1] = 0x80 | (c >> 6 & 63); b[2] = 0x80 | (c & 63); return 3; }
    b[0] = 0xf0 | c >> 18; b[1] = 0x80 | (c >> 12 & 63); b[2] = 0x80 | (c >> 6 & 63); b[3] = 0x80 | (c & 63); return 4;
}
static void swap(u8 *a, u8 *b, int n) { while (n--) { u8 t = *a; *a++ = *b; *b++ = t; } }
void sort(void *base, int n, int sz, int (*cmp)(const void *, const void *)) {      // heapsort: no worst case, no memory
    u8 *a = base;
    for (int i = n / 2 - 1, e = n; e > 1;) {
        int r; if (i >= 0) r = i--; else { e--; swap(a, a + e * sz, sz); r = 0; if (e < 2) break; }
        for (int c; (c = r * 2 + 1) < e; r = c) { if (c + 1 < e && cmp(a + c * sz, a + (c + 1) * sz) < 0) c++; if (cmp(a + r * sz, a + c * sz) >= 0) break; swap(a + r * sz, a + c * sz, sz); }
    }
}
s64 tz(void) { static s64 v; static bool have; if (!have) { have = true; char *t = read_file("/etc/timezone", 0); v = t ? strtol(t, 0, 10) * 3600 : 0; free(t); } return v; }
