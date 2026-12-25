#include "k.h"
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n)::"memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    if ((u64)d - (u64)s >= n) return memcpy(d, s, n);
    u8 *a = d; const u8 *b = s;
    while (n >= 8) { n -= 8; u64 t; __builtin_memcpy(&t, b + n, 8); __builtin_memcpy(a + n, &t, 8); }
    while (n--) a[n] = b[n];
    return d;
}
int memcmp(const void *a, const void *b, size_t n) { const u8 *x = a, *y = b; for (; n--; x++, y++) if (*x != *y) return *x - *y; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (u8)*a - (u8)*b; }
int strncmp(const char *a, const char *b, size_t n) { while (n && *a && *a == *b) a++, b++, n--; return n ? (u8)*a - (u8)*b : 0; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { char *r = 0; for (;; s++) { if (*s == (char)c) r = (char *)s; if (!*s) return r; } }
size_t strlcpy(char *d, const char *s, size_t n) { size_t l = strlen(s); if (n) { size_t c = MIN(l, n - 1); memcpy(d, s, c); d[c] = 0; } return l; }

int vsnprintf(char *out, size_t cap, const char *f, va_list ap) {
    size_t n = 0;
#define PUT(c) do { char c_ = (c); if (n + 1 < cap) out[n] = c_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        bool left = false, zero = false; int width = 0, prec = -1, lng = 0; f++;
        for (;; f++) { if (*f == '-') left = true; else if (*f == '0') zero = true; else break; }
        if (*f == '*') { width = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') { f++; prec = 0; if (*f == '*') { prec = va_arg(ap, int); f++; } else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        while (*f == 'l' || *f == 'z') lng++, f++;
        char tmp[24], *s = tmp; int len = 0; char sign = 0;
        if (*f == 's') { s = va_arg(ap, char *); if (!s) s = "(null)"; while (s[len] && len != prec) len++; zero = false; }
        else if (*f == 'c') { tmp[0] = va_arg(ap, int); len = 1; }
        else if (*f == '%') { tmp[0] = '%'; len = 1; }
        else {
            u64 v; u32 base = *f == 'x' || *f == 'p' ? 16 : *f == 'o' ? 8 : 10;
            if (*f == 'p') v = (u64)va_arg(ap, void *);
            else if (*f == 'd' || *f == 'i') { s64 x = lng ? va_arg(ap, s64) : va_arg(ap, int); if (x < 0) sign = '-', v = -(u64)x; else v = x; }
            else v = lng ? va_arg(ap, u64) : va_arg(ap, u32);
            s = tmp + sizeof tmp;
            do *--s = "0123456789abcdef"[v % base], len++; while (v /= base);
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
char klog[65536]; u32 klog_len;
void kprintf(const char *f, ...) {
    char b[512]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    for (char *p = b; *p; p++) {
        if (klog_len < sizeof klog) klog[klog_len++] = *p;
        for (int i = 0; i < 10000 && !(inb(0x3fd) & 0x20); i++);
        outb(0x3f8, *p);
    }
}
void panic(const char *f, ...) {
    __asm__ volatile("cli");
    char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    kprintf("\nPANIC: %s\n", b);
    u32 r[4]; cpuid(1, 0, r); if (r[2] >> 31) outb(0xf4, 1);         // in a VM started by tools/test.sh this ends the run
    for (;;) __asm__ volatile("hlt");
}
