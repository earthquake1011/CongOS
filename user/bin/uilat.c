// Responsiveness test: how late does a UI-like thread run while other programs try to bring the machine down?
// Every 4 ms it wakes up and does what the desktop does per event (poll, pipe round trip, a small file read). Prints the delays.
#include "../lib/u.h"
static int kids[64], nk; static u32 lat[40000];
static void hog(int kind) { int p = fork(); if (p) { if (p > 0) kids[nk++] = p; return; } setsid(); u64 x = 1;
    if (kind == 0) for (;;) { x = x * 3 + 1; __asm__ volatile("" :: "r"(x)); }                       // CPU
    if (kind == 1) for (;;) { for (int i = 0; i < 1000; i++) getpid(); int q[2]; pipe2(q, 0); write(q[1], &x, 8); read(q[0], &x, 8); close(q[0]); close(q[1]); }   // system calls
    if (kind == 2) for (int k = 0;; k++) { char n[40]; snprintf(n, 40, "/tmp/h%d.%d", getpid(), k & 3); int f = open(n, O_RDWR | O_CREAT | O_TRUNC, 0600); static char b[1 << 20]; for (int i = 0; i < 64; i++) write(f, b, sizeof b); lseek(f, 0, 0); static char *big; if (!big) big = mmap(0, 64 << 20, 3, 0x22, -1, 0); read(f, big, 64 << 20); close(f); }   // large file calls
    if (kind == 3) for (;;) { u64 n = 256ull << 20; char *m = mmap(0, n, 3, 0x22, -1, 0); if ((s64)m > 0) { for (u64 i = 0; i < n; i += 4096) m[i] = 1; munmap(m, n); } }                       // map, touch, unmap
    if (kind == 4) { u64 n = 128ull << 20; char *m = mmap(0, n, 3, 0x22, -1, 0); for (u64 i = 0; i < n; i += 4096) m[i] = 1; for (;;) { int c = fork(); if (!c) exit(0); waitpid(c, 0, 0); } }     // fork a large process
    if (kind == 5) for (;;) { char *m = mmap(0, 16 << 20, 3, 0x22, -1, 0); if ((s64)m < 0) { sleep_ms(1); continue; } for (u64 i = 0; i < 16 << 20; i += 4096) m[i] = 1; }                     // never stops taking memory
    for (;;) { int c = fork(); if (c < 0) sleep_ms(1); }                                                                                                                                             // fork bomb
}
static int cmp(const void *a, const void *b) { return *(u32 *)a < *(u32 *)b ? -1 : *(u32 *)a > *(u32 *)b; }
static bool measure(const char *what, int ms, u32 limit) {
    int q[2]; pipe2(q, 0); u64 end = now_ns() + ms * 1000000ull; int n = 0; sleep_ms(30);
    while (now_ns() < end && n < 40000) { u64 due = now_ns() + 4000000, ts[2] = {due / 1000000000, due % 1000000000}; SC(230, 1, 1, ts, 0, 0, 0); struct pollfd p = {q[1], POLLOUT, 0}; char b[64]; poll(&p, 1, 0); write(q[1], b, 8); read(q[0], b, 8); int f = open("/etc/hostname", 0, 0); read(f, b, 64); close(f); lat[n++] = (now_ns() - due) / 1000; }
    close(q[0]); close(q[1]); sort(lat, n, 4, cmp); if (!n) lat[n++] = ms * 1000; bool ok = lat[n - 1] <= limit; printf("%-34s median %5u  99%% %6u  worst %7u us  %s\n", what, lat[n / 2], lat[n * 99 / 100], lat[n - 1], ok ? "ok" : "TOO SLOW"); flush(); return ok; }
static void stop(void) { for (int i = 0; i < nk; i++) kill(-kids[i], SIGKILL), kill(kids[i], SIGKILL); for (int i = 0; i < nk; i++) waitpid(kids[i], 0, 0); nk = 0; while (waitpid(-1, 0, 1) > 0) {} }
int main(int c, char **v) {
    u32 lim = c > 1 ? strtol(v[1], 0, 10) : 8000; bool ok = true; ok &= measure("idle", 500, lim); int cpu = 0; u8 m[16] = {0}; SC(204, 0, 16, m, 0, 0, 0); for (int i = 0; i < 128; i++) cpu += m[i / 8] >> (i & 7) & 1;
    static const char *n[] = {"CPU hogs, 4 per CPU", "system call storm", "64 MB file reads and writes", "map and unmap 256 MB", "forking a 128 MB program"}; for (int k = c > 3 ? 2 : 0; k < (c > 3 ? 3 : 5); k++) { for (int i = 0; i < (k ? cpu : cpu * 4) && nk < 60; i++) hog(k); ok &= measure(n[k], 1500, lim); stop(); }
    for (int k = 0; k < 4; k++) for (int i = 0; i < cpu; i++) if (nk < 60) hog(k); ok &= measure("all of these together", 2000, lim); stop();
    if (c > 2) { hog(5); hog(5); ok &= measure("two programs that never stop taking memory", 4000, lim); stop(); hog(6); ok &= measure("fork bomb", 2500, lim); stop(); }
    printf(ok ? "UILAT PASS\n" : "UILAT FAILED\n"); return !ok;
}
