// System call test. Prints one line per failure and "SELFTEST PASS" when everything holds.
#include "../lib/u.h"
static int fails; static char big[8 << 20];
#define OK(c) do { if (!(c)) { dprintf(1, "FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static volatile int got; static void on_sig(int s) { got = s; }
static volatile u32 fut, count, stop;
static int tfn(void *a) { (void)a; for (int i = 0; i < 20000; i++) { u32 z = 0; while (!__atomic_compare_exchange_n(&fut, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) { SC(202, &fut, 0x80, 1, 0, 0, 0); z = 0; } count++; __atomic_store_n(&fut, 0, __ATOMIC_RELEASE); SC(202, &fut, 0x81, 1, 0, 0, 0); } return 0; }
static u32 pil; static int pifn(void *a) { (void)a; u32 me = SC(186, 0, 0, 0, 0, 0, 0); for (int i = 0; i < 20000; i++) { u32 z = 0; if (!__atomic_compare_exchange_n(&pil, &z, me, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) while (SC(202, &pil, 0x86, 0, 0, 0, 0)) {} count++; z = me; if (!__atomic_compare_exchange_n(&pil, &z, 0, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) SC(202, &pil, 0x87, 0, 0, 0, 0); } return 0; }
static int piheld(void *a) { (void)a; SC(202, &pil, 0x86, 0, 0, 0, 0); sleep_ms(200); SC(202, &pil, 0x87, 0, 0, 0, 0); return 0; }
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
// --- sandboxing: every part runs in a child process, whose exit code is the number of the line that failed (or 0)
enum { ALLOW = 0x7fff0000, LOG = 0x7ffc0000, TRACE = 0x7ff00000, ERRNO = 0x50000, TRAP = 0x30000, KILL_THREAD = 0, KILL_PROCESS = 0x80000000 };
struct bpf { u16 code; u8 jt, jf; u32 k; };
#define PPID(...) SC(110, __VA_ARGS__)
#define MUST(c) do { if (!(c)) { dprintf(1, "  line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static s64 load(const struct bpf *p, int n, int fl) { struct { u16 n; const struct bpf *p; } g = {n, p}; return SC(317, 1, fl, &g, 0, 0, 0); }
static s64 on_ppid(u32 what, int fl) { struct bpf p[] = {{0x20, 0, 0, 0}, {0x15, 0, 1, 110}, {6, 0, 0, what}, {6, 0, 0, ALLOW}}; return load(p, 4, fl); }     // getppid() gets this answer, everything else is allowed
static void nnp(void) { SC(157, 4, 0, 0, 0, 0, 0); MUST(!SC(157, 38, 1, 0, 0, 0, 0)); }
static int child(void (*fn)(void)) { int st, c = fork(); if (!c) { fn(); exit(0); } waitpid(c, &st, 0); return st & ~128; }      // without the core dump bit
#define SAFE(fn, want) do { int s_ = child(fn); if (s_ != (want)) { dprintf(1, "FAIL line %d: %s ended with %x\n", __LINE__, #fn, s_); fails++; } } while (0)
static bool nocaps(void) { u32 h[2] = {0x20080522, 0}, d[6] = {0}; return !SC(126, h, d, 0, 0, 0, 0); }
static void f_rights(void) { MUST(nocaps()); MUST(on_ppid(ERRNO | 1, 0) == -13); MUST(SC(157, 39, 0, 0, 0, 0, 0) == 0); nnp(); MUST(SC(157, 39, 0, 0, 0, 0, 0) == 1); MUST(SC(157, 21, 0, 0, 0, 0, 0) == 0); MUST(!on_ppid(ERRNO | 1, 0)); MUST(SC(157, 21, 0, 0, 0, 0, 0) == 2);
    MUST(SC(157, 38, 0, 0, 0, 0, 0) == -22 && SC(157, 22, 0, 0, 0, 0, 0) == -22 && SC(157, 39, 0, 0, 0, 0, 0) == 1 && PPID(0, 0, 0, 0, 0, 0) == -1); }         // neither can be taken back
static void f_probe(void) { MUST(SC(157, 22, 2, 0, 0, 0, 0) == -14 && SC(317, 1, 1, 0, 0, 0, 0) == -14 && SC(317, 1, 0x40000000, 0, 0, 0, 0) == -22 && SC(317, 99, 0, 0, 0, 0, 0) == -22);
    u32 ok[] = {ALLOW, LOG, ERRNO, TRAP, KILL_THREAD, KILL_PROCESS}, no = 0x12340000; for (int i = 0; i < 6; i++) MUST(!SC(317, 2, 0, &ok[i], 0, 0, 0)); MUST(SC(317, 2, 0, &no, 0, 0, 0) == -95 && SC(317, 2, 1, &ok[0], 0, 0, 0) == -22 && SC(317, 2, 0, 0, 0, 0, 0) == -14); }
static void f_errno(void) { nnp(); int pp = PPID(0, 0, 0, 0, 0, 0); MUST(!on_ppid(LOG, 0) && PPID(0, 0, 0, 0, 0, 0) == pp); MUST(!on_ppid(ERRNO | 77, 0) && PPID(0, 0, 0, 0, 0, 0) == -77); MUST(!on_ppid(ERRNO | 512, 0) && PPID(0, 0, 0, 0, 0, 0) == -512); MUST(!on_ppid(ERRNO | 5000, 0) && PPID(0, 0, 0, 0, 0, 0) == -4095); }
static void f_trace(void) { nnp(); MUST(!on_ppid(TRACE, 0) && PPID(0, 0, 0, 0, 0, 0) == -38); }
static void f_args(void) {                                          // all 64 bits of all six arguments, the call address and the architecture
    nnp(); for (int i = 0; i < 6; i++) { struct bpf p[] = {{0x20, 0, 0, 0}, {0x15, 0, 7, 110}, {0x20, 0, 0, 16 + i * 8}, {0x15, 0, 5, 0x9abcdef0}, {0x20, 0, 0, 20 + i * 8}, {0x15, 0, 3, 0x12345678 + i}, {0x20, 0, 0, 4}, {0x15, 0, 1, 0xc000003e}, {6, 0, 0, ERRNO | (100 + i)}, {6, 0, 0, ALLOW}}; MUST(!load(p, 10, 0)); }
    for (u64 i = 0; i < 6; i++) { u64 a[6] = {0}; a[i] = (0x12345678 + i) << 32 | 0x9abcdef0; MUST(PPID(a[0], a[1], a[2], a[3], a[4], a[5]) == -100 - (s64)i); a[i] ^= 1ull << 63; MUST(PPID(a[0], a[1], a[2], a[3], a[4], a[5]) > 0); }
    struct bpf c[] = {{0x20, 0, 0, 0}, {0x15, 0, 1, 228}, {6, 0, 0, ERRNO | 9}, {6, 0, 0, ALLOW}}; u64 t[2]; MUST(!load(c, 4, 0) && SC(228, 1, t, 0, 0, 0, 0) == -9); }    // the clock has a short cut of its own
static void f_kill(void) { nnp(); on_ppid(KILL_THREAD, 0); PPID(0, 0, 0, 0, 0, 0); }
static void f_bad(void) { nnp(); on_ppid(0x10000, 0); PPID(0, 0, 0, 0, 0, 0); }
static void f_untrapped(void) { nnp(); on_ppid(TRAP, 0); PPID(0, 0, 0, 0, 0, 0); }
static void f_blocked(void) { nnp(); u64 m = 1ull << 30; sigaction(31, on_sig, 0); SC(14, 0, &m, 0, 8, 0, 0); on_ppid(TRAP, 0); PPID(0, 0, 0, 0, 0, 0); }
static int asks(void *a) { *(volatile s64 *)a = PPID(0, 0, 0, 0, 0, 0); return 0; }
static void f_kill_one(void) { nnp(); on_ppid(KILL_THREAD, 0); s64 r = 5; thread(0, asks, &r); join(0); MUST(r == 5); }                   // only the thread that asked goes
static void f_kill_all(void) { nnp(); on_ppid(KILL_PROCESS, 0); s64 r; thread(0, asks, &r); sleep_ms(2000); }
void sigret(void); static void catch(void (*fn)(int, int *, u64 *)) { struct sigact a = {(void (*)(int))fn, 0x04000004, sigret, 0}; SC(13, 31, &a, 0, 8, 0, 0); }      // SIGSYS with details
static volatile s64 info[8]; static void on_trap(int s, int *si, u64 *uc) { info[0] = s; info[1] = si[1]; info[2] = si[2]; info[3] = *(u64 *)(si + 4); info[4] = si[6]; info[5] = (u32)si[7]; info[6] = uc[5 + 13]; info[7] = uc[5 + 16]; uc[5 + 13] = uc[5 + 8] + uc[5 + 9]; }
static void f_trap(void) { nnp(); catch(on_trap); MUST(!on_ppid(TRAP | 1234, 0)); MUST(PPID(40, 2, 0, 0, 0, 0) == 42);      // the handler answers in place of the kernel
    MUST(info[0] == 31 && info[1] == 1234 && info[2] == 1 && info[3] && info[3] == info[7] && info[4] == 110 && info[5] == 0xc000003e && info[6] == 110); MUST(*(u16 *)(info[3] - 2) == 0x050f); MUST(PPID(1, 2, 0, 0, 0, 0) == 3); }
static void f_stack(void) { nnp(); on_ppid(ERRNO | 5, 0); on_ppid(ALLOW, 0); MUST(PPID(0, 0, 0, 0, 0, 0) == -5); on_ppid(ERRNO | 6, 0); MUST(PPID(0, 0, 0, 0, 0, 0) == -6); on_ppid(LOG, 0); on_ppid(TRACE, 0); MUST(PPID(0, 0, 0, 0, 0, 0) == -6);
    catch(on_trap); on_ppid(TRAP | 7, 0); on_ppid(ERRNO | 8, 0); MUST(PPID(3, 4, 0, 0, 0, 0) == 7 && info[1] == 7); on_ppid(KILL_PROCESS, 0); on_ppid(ERRNO | 9, 0); PPID(0, 0, 0, 0, 0, 0); }
static void f_inherit(void) { nnp(); on_ppid(ERRNO | 55, 0); int st, c = fork(); if (!c) exit(PPID(0, 0, 0, 0, 0, 0) == -55 ? 3 : 4); waitpid(c, &st, 0); MUST(st == 3 << 8); s64 r = 0; thread(0, asks, &r); join(0); MUST(r == -55);
    c = fork(); if (!c) { char *a[] = {"systest", "filtered", 0}; execve("/proc/self/exe", a, environ); exit(9); } waitpid(c, &st, 0); MUST(st == 55 << 8); }
static volatile u32 go, up; static int waits(void *a) { if (a == (void *)1) on_ppid(ERRNO | 1, 0); __atomic_add_fetch(&up, 1, __ATOMIC_SEQ_CST); while (!go) {} count += PPID(0, 0, 0, 0, 0, 0) == -66; return 0; }
static void f_tsync(void) { nnp(); count = go = up = 0; for (int i = 0; i < 3; i++) thread(i, waits, 0); while (up < 3) sleep_ms(1); MUST(!on_ppid(ERRNO | 66, 1)); go = 1; for (int i = 0; i < 3; i++) join(i); MUST(count == 3); }
static void f_tsync_no(void) { nnp(); go = up = 0; thread(0, waits, (void *)1); while (up < 1) sleep_ms(1); int t = ctid[0]; MUST(t > 0); MUST(on_ppid(ERRNO | 66, 1) == t && on_ppid(ERRNO | 66, 17) == -3); MUST(SC(157, 21, 0, 0, 0, 0, 0) == 0); go = 1; join(0); }    // a thread that went its own way
static void f_speed(void) {                                         // 40 comparisons; the call is allowed always, or after a look at an argument
    nnp(); struct bpf p[48] = {{0x20, 0, 0, 4}, {0x15, 1, 0, 0xc000003e}, {6, 0, 0, KILL_PROCESS}, {0x20, 0, 0, 0}}; int n = 4; for (int i = 0; i < 40; i++, n++) p[n] = (struct bpf){0x15, 40 - i, 0, i < 39 ? 300 + i : 110}; p[n++] = (struct bpf){6, 0, 0, ALLOW}; p[n++] = (struct bpf){6, 0, 0, ALLOW}; u64 t, v[3];
    for (int k = 0; k < 3; k++) { if (k == 1) MUST(!load(p, n, 0)); if (k == 2) { p[n - 1] = (struct bpf){0x20, 0, 0, 16}; p[n++] = (struct bpf){6, 0, 0, ALLOW}; MUST(!load(p, n, 0)); } t = now_ns(); for (int i = 0; i < 200000; i++) PPID(0, 0, 0, 0, 0, 0); v[k] = (now_ns() - t) / 2000; }
    dprintf(1, "test: system call %lu.%02lu ns, with a filter %lu.%02lu ns, with two that look at an argument %lu.%02lu ns\n", v[0] / 100, v[0] % 100, v[1] / 100, v[1] % 100, v[2] / 100, v[2] % 100); }
static void f_long(void) { nnp(); static struct bpf p[4097]; for (int i = 0; i < 4097; i++) p[i] = (struct bpf){6, 0, 0, ALLOW}; MUST(load(p, 4097, 0) == -22 && load(p, 0, 0) == -22); int n = 0; s64 e; while (!(e = load(p, 4096, 0)) && n < 20) n++; MUST(n > 2 && n < 8 && e == -12); }    // Linux counts its translation, which is longer
static void f_broken(void) {
    nnp(); static const struct { int n; struct bpf p[4]; } t[] = {
        {1, {{0x20, 0, 0, 0}}}, {1, {{0, 0, 0, 0}}}, {2, {{6, 0, 0, ALLOW}, {0x87, 0, 0, 0}}},                        // no return at the end
        {2, {{0x05, 0, 0, 1}, {6, 0, 0, ALLOW}}}, {2, {{0x05, 0, 0, ~0u}, {6, 0, 0, ALLOW}}}, {2, {{0x05, 0, 0, 0x7fffffff}, {6, 0, 0, ALLOW}}},
        {2, {{0x15, 1, 0, 0}, {6, 0, 0, ALLOW}}}, {2, {{0x15, 0, 1, 0}, {6, 0, 0, ALLOW}}}, {3, {{0x1d, 0, 255, 0}, {6, 0, 0, ALLOW}, {6, 0, 0, ALLOW}}},
        {2, {{0x20, 0, 0, 64}, {6, 0, 0, ALLOW}}}, {2, {{0x20, 0, 0, 2}, {6, 0, 0, ALLOW}}}, {2, {{0x20, 0, 0, ~3u}, {6, 0, 0, ALLOW}}}, {2, {{0x20, 0, 0, 0xfffff000}, {6, 0, 0, ALLOW}}},
        {2, {{0x28, 0, 0, 0}, {6, 0, 0, ALLOW}}}, {2, {{0x30, 0, 0, 0}, {6, 0, 0, ALLOW}}}, {2, {{0x40, 0, 0, 0}, {6, 0, 0, ALLOW}}}, {2, {{0xb1, 0, 0, 0}, {6, 0, 0, ALLOW}}},     // other sizes, indirect and header loads
        {2, {{0x02, 0, 0, 16}, {6, 0, 0, ALLOW}}}, {2, {{0x60, 0, 0, 3}, {6, 0, 0, ALLOW}}}, {2, {{0x61, 0, 0, 16}, {6, 0, 0, ALLOW}}},                // scratch words: outside, never written
        {4, {{0x15, 1, 0, 0}, {0x02, 0, 0, 1}, {0x60, 0, 0, 1}, {0x16, 0, 0, 0}}},                                    // written on one way only
        {2, {{0x34, 0, 0, 0}, {6, 0, 0, ALLOW}}}, {2, {{0x94, 0, 0, 3}, {6, 0, 0, ALLOW}}}, {2, {{0x64, 0, 0, 32}, {6, 0, 0, ALLOW}}}, {2, {{0xffff, 0, 0, 0}, {6, 0, 0, ALLOW}}}, {1, {{0x0e, 0, 0, 0}}}};
    for (int i = 0; i < NELEM(t); i++) { s64 e = load(t[i].p, t[i].n, 0); if (e != -22) { dprintf(1, "  broken filter %d: %ld\n", i, e); exit(1); } } MUST(SC(157, 21, 0, 0, 0, 0, 0) == 0); }
// Random programs: a second, naive checker and interpreter must agree with the kernel about every one of them.
static u64 seed = 88172645463325252; static u32 rnd(u32 n) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (seed >> 11) % n; }
static bool sound(const struct bpf *p, int n) {
    static u16 w[64]; memset(w, 255, sizeof w); u16 h = 0;
    for (int i = 0; i < n; i++) {
        int c = p[i].code; u32 k = p[i].k; h &= w[i]; bool jump = (c & 7) == 5;
        if (jump) { int op = c >> 4; if (op > 4 || (c & 15) > 13 || (c & 7) != 5 || (!op && c != 5)) return false; if (!op) { if (k > 63 || i + 1 + (int)k >= n) return false; w[i + 1 + k] &= h; } else { if (i + 1 + p[i].jt >= n || i + 1 + p[i].jf >= n) return false; w[i + 1 + p[i].jt] &= h; w[i + 1 + p[i].jf] &= h; } h = 0xffff; }
        else if ((c & 7) == 4) { int op = c >> 4; if (c > 0xff || op == 9 || op > 10 || (op == 8 && c != 0x84)) return false; if (c == 0x34 && !k) return false; if ((c == 0x64 || c == 0x74) && k > 31) return false; }
        else if (c == 0x20) { if (k % 4 || k > 60) return false; } else if (c == 2 || c == 3) { if (k > 15) return false; h |= 1 << k; } else if (c == 0x60 || c == 0x61) { if (k > 15 || !(h & 1 << k)) return false; }
        else if (c != 0 && c != 1 && c != 0x80 && c != 0x81 && c != 7 && c != 0x87 && c != 6 && c != 0x16) return false;
    }
    return (p[n - 1].code & ~16) == 6; }
static u32 judge(const struct bpf *p, const u32 *d) {
    u32 a = 0, x = 0, m[16] = {0};
    for (int i = 0;; i++) { int c = p[i].code; u32 k = p[i].k, s = c & 8 ? x : k; bool y;
        if (c == 0x20) a = d[k / 4]; else if (c == 0) a = k; else if (c == 1) x = k; else if (c == 0x80) a = 64; else if (c == 0x81) x = 64; else if (c == 0x60) a = m[k]; else if (c == 0x61) x = m[k]; else if (c == 2) m[k] = a; else if (c == 3) m[k] = x; else if (c == 7) x = a; else if (c == 0x87) a = x; else if (c == 6) return k; else if (c == 0x16) return a;
        else if (c == 5) i += k; else if ((c & 7) == 5) { y = c >> 4 == 1 ? a == s : c >> 4 == 2 ? a > s : c >> 4 == 3 ? a >= s : (a & s) != 0; i += y ? p[i].jt : p[i].jf; }
        else switch (c >> 4) { case 0: a += s; break; case 1: a -= s; break; case 2: a *= s; break; case 3: if (!s) return 0; a /= s; break; case 4: a |= s; break; case 5: a &= s; break; case 6: a <<= s & 31; break; case 7: a >>= s & 31; break; case 8: a = -a; break; case 10: a ^= s; break; } } }
static void f_fuzz(void) {
    static const u16 codes[] = {0x20, 0x20, 0x20, 0, 1, 0x80, 0x81, 2, 3, 0x60, 0x61, 7, 0x87, 6, 0x16, 4, 0xc, 0x14, 0x1c, 0x24, 0x2c, 0x34, 0x3c, 0x44, 0x4c, 0x54, 0x5c, 0x64, 0x6c, 0x74, 0x7c, 0x84, 0xa4, 0xac, 5, 0x15, 0x1d, 0x25, 0x2d, 0x35, 0x3d, 0x45, 0x4d}; int ran = 0, died = 0, bad = 0;
    for (int it = 0; it < 3000; it++) {
        struct bpf p[24] = {{0x20, 0, 0, 0}, {0x15, 1, 0, 110}, {6, 0, 0, ALLOW}}; int n = 4 + rnd(20), st; u32 a[4] = {rnd(4), rnd(~0u), rnd(1 << 16), 1u << rnd(32)};    // the guard keeps exit() working
        for (int i = 3; i < n; i++) { int c = rnd(400) ? codes[rnd(NELEM(codes))] : rnd(rnd(2) ? 256 : 65536), l = n - i; bool j = (c & 7) == 5; p[i] = (struct bpf){c, rnd(50) ? rnd(l) / 2 : rnd(256), rnd(50) ? rnd(l) / 2 : rnd(256), !rnd(60) ? rnd(~0u) : c == 5 ? rnd(l) / 2 : j ? a[rnd(4)] : c == 0x20 ? rnd(16) * 4 : (c & 0xe7) == 0x64 ? rnd(32) : (c & ~0x63) == 0 ? rnd(rnd(3) ? 4 : 17) : a[rnd(4)]}; }
        if (rnd(30)) { p[n - 1] = (struct bpf){6, 0, 0, rnd(3) ? ERRNO | rnd(4000) : a[1]}; if (rnd(2) && n > 5) { p[n - 1] = (struct bpf){0x16, 0, 0, 0}; p[n - 2] = (struct bpf){0x44, 0, 0, ERRNO}; p[n - 3] = (struct bpf){0x54, 0, 0, 0xfff}; } }
        bool ok = sound(p, n); int c = fork(); if (!c) {
            nnp(); s64 e = load(p, n, 0); if (e) exit(e == -22 && !ok ? 1 : 2); if (!ok) exit(3); extern char sys_ip[] __asm__("sys_ip"); u32 d[16] = {110, 0xc000003e, (u32)(u64)sys_ip, (u64)sys_ip >> 32, a[0], a[1], a[2], a[3]}; u32 v = judge(p, d); s64 r, want = v >> 16 == 5 ? -(s64)MIN(v & 0xffff, 4095) : v >> 16 == 0x7ff0 || v >> 16 == 0x7fc0 ? -38 : 0; bool dies = v >> 16 != 5 && v >> 16 < 0x7fc0; dies |= v >> 31; dies |= !want && v >> 16 != 0x7ffc && v >> 16 != 0x7fff && v >> 16 != 5;
            __asm__ volatile("xor %%edx,%%edx; xor %%r10d,%%r10d; xor %%r8d,%%r8d; xor %%r9d,%%r9d; syscall; .globl sys_ip; sys_ip:" : "=a"(r) : "a"(110), "D"((u64)a[1] << 32 | a[0]), "S"((u64)a[3] << 32 | a[2]) : "rcx", "r11", "rdx", "r10", "r8", "r9", "memory");
            exit(dies ? 4 : want || v >> 16 == 5 ? r == want ? 0 : 5 : r > 0 ? 0 : 6); }
        waitpid(c, &st, 0); st &= ~128; if (st == 1 << 8) bad++; else if (st == 31) died++; else if (!st) ran++; else { dprintf(1, "  random filter %d, %d instructions, sound %d: %x\n", it, n, ok, st); for (int i = 0; i < n; i++) dprintf(1, "    {0x%x, %d, %d, 0x%x},\n", p[i].code, p[i].jt, p[i].jf, p[i].k); exit(1); } }
    dprintf(1, "test: random filters: %d ran, %d ended the program, %d refused\n", ran, died, bad); MUST(ran > 500 && died > 100 && bad > 300); }
// --- namespaces, capabilities, chroot
enum { NEWNS = 0x20000, NEWUSER = 0x10000000, NEWPID = 0x20000000, NEWNET = 0x40000000, NEWIPC = 0x08000000 }; static const char me_[] = "/proc/self/";
static int clone_(u64 fl) { return SC(56, fl | SIGCHLD, 0, 0, 0, 0, 0); }
static s64 put(const char *file, const char *s) { char p[64]; snprintf(p, 64, "%s%s", me_, file); int f = open(p, O_WRONLY, 0); if (f < 0) return f; s64 r = write(f, s, strlen(s)); close(f); return r; }
static u64 nsid(const char *k) { char p[64]; struct stat s; snprintf(p, 64, "%sns/%s", me_, k); return stat(p, &s) ? 0 : s.ino; }
static u64 caps(void) { u32 h[2] = {0x20080522, 0}, d[6] = {0}; SC(125, h, d, 0, 0, 0, 0); return (u64)d[3] << 32 | d[0]; }
static int uid, outer; static u64 ids[4]; static const char *const kind[] = {"user", "pid", "net", "ipc"};
static int inside(u64 fl, void (*fn)(void)) { uid = SC(102, 0, 0, 0, 0, 0, 0); outer = getpid(); for (int i = 0; i < 4; i++) ids[i] = nsid(kind[i]); int c = clone_(fl), st; if (c < 0) return c; if (!c) { fn(); exit(0); } return waitpid(c, &st, 0) == c ? st & ~128 : -1; }
static void maps(void) { char b[64]; snprintf(b, 64, "%d %d 1\n", uid, uid); MUST(SC(102, 0, 0, 0, 0, 0, 0) == 65534); MUST(put("uid_map", b) > 0); MUST(put("uid_map", b) == -1); int g = SC(104, 0, 0, 0, 0, 0, 0); MUST(g == 65534); MUST(put("setgroups", "deny") == 4); MUST(put("setgroups", "allow") == -1); MUST(SC(102, 0, 0, 0, 0, 0, 0) == uid); }
static void n_all(void) {
    char b[128]; int st; MUST(getpid() == 1 && !SC(110, 0, 0, 0, 0, 0, 0) && SC(186, 0, 0, 0, 0, 0, 0) == 1); for (int i = 0; i < 4; i++) { u64 n = nsid(kind[i]); MUST(n && n != ids[i]); }
    MUST(caps() >> 18 & 1 && caps() >> 21 & 1); maps(); snprintf(b, 128, "%suid_map", me_); int f = open(b, 0, 0); s64 n = read(f, b, 127); MUST(n == 33); close(f);
    MUST(kill(outer, 0) == -3 && SC(200, outer, 0, 0, 0, 0, 0) == -3 && SC(121, outer, 0, 0, 0, 0, 0) == -3); MUST(!SC(121, 0, 0, 0, 0, 0, 0));     // the outside cannot be seen, let alone signalled
    int s = SC(41, 2, 1, 0, 0, 0, 0); struct { u16 f, p; u32 ip; u64 z; } a = {2, 0x5000, 0x0100007f, 0}; MUST(s >= 0 && SC(42, s, &a, 16, 0, 0, 0) == -101); a.ip = 0x08080808; MUST(SC(42, s, &a, 16, 0, 0, 0) == -101); int u = SC(41, 2, 2, 0, 0, 0, 0); MUST(SC(44, u, "x", 1, 0, &a, 16) == -101);
    int p[2]; pipe2(p, 0); int c = fork(); if (!c) { if (!fork()) { sleep_ms(30); int pp = SC(110, 0, 0, 0, 0, 0, 0); write(p[1], &pp, 4); exit(5); } exit(0); } MUST(c == 2 && waitpid(2, &st, 0) == 2); int pp = 0; MUST(read(p[0], &pp, 4) == 4 && pp == 1); MUST(waitpid(-1, &st, 0) == 3 && st == 5 << 8);     // orphans come to the first process
    c = fork(); if (!c) { kill(1, SIGKILL); kill(1, SIGTERM); exit(0); } waitpid(c, 0, 0);
    if (!fork()) for (;;) sleep_ms(1000); }                         // must not outlive this process
static int ends[2]; static void n_last(void) { close(ends[0]); if (!fork()) for (;;) sleep_ms(1000); }
static void n_drop(void) { MUST(caps()); MUST(!SC(157, 24, 18, 0, 0, 0, 0) && !SC(157, 23, 18, 0, 0, 0, 0) && SC(157, 23, 19, 0, 0, 0, 0) == 1); u32 h[2] = {0x20080522, 0}, one[6] = {1u << 18, 1u << 18}, two[6] = {3u << 18, 3u << 18}; MUST(!SC(126, h, one, 0, 0, 0, 0) && caps() == 1 << 18); MUST(SC(126, h, two, 0, 0, 0, 0) == -1);
    MUST(!SC(161, "/tmp", 0, 0, 0, 0, 0)); MUST(nocaps()); MUST(SC(161, "/", 0, 0, 0, 0, 0) == -1 && SC(272, NEWPID, 0, 0, 0, 0, 0) == -1 && SC(272, NEWNET, 0, 0, 0, 0, 0) == -1 && SC(169, 0xfee1dead, 672274793, 0, 0, 0, 0) == -1); MUST(SC(126, h, one, 0, 0, 0, 0) == -1); }
static void n_jail(void) {
    struct stat s; char b[64]; mkdir("/tmp/jail", 0755); mkdir("/tmp/jail/in", 0755); int f = open("/tmp/jail/f", O_CREAT | O_WRONLY, 0644); close(f); symlink("/f", "/tmp/jail/abs"); symlink("../../../etc/passwd", "/tmp/jail/up"); maps();
    MUST(!SC(161, "/tmp/jail", 0, 0, 0, 0, 0) && !chdir("/")); MUST(!stat("/f", &s) && !stat("/abs", &s) && !stat("../../f", &s) && !stat("/../in/../f", &s)); MUST(stat("/tmp", &s) == -2 && stat("/up", &s) == -2 && stat("../../../tmp", &s) == -2 && stat("/etc/passwd", &s) == -2);
    MUST(getcwd(b, 64) == 2 && !strcmp(b, "/")); MUST(!chdir("in") && getcwd(b, 64) == 4 && !strcmp(b, "/in")); MUST(SC(272, NEWUSER, 0, 0, 0, 0, 0) == -1); int st, c = fork(); if (!c) exit(stat("/tmp", &s) == -2 ? 0 : 1); waitpid(c, &st, 0); MUST(!st); }
static void n_helper(void) {                                        // the way Firefox does it: a helper that shares the directory locks both into its own, vanishing /proc entry
    struct stat s; int st, c = clone_(0x200); if (!c) { MUST(!SC(161, "/proc/self/fdinfo", 0, 0, 0, 0, 0) && !chdir("/")); exit(0); } waitpid(c, &st, 0); MUST(!st);
    MUST(stat("/etc", &s) < 0 && stat("/0", &s) < 0 && stat("/etc/passwd", &s) < 0 && stat("../../etc/passwd", &s) < 0); MUST(open("/new", O_CREAT | O_WRONLY, 0644) < 0 && open("/proc/self/fd/0", 0, 0) < 0 && open("../../bin/sh", 0, 0) < 0); }
static void n_reap(void) { sigaction(SIGCHLD, (void *)1, 0); int st, c = fork(); if (!c) exit(3); MUST(waitpid(c, &st, 0) == -10); c = fork(); if (!c) exit(3); sleep_ms(20); MUST(kill(c, 0) == -3); }
static void n_parent(void) { int p[2]; pipe2(p, 0); int c = fork(); if (!c) { c = fork(); if (!c) { SC(157, 1, SIGKILL, 0, 0, 0, 0); write(p[1], "r", 1); close(p[0]); close(p[1]); for (;;) sleep_ms(1000); } char b; read(p[0], &b, 1); exit(0); } int st; waitpid(c, &st, 0); }
static void n_files(void) {                                         // a descriptor gives no more than it was opened for
    char b[8]; int f = open("/tmp/ro", O_CREAT | O_RDWR | O_TRUNC, 0644); write(f, "keep", 4); int r = open("/tmp/ro", 0, 0); MUST(ftruncate(r, 0) == -22 && SC(285, r, 0, 0, 9000, 0, 0) == -9); char *m = mmap(0, 4096, 1, 1, r, 0); MUST(m[0] == 'k'); MUST((s64)mmap(0, 4096, 3, 1, r, 0) == -13); MUST(SC(10, m, 4096, 3, 0, 0, 0) == -13);
    char *w = mmap(0, 4096, 1, 1, f, 0); MUST(!SC(10, w, 4096, 3, 0, 0, 0)); w[0] = 'K'; MUST(m[0] == 'K'); unlink("/tmp/ro"); int x = SC(319, "x", 0, 0, 0, 0, 0); MUST(SC(72, x, 1033, 2, 0, 0, 0) == -1);
    x = SC(319, "x", 2, 0, 0, 0, 0); MUST(!ftruncate(x, 4096) && !SC(72, x, 1034, 0, 0, 0, 0)); w = mmap(0, 4096, 3, 1, x, 0); MUST(SC(72, x, 1033, 8, 0, 0, 0) == -16); munmap(w, 4096); MUST(!SC(72, x, 1033, 6, 0, 0, 0)); MUST(ftruncate(x, 0) == -1 && ftruncate(x, 8192) == -1 && write(x, "1234", 4) == 4); MUST(lseek(x, 4094, 0) == 4094 && write(x, "1234", 4) <= 2);
    MUST(!SC(72, x, 1033, 9, 0, 0, 0) && SC(72, x, 1034, 0, 0, 0, 0) == 15); MUST(SC(18, x, "z", 1, 0, 0, 0) == -1 && SC(72, x, 1033, 1, 0, 0, 0) == -1 && (s64)mmap(0, 4096, 3, 1, x, 0) == -1); MUST(SC(17, x, b, 4, 0, 0, 0) == 4 && !memcmp(b, "1234", 4)); }
static struct iovec vec[9]; static u64 word = 0x1122334455667788; static int swaps(void *a) { while (!go) { *(void *volatile *)&vec[0].base = a; for (int i = 0; i < 20; i++) __asm__ volatile("pause"); *(void *volatile *)&vec[0].base = &word; for (int i = 0; i < 20; i++) __asm__ volatile("pause"); } return 0; }
static void n_race(void) {                                          // a second thread swaps a good address for a kernel one all the time
    int p[2], r = 0; u64 v; SC(53, 1, 1 | 04000, 0, p, 0, 0); go = 0; vec[0].len = 8; vec[0].base = &word; thread(0, swaps, (void *)0xffff800000100000); u64 t = now_ns(); while (now_ns() - t < 30000000) { if (SC(20, p[1], vec, 1, 0, 0, 0) == 8) { r++; MUST(read(p[0], &v, 8) == 8 && v == word); } } go = 1; join(0); MUST(r); }
int main(int argc, char **argv) {
    int p[2], st; char b[256]; u64 t;
    if (argc > 1 && !strcmp(argv[1], "filtered")) return -PPID(0, 0, 0, 0, 0, 0);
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
    { char nm[32], big[300]; for (int i = 0; i < 40; i++) { snprintf(nm, 32, "/tmp/fill%d", i); close(open(nm, O_CREAT | O_RDWR, 0644)); } mkdir("/tmp/g", 0755); mkdir("/tmp/g/h", 0755); int g = open("/tmp/g/h/f", O_CREAT | O_RDWR, 0644); write(g, "1", 1); char *w = mmap(0, 4096, 1, 1, g, 0), old[256], link[64], *t; SC(79, old, 256, 0, 0, 0, 0); chdir("/tmp/g/h"); OK(!unlink("/tmp/g/h/f") && !rmdir("/tmp/g/h") && !rmdir("/tmp/g"));      // a deleted file in a deleted folder of a deleted folder, all still in use
      for (int i = 0; i < 40; i++) { snprintf(nm, 32, "/tmp/fill%d", i); memset(big, 0x55, 220); snprintf(big, 6, "/tmp/"); big[5] = 0x55; snprintf(big + 200, 20, "%d", i); rename(nm, big); }      // what they gave back is written over
      snprintf(link, 64, "/proc/self/fd/%d", g); char to[256]; OK((t = read_file("/proc/self/maps", 0)) && SC(89, link, to, 256, 0, 0, 0) > 0 && write(g, "2", 1) == 1 && *w == '1' && SC(79, to, 256, 0, 0, 0, 0) > 0); free(t);
      OK(open("new", O_CREAT | O_RDWR, 0644) == -ENOENT && mkdir("new", 0755) == -ENOENT && SC(263, -100, ".", 0x200, 0, 0, 0) < 0 && rename(".", "/tmp/back") < 0 && !chdir("..") && !chdir(old)); munmap(w, 4096); close(g); for (int i = 0; i < 40; i++) { memset(big, 0x55, 220); snprintf(big, 6, "/tmp/"); big[5] = 0x55; snprintf(big + 200, 20, "%d", i); OK(!unlink(big)); } }
    // times of files: set, left alone, now, through a descriptor, in microseconds and in seconds
    { u64 tt[4] = {1, 2, 1000000000, 123456789}; f = open("/tmp/t", O_CREAT | O_WRONLY, 0644); OK(!SC(280, -100, "/tmp/t", tt, 0, 0, 0) && !stat("/tmp/t", &s) && s.mtime == 1000000000 && s.mtn == 123456789); tt[3] = 0x3ffffffe; tt[2] = 5; OK(!SC(280, -100, "/tmp/t", tt, 0, 0, 0) && !stat("/tmp/t", &s) && s.mtime == 1000000000); u64 us[4] = {0, 0, 77, 500000}; OK(!SC(235, "/tmp/t", us, 0, 0, 0, 0) && !stat("/tmp/t", &s) && s.mtime == 77 && s.mtn == 500000000); OK(!SC(132, "/tmp/t", us + 1, 0, 0, 0, 0) && !stat("/tmp/t", &s) && s.mtime == 77 && !s.mtn);
      OK(!SC(280, f, 0, 0, 0, 0, 0) && !stat("/tmp/t", &s) && (u64)s.mtime + 5 > wall_s()); tt[3] = 1000000000; OK(SC(280, -100, "/tmp/t", tt, 0, 0, 0) == -22 && SC(280, -100, "/tmp/none", 0, 0, 0, 0) == -ENOENT && SC(280, 99, 0, 0, 0, 0, 0) == -9); close(f); unlink("/tmp/t"); }
    // memory that was only read shares one page of zeros, however often: it must stay zero, and nobody else may get that page
    { u64 np = 70000, bad = 0; volatile u64 *z = mmap(0, np * 4096, 3, 0x22, -1, 0); for (u64 i = 0; i < np; i++) bad += z[i * 512] != 0; munmap((void *)z, np * 4096); u64 *q = mmap(0, 256 * 4096, 3, 0x22, -1, 0); for (int i = 0; i < 256; i++) q[i * 512] = i + 1; z = mmap(0, 256 * 4096, 3, 0x22, -1, 0); for (int i = 0; i < 256; i++) bad += z[i * 512] != 0; for (int i = 0; i < 256; i++) bad += q[i * 512] != (u64)i + 1; OK(!bad); munmap(q, 256 * 4096); munmap((void *)z, 256 * 4096); }
    // signals: handler, EINTR, fault, default action
    sigaction(SIGUSR1, on_sig, 0); kill(getpid(), SIGUSR1); OK(got == SIGUSR1);
    { u64 m = 1ull << (SIGCHLD - 1), none = 0, old; sigaction(SIGCHLD, on_sig, 0); SC(14, 0, &m, &old, 8, 0, 0); got = 0; int k = fork(); if (!k) exit(0); sleep_ms(30); struct { u64 *m, n; } sm = {&none, 8}; u64 ts[2] = {2, 0}; t = now_ns(); s64 r = SC(270, 0, 0, 0, 0, ts, &sm); OK(r == -EINTR && got == SIGCHLD && now_ns() - t < 1000000000); SC(14, 2, &old, 0, 8, 0, 0); waitpid(k, &st, 0); sigaction(SIGCHLD, 0, 0); }     // a blocked signal gets in while pselect waits; make -j needs it
    int me = getpid(); c = fork(); if (!c) { sleep_ms(20); kill(me, SIGUSR1); exit(0); } got = 0; u64 ts[2] = {5, 0}; OK(SC(35, ts, 0, 0, 0, 0, 0) == -EINTR && got == SIGUSR1); waitpid(c, 0, 0);
    c = fork(); if (!c) { SC(1, 1, 8, 1, 0, 0, 0); *(volatile int *)8 = 1; exit(0); } waitpid(c, &st, 0); OK((st & 127) == SIGSEGV);
    // threads and futexes
    t = now_ns(); for (int i = 0; i < 4; i++) thread(i, tfn, 0); for (int i = 0; i < 4; i++) join(i); OK(count == 80000); dprintf(1, "test: 80000 contended lock/unlock in %lu us\n", (now_ns() - t) / 1000);
    // locks that belong to somebody
    count = 0; for (int i = 0; i < 4; i++) thread(i, pifn, 0); for (int i = 0; i < 4; i++) join(i); OK(count == 80000 && !pil); { u32 l = 0; int me2 = SC(186, 0, 0, 0, 0, 0, 0); OK(!SC(202, &l, 0x86, 0, 0, 0, 0) && l == (u32)me2); OK(SC(202, &l, 0x86, 0, 0, 0, 0) == -35); OK(!SC(202, &l, 0x87, 0, 0, 0, 0) && !l && SC(202, &l, 0x87, 0, 0, 0, 0) == -EPERM); l = 0x3ffffff0; OK(SC(202, &l, 0x86, 0, 0, 0, 0) == -3); pil = 0; thread(0, piheld, 0); sleep_ms(30); u64 to[2]; SC(228, 0, to, 0, 0, 0, 0); to[1] += 50000000; if (to[1] >= 1000000000) { to[0]++; to[1] -= 1000000000; } OK(SC(202, &pil, 0x86, 0, to, 0, 0) == -110); OK(SC(202, &pil, 0x88, 0, 0, 0, 0) == -EAGAIN); OK(!SC(202, &pil, 0x86, 0, 0, 0, 0)); SC(202, &pil, 0x87, 0, 0, 0, 0); join(0); OK(!pil); }
    // sh -n only reads
    { static char *const how[3][4] = {{"sh", "-c", "exit 7", 0}, {"sh", "-nc", "exit 7", 0}, {"sh", "-nc", "if true; then", 0}}; static const int want[3] = {7, 0, 2}; for (int i = 0; i < 3; i++) { int k = fork(); if (!k) { close(2); execvp("/bin/sh", (char **)how[i]); exit(99); } waitpid(k, &st, 0); OK((st >> 8 & 255) == want[i]); } }
    // the log keeps its start and its end
    { int k = open("/dev/kmsg", O_RDWR, 0); char line[128]; for (int i = 0; i < 3000; i++) { int n = snprintf(line, 128, "fill %06d ...............................................................................\n", i); write(k, line, n); } write(k, "the very last line\n", 19); close(k); u64 n = 0; char *t = read_file("/dev/kmsg", &n); OK(t && n > 200000 && !strncmp(t, "CongOS kernel", 13) && strstr(t, "the very last line") && strstr(t, "fill 002999") && strstr(t, "fill 000100 ") && !strstr(t, "fill 000400 ") && strstr(t, "fill 000700 ")); free(t); }
    // waiters must survive a fork, which moves the page the futex is on
    for (int i = 0; i < 4; i++) thread(i, waiter, 0); sleep_ms(20); c = fork(); if (!c) { sleep_ms(60); exit(0); } gate = 1; SC(202, &gate, 0x81, 100, 0, 0, 0); for (int i = 0; i < 100 && woken < 4; i++) sleep_ms(1); OK(woken == 4); if (woken == 4) for (int i = 0; i < 4; i++) join(i); waitpid(c, 0, 0);
    // real parallelism with floating point state
    int nc = 0; u8 mask[16] = {0}; SC(204, 0, 16, mask, 0, 0, 0); for (int i = 0; i < 128; i++) nc += mask[i / 8] >> (i & 7) & 1; nc = MIN(nc, 12);
    thread(0, spin, 0); sleep_ms(50); stop = 1; join(0); u64 one = *(u64 *)big; stop = 0; for (int i = 0; i < nc; i++) thread(i, spin, (void *)(u64)i); sleep_ms(50); stop = 1; u64 sum = 0; for (int i = 0; i < nc; i++) { join(i); sum += ((u64 *)big)[512 * i]; }
    dprintf(1, "test: %d threads run %lu.%lux as fast as one\n", nc, sum / one, sum * 10 / one % 10);
    // poll, epoll, unix sockets with descriptor passing
    int sv[2]; OK(!SC(53, 1, 1, 0, sv, 0, 0)); struct pollfd pf = {sv[0], POLLIN, 0}; t = now_ns(); OK(poll(&pf, 1, 20) == 0 && now_ns() - t >= 20000000); write(sv[1], "q", 1); OK(poll(&pf, 1, -1) == 1 && pf.revents == POLLIN && read(sv[0], b, 9) == 1); int gone[2]; OK(!SC(53, 1, 1, 0, gone, 0, 0)); close(gone[1]); OK(SC(44, gone[0], "x", 1, 0x4000, 0, 0) == -EPIPE); close(gone[0]);      // a dead program without a mask for SIGPIPE would end the test here
   
    int ep = SC(291, 0, 0, 0, 0, 0, 0); struct __attribute__((packed)) { u32 e; u64 d; } ev = {1, 77}, out[4]; OK(!SC(233, ep, 1, sv[0], &ev, 0, 0)); OK(SC(232, ep, out, 4, 0, 0, 0) == 0); write(sv[1], "z", 1); OK(SC(232, ep, out, 4, 100, 0, 0) == 1 && out[0].d == 77 && SC(232, ep, out, 4, 0, 0, 0) == 1); read(sv[0], b, 1); OK(SC(232, ep, out, 4, 0, 0, 0) == 0);
    pipe2(p, 0); struct { u64 l; int lv, ty, fd, pad; } cm = {20, 1, 1, p[0], 0}; struct iovec iv = {"f", 1}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } mh = {0, 0, &iv, 1, &cm, 24, 0}; OK(SC(46, sv[1], &mh, 0, 0, 0, 0) == 1); iv.base = b; cm.fd = -1; OK(SC(47, sv[0], &mh, 0, 0, 0, 0) == 1 && cm.fd > 2); write(p[1], "via", 3); OK(read(cm.fd, b, 9) == 3 && !memcmp(b, "via", 3));
    // terminal
    int mt = open("/dev/ptmx", O_RDWR | O_NOCTTY, 0), id = -1; OK(mt >= 0 && !ioctl(mt, 0x80045430, &id)); int z = 0; ioctl(mt, 0x40045431, &z); snprintf(b, 32, "/dev/pts/%d", id); int sl = open(b, O_RDWR | O_NOCTTY, 0); OK(sl >= 0); write(mt, "ab\x7f" "c\r", 5); OK(read(sl, b, 99) == 3 && !memcmp(b, "ac\n", 3)); OK(read(mt, b, 99) == 8 && !memcmp(b, "ab\b \bc\r\n", 8)); close(sl); close(mt);
    // sound: the buffer size follows the format, in the order in which ALSA asks (only where there is a sound device). UDP: no promise to split what is too long
    int snd = open("/dev/dsp", O_WRONLY | O_NONBLOCK, 0); if (snd >= 0) { static char quiet[16384]; int ch = 6, size = 0x4000c, fmt = 16; ioctl(snd, 0xc0045006, &ch); ioctl(snd, 0xc004500a, &size); ch = 2; ioctl(snd, 0xc0045006, &ch); ioctl(snd, 0xc0045005, &fmt); OK(write(snd, quiet, sizeof quiet) == sizeof quiet); close(snd); dprintf(1, "test: sound device\n"); }
    int udp = SC(41, 2, 2, 0, 0, 0, 0), seg = 1200; OK(udp >= 0 && SC(54, udp, 17, 103, &seg, 4, 0) == -92 && SC(54, udp, 1, 2, &seg, 4, 0) == 0); close(udp);
    // many messages in one call: three packets out, three in, and an empty queue
    { struct { u16 f, p; u32 ip; u64 z; } me = {2, 0, 0x0100007f, 0}, from[4]; u32 ml = 16; int us = SC(41, 2, 2, 0, 0, 0, 0); OK(!SC(49, us, &me, 16, 0, 0, 0) && !SC(51, us, &me, &ml, 0, 0, 0)); char mb[4][8] = {"one", "two!", "three"}; struct iovec mi[4]; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; u32 len, pad; } mm[4]; memset(mm, 0, sizeof mm);
      for (int i = 0; i < 4; i++) { mi[i] = (struct iovec){mb[i], strlen(mb[i])}; mm[i].n = &me; mm[i].nl = 16; mm[i].i = &mi[i]; mm[i].il = 1; } OK(SC(307, us, mm, 3, 0, 0, 0) == 3 && mm[1].len == 4); memset(mb, 0, sizeof mb);
      for (int i = 0; i < 4; i++) { mi[i].len = 8; mm[i].n = &from[i]; mm[i].nl = 16; mm[i].len = 0; } sleep_ms(20); OK(SC(299, us, mm, 4, 0x10000, 0, 0) == 3 && mm[2].len == 5 && !strcmp(mb[0], "one") && !strcmp(mb[2], "three") && from[2].p == me.p); OK(SC(299, us, mm, 4, 0x40, 0, 0) == -11); close(us); }
    // file change notifications
    mkdir("/tmp/w", 0755); int in = SC(294, 0, 0, 0, 0, 0, 0), wd = SC(254, in, "/tmp/w", 0xfff, 0, 0, 0); OK(in >= 0 && wd > 0); f = open("/tmp/w/x", O_CREAT | O_WRONLY, 0644); write(f, "1", 1); close(f); rename("/tmp/w/x", "/tmp/w/y"); unlink("/tmp/w/y"); u32 seen = 0, ck = 0; char eb[2048]; n = read(in, eb, sizeof eb); for (s64 o = 0; o + 16 <= n;) { u32 *e = (u32 *)(eb + o); seen |= e[1]; if (e[1] & 0x40) ck = e[2]; if (e[1] & 0x80) OK(e[2] == ck && ck && !strcmp((char *)(e + 4), "y")); o += 16 + e[3]; } OK((seen & 0x3ca) == 0x3ca); OK(SC(255, in, wd, 0, 0, 0, 0) == 0); close(in); rmdir("/tmp/w");
    // system call filters (no core dumps: nnp() turns them off)
    SAFE(f_rights, 0); SAFE(f_probe, 0); SAFE(f_errno, 0); SAFE(f_trace, 0); SAFE(f_args, 0); SAFE(f_trap, 0); SAFE(f_inherit, 0); SAFE(f_tsync, 0); SAFE(f_tsync_no, 0); SAFE(f_long, 0); SAFE(f_broken, 0); SAFE(f_kill_one, 0);
    SAFE(f_kill, 31); SAFE(f_bad, 31); SAFE(f_untrapped, 31); SAFE(f_blocked, 31); SAFE(f_kill_all, 31); SAFE(f_stack, 31); t = now_ns(); SAFE(f_fuzz, 0); dprintf(1, "test: random filters took %lu ms\n", (now_ns() - t) / 1000000);
    // namespaces
    OK(inside(NEWUSER | NEWPID | NEWNET | NEWIPC, n_all) == 0); OK(inside(NEWUSER, n_drop) == 0); OK(inside(NEWUSER, n_jail) == 0); OK(inside(NEWUSER, n_helper) == 0); unlink("/tmp/jail/f"); unlink("/tmp/jail/abs"); unlink("/tmp/jail/up"); rmdir("/tmp/jail/in"); rmdir("/tmp/jail");
    pipe2(ends, 0); OK(inside(NEWUSER | NEWPID, n_last) == 0); close(ends[1]); t = now_ns(); OK(read(ends[0], b, 1) == 0 && now_ns() - t < 1000000000); close(ends[0]);
    OK(clone_(NEWUSER | 0x200) == -22 && clone_(NEWNS) < 0 && clone_(0x4000000) < 0 && SC(272, 0x80, 0, 0, 0, 0, 0) < 0 && SC(272, NEWNS, 0, 0, 0, 0, 0) < 0 && !SC(272, 0, 0, 0, 0, 0, 0)); OK(SC(158, 0x1001, 1ull << 63, 0, 0, 0, 0) == -1);
    SAFE(n_reap, 0); SAFE(n_parent, 0); SAFE(n_files, 0); SAFE(n_race, 0);
    // speed
    t = now_ns(); for (int i = 0; i < 100000; i++) getpid(); dprintf(1, "test: system call %lu ns\n", (now_ns() - t) / 100000); SAFE(f_speed, 0);
    t = now_ns(); for (int i = 0; i < (int)sizeof big; i += 4096) big[i] = 3; dprintf(1, "test: page fault %lu ns\n", (now_ns() - t) / (sizeof big / 4096));
    t = now_ns(); for (int i = 0; i < 100; i++) { c = fork(); if (!c) exit(0); waitpid(c, 0, 0); } dprintf(1, "test: fork+exit+wait %lu us\n", (now_ns() - t) / 100000);
    dprintf(1, fails ? "SELFTEST FAILED: %d\n" : "SELFTEST PASS\n", fails); return fails;
}
