// File system stress for tools/crash.py. Files called s<N> are only ever replaced by renaming a finished temporary, so after a crash they must be intact.
#include "../lib/u.h"
static u64 x = 88172645463325252ull; static u32 rnd(u32 n) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (x >> 11) % n; }
static u8 buf[400000];
static void body(u32 seed, u32 n) { u32 h[4] = {0x54534554, seed, n, 0}; memcpy(buf, h, 16); u32 s = seed * 2654435761u + 1; for (u32 i = 16; i < n; i++) { s = s * 1664525 + 1013904223; buf[i] = s >> 24; } }
static bool good(const char *p) { u64 n; u8 *d = (u8 *)read_file(p, &n); if (!d) return false; u32 h[4]; memcpy(h, d, 16); bool ok = n >= 16 && h[0] == 0x54534554 && h[2] == n; if (ok) { body(h[1], n); ok = !memcmp(buf, d, n); } free(d); return ok; }
int main(int c, char **v) {
    char a[64], b[64]; u32 n = c > 1 ? strtol(v[1], 0, 10) : 300, bad = 0; if (c > 2) x += strtol(v[2], 0, 10) * 7919; mkdir("/root/t", 0755);
    if (!n) { for (u32 k = 0; k < 40; k++) { struct stat s; snprintf(a, 64, "/root/t/s%u", k); if (!stat(a, &s) && !good(a)) { printf("BAD %s\n", a); bad++; } } printf("fstest: check %s\n", bad ? "FAILED" : "ok"); return bad; }
    for (u32 i = 0; i < n; i++) {
        u32 op = rnd(12), k = rnd(40);
        if (op < 5) { u32 z = 16 + rnd(rnd(4) ? 20000 : sizeof buf - 16); snprintf(a, 64, "/root/t/s%u.tmp", k); snprintf(b, 64, "/root/t/s%u", k); int f = open(a, O_WRONLY | O_CREAT | O_TRUNC, 0644); body(rnd(1 << 30), z); for (u32 o = 0; o < z;) { u32 m = 1 + rnd(90000); if (m > z - o) m = z - o; write(f, buf + o, m); o += m; } u32 how = rnd(3); if (how == 0) SC(74, f, 0, 0, 0, 0, 0); else if (how == 1) SC(162, 0, 0, 0, 0, 0, 0);   // how == 2: no sync at all; CongFS still promises data before names
            close(f); rename(a, b); }
        else if (op == 5) { snprintf(a, 64, "/root/t/s%u", k); unlink(a); }
        else if (op == 6) { snprintf(a, 64, "/root/t/a%u", k); int f = open(a, O_WRONLY | O_CREAT | O_APPEND, 0644); write(f, buf, rnd(50000)); close(f); }
        else if (op == 7) { snprintf(a, 64, "/root/t/a%u", k); int f = open(a, O_RDWR | O_CREAT, 0644); ftruncate(f, rnd(60000)); SC(18, f, "patch", 5, rnd(60000), 0, 0); close(f); }
        else if (op == 8) { snprintf(a, 64, "/root/t/d%u", k % 8); mkdir(a, 0755); snprintf(b, 64, "%s/f%u", a, k); int f = open(b, O_WRONLY | O_CREAT, 0644); write(f, buf, rnd(9000)); close(f); }
        else if (op == 9) { snprintf(a, 64, "/root/t/d%u", k % 8); snprintf(b, 64, "/root/t/e%u", rnd(8)); rename(a, b); snprintf(a, 64, "/root/t/e%u/f%u", rnd(8), k); unlink(a); }
        else if (op == 10) { snprintf(a, 64, "/root/t/m%u", k % 5); int f = open(a, O_RDWR | O_CREAT, 0644); ftruncate(f, 40000); u8 *p = mmap(0, 40000, 3, 1, f, 0); for (int q = 0; q < 5; q++) p[rnd(40000)] = q; munmap(p, 40000); close(f); }
        else if (rnd(2)) SC(162, 0, 0, 0, 0, 0, 0); else sleep_ms(rnd(30));
        if (i % 100 == 99) for (u32 q = 0; q < 40; q++) { struct stat s; snprintf(a, 64, "/root/t/s%u", q); if (!stat(a, &s) && !good(a)) { printf("BAD %s after %u steps\n", a, i); bad++; } }
    }
    printf("fstest: %u steps, %u bad\n", n, bad); return bad;
}
