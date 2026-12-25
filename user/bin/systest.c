// System call test. Prints one line per failure and "SELFTEST PASS" when everything holds.
#include "../lib/u.h"
static int fails; static char big[8 << 20];
#define OK(c) do { if (!(c)) { dprintf(1, "FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static volatile int got; static void on_sig(int s) { got = s; }
static volatile u32 fut, count, stop;
static int tfn(void *a) { (void)a; for (int i = 0; i < 20000; i++) { u32 z = 0; while (!__atomic_compare_exchange_n(&fut, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) { SC(202, &fut, 0x80, 1, 0, 0, 0); z = 0; } count++; __atomic_store_n(&fut, 0, __ATOMIC_RELEASE); SC(202, &fut, 0x81, 1, 0, 0, 0); } return 0; }
static int spin(void *a) { double x = 1.0 + (u64)a; u64 n = 0; while (!stop) { x = x * 1.0000001 + 0.5; n++; if (x > 1e9) x = 1; } *(u64 *)((u64 *)big + 512 * (u64)a) = n; return x < 0; }
static volatile u32 gate, woken; static int waiter(void *a) { (void)a; while (!gate) SC(202, &gate, 0x80, 0, 0, 0, 0); __atomic_add_fetch(&woken, 1, __ATOMIC_SEQ_CST); return 0; }
static u32 ctid[16];
static void thread(int i, int (*fn)(void *), void *arg) {
    u64 *sp = (u64 *)((char *)mmap(0, 65536, 3, 0x22, -1, 0) + 65536 - 64); sp[0] = (u64)fn; sp[1] = (u64)arg; ctid[i] = 1;
    register s64 r10 __asm__("r10") = (s64)&ctid[i]; register s64 r8 __asm__("r8") = 0; s64 r;
    __asm__ volatile("syscall; test %%rax,%%rax; jnz 1f; pop %%rax; pop %%rdi; call *%%rax; mov %%eax,%%edi; mov $60,%%eax; syscall; 1:" : "=a"(r) : "a"(56), "D"(0x3d0f00 & ~0x80000), "S"(sp), "d"(&ctid[i]), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
    OK(r > 0);
}
static void join(int i) { u32 v; while ((v = *(volatile u32 *)&ctid[i])) SC(202, &ctid[i], 0, v, 0, 0, 0); }
int main(int argc, char **argv) {
    int p[2], st; char b[256]; u64 t;
    if (argc > 1) { printf("child %s %s\n", argv[1], getenv("X")); return 7; }
    // fork, copy on write, wait
    big[5] = 1; int c = fork(); if (!c) { big[5] = 2; exit(big[5] + 40); }
    OK(waitpid(c, &st, 0) == c && st == 42 << 8 && big[5] == 1);
    // pipe + exec
    OK(!pipe2(p, 0)); c = fork(); if (!c) { dup2(p[1], 1); close(p[0]); close(p[1]); setenv("X", "env"); char *a[] = {"systest", "arg", 0}; execvp("systest", a); exit(1); }
    close(p[1]); s64 n = read(p[0], b, sizeof b); OK(n == 14 && !memcmp(b, "child arg env\n", 14)); OK(read(p[0], b, 1) == 0); close(p[0]); OK(waitpid(c, &st, 0) == c && st == 7 << 8);
    // files
    int f = open("/tmp/a", O_RDWR | O_CREAT | O_TRUNC, 0644); OK(f >= 0 && write(f, "hello", 5) == 5 && lseek(f, 8190, 0) == 8190 && write(f, "XYZW", 4) == 4); struct stat s; OK(!fstat(f, &s) && s.size == 8194);
    OK(lseek(f, 8188, 0) == 8188 && read(f, b, 10) == 6 && !memcmp(b, "\0\0XYZW", 6)); char *m = mmap(0, 8194, 3, 1, f, 0); m[0] = 'J'; OK(SC(17, f, b, 5, 0, 0, 0) == 5 && !memcmp(b, "Jello", 5)); munmap(m, 8194); close(f);
    OK(!mkdir("/tmp/d", 0755) && !rename("/tmp/a", "/tmp/d/b") && stat("/tmp/a", &s) == -ENOENT && rmdir("/tmp/d") == -39 && !symlink("d/b", "/tmp/l") && !stat("/tmp/l", &s) && s.size == 8194 && !unlink("/tmp/l") && !unlink("/tmp/d/b") && !rmdir("/tmp/d"));
    // signals: handler, EINTR, fault, default action
    sigaction(SIGUSR1, on_sig, 0); kill(getpid(), SIGUSR1); OK(got == SIGUSR1);
    int me = getpid(); c = fork(); if (!c) { sleep_ms(20); kill(me, SIGUSR1); exit(0); } got = 0; u64 ts[2] = {5, 0}; OK(SC(35, ts, 0, 0, 0, 0, 0) == -EINTR && got == SIGUSR1); waitpid(c, 0, 0);
    c = fork(); if (!c) { SC(1, 1, 8, 1, 0, 0, 0); *(volatile int *)8 = 1; exit(0); } waitpid(c, &st, 0); OK((st & 127) == SIGSEGV);
    // threads and futexes
    t = now_ns(); for (int i = 0; i < 4; i++) thread(i, tfn, 0); for (int i = 0; i < 4; i++) join(i); OK(count == 80000); dprintf(1, "test: 80000 contended lock/unlock in %lu us\n", (now_ns() - t) / 1000);
    // waiters must survive a fork, which moves the page the futex is on
    for (int i = 0; i < 4; i++) thread(i, waiter, 0); sleep_ms(20); c = fork(); if (!c) { sleep_ms(60); exit(0); } gate = 1; SC(202, &gate, 0x81, 100, 0, 0, 0); for (int i = 0; i < 100 && woken < 4; i++) sleep_ms(1); OK(woken == 4); if (woken == 4) for (int i = 0; i < 4; i++) join(i); waitpid(c, 0, 0);
    // real parallelism with floating point state
    int nc = 0; u8 mask[16] = {0}; SC(204, 0, 16, mask, 0, 0, 0); for (int i = 0; i < 128; i++) nc += mask[i / 8] >> (i & 7) & 1; nc = MIN(nc, 12);
    thread(0, spin, 0); sleep_ms(50); stop = 1; join(0); u64 one = *(u64 *)big; stop = 0; for (int i = 0; i < nc; i++) thread(i, spin, (void *)(u64)i); sleep_ms(50); stop = 1; u64 sum = 0; for (int i = 0; i < nc; i++) { join(i); sum += ((u64 *)big)[512 * i]; }
    dprintf(1, "test: %d threads run %lu.%lux as fast as one\n", nc, sum / one, sum * 10 / one % 10);
    // poll, epoll, unix sockets with descriptor passing
    int sv[2]; OK(!SC(53, 1, 1, 0, sv, 0, 0)); struct pollfd pf = {sv[0], POLLIN, 0}; t = now_ns(); OK(poll(&pf, 1, 20) == 0 && now_ns() - t >= 20000000); write(sv[1], "q", 1); OK(poll(&pf, 1, -1) == 1 && pf.revents == POLLIN && read(sv[0], b, 9) == 1);
    int ep = SC(291, 0, 0, 0, 0, 0, 0); struct __attribute__((packed)) { u32 e; u64 d; } ev = {1, 77}, out[4]; OK(!SC(233, ep, 1, sv[0], &ev, 0, 0)); OK(SC(232, ep, out, 4, 0, 0, 0) == 0); write(sv[1], "z", 1); OK(SC(232, ep, out, 4, 100, 0, 0) == 1 && out[0].d == 77 && SC(232, ep, out, 4, 0, 0, 0) == 1); read(sv[0], b, 1); OK(SC(232, ep, out, 4, 0, 0, 0) == 0);
    pipe2(p, 0); struct { u64 l; int lv, ty, fd, pad; } cm = {20, 1, 1, p[0], 0}; struct iovec iv = {"f", 1}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } mh = {0, 0, &iv, 1, &cm, 24, 0}; OK(SC(46, sv[1], &mh, 0, 0, 0, 0) == 1); iv.base = b; cm.fd = -1; OK(SC(47, sv[0], &mh, 0, 0, 0, 0) == 1 && cm.fd > 2); write(p[1], "via", 3); OK(read(cm.fd, b, 9) == 3 && !memcmp(b, "via", 3));
    // terminal
    int mt = open("/dev/ptmx", O_RDWR | O_NOCTTY, 0), id = -1; OK(mt >= 0 && !ioctl(mt, 0x80045430, &id)); int z = 0; ioctl(mt, 0x40045431, &z); snprintf(b, 32, "/dev/pts/%d", id); int sl = open(b, O_RDWR | O_NOCTTY, 0); OK(sl >= 0); write(mt, "ab\x7f" "c\r", 5); OK(read(sl, b, 99) == 3 && !memcmp(b, "ac\n", 3)); OK(read(mt, b, 99) == 8 && !memcmp(b, "ab\b \bc\r\n", 8)); close(sl); close(mt);
    // file change notifications
    mkdir("/tmp/w", 0755); int in = SC(294, 0, 0, 0, 0, 0, 0), wd = SC(254, in, "/tmp/w", 0xfff, 0, 0, 0); OK(in >= 0 && wd > 0); f = open("/tmp/w/x", O_CREAT | O_WRONLY, 0644); write(f, "1", 1); close(f); rename("/tmp/w/x", "/tmp/w/y"); unlink("/tmp/w/y"); u32 seen = 0, ck = 0; char eb[2048]; n = read(in, eb, sizeof eb); for (s64 o = 0; o + 16 <= n;) { u32 *e = (u32 *)(eb + o); seen |= e[1]; if (e[1] & 0x40) ck = e[2]; if (e[1] & 0x80) OK(e[2] == ck && ck && !strcmp((char *)(e + 4), "y")); o += 16 + e[3]; } OK((seen & 0x3ca) == 0x3ca); OK(SC(255, in, wd, 0, 0, 0, 0) == 0); close(in); rmdir("/tmp/w");
    // speed
    t = now_ns(); for (int i = 0; i < 100000; i++) getpid(); dprintf(1, "test: system call %lu ns\n", (now_ns() - t) / 100000);
    t = now_ns(); for (int i = 0; i < (int)sizeof big; i += 4096) big[i] = 3; dprintf(1, "test: page fault %lu ns\n", (now_ns() - t) / (sizeof big / 4096));
    t = now_ns(); for (int i = 0; i < 100; i++) { c = fork(); if (!c) exit(0); waitpid(c, 0, 0); } dprintf(1, "test: fork+exit+wait %lu us\n", (now_ns() - t) / 100000);
    dprintf(1, fails ? "SELFTEST FAILED: %d\n" : "SELFTEST PASS\n", fails); return fails;
}
