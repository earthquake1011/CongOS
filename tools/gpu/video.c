// Tries kernel/gpu_video.h, the video part, from a program, step by step. Every line goes to the disk (/root/video.log) before the next step, so that a frozen computer still tells how far it came.
//   video look      only reads; no power is switched
//   video version   asks the power processor for its version
//   video power     power on and off again, nothing else
//   video start [again]     loads the firmware, starts the part, lets it write a register and a number into memory, stops it; three times
#include "lab.h"
static int logfd = -1; static void say(const char *f, ...) { char b[600]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); printf("%s", b); flush(); if (logfd >= 0) { write(logfd, b, strlen(b)); SC(74, logfd, 0, 0, 0, 0, 0); } }
static volatile u32 *gv; static u32 gr(u32 r) { return rd(r); } static void gw(u32 r, u32 v) { if (r >> 8 == 0x162) say("  to the power processor: %x = %x\n", r, v); wr(r, v); } static void udelay(u64 n) { for (u64 t = now_ns() + n * 1000; now_ns() < t;) __asm__ volatile("pause"); } static void g_ms(int n) { sleep_ms(n); } static u64 g_now(void) { return now_ns(); }
#define g_say say
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((u64)(a) - 1))
static void gv_fresh(void) { wr(0xf20 + 0xd1, 1); __asm__ volatile("mfence"); } static void gv_done(void) { __asm__ volatile("sfence"); (void)gv[(65 << 20) / 4 - 1]; __asm__ volatile("mfence"); sleep_ms(1); }
static void *g_file(const char *n, u64 *l) { char p[100]; snprintf(p, 100, "/lib/firmware/amdgpu/renoir_%s.bin", n); return read_file(p, l); }
static void *g_pages(int o, u64 *phys) { u64 a[4] = {o}; if (SC(16, lab, 2, a, 0, 0, 0) < 0) return 0; *phys = a[0]; void *p = mmap(0, 4096ull << o, 3, 1, lab, (1ull << 41) + a[0]); return (s64)p < 0 && (s64)p > -4096 ? 0 : p; }
#include "../../kernel/gpu_core.h"
#include "../../kernel/gpu_video.h"
static void look(void) { say("power processor: message %x, parameter %x, answer %x\nvideo: tiles %x (2 each: no power), power status %x\n", gr(SMU(0x282)), gr(SMU(0x292)), gr(SMU(0x29a)), gr(UVD(1)), gr(UVD(4))); }
static bool version(void) { u32 a = smu(SMU_VERSION), v = gr(SMU(0x292)); say("version: answer %x, %u.%u.%u\n", a, v >> 16 & 255, v >> 8 & 255, v & 255); return a == 1 && v; }
static bool power(void) {
    u32 a = smu(SMU_VIDEO_ON); say("power on: answer %x\n", a); if (a != 1) return false; sleep_ms(20); look(); gw(UVD(0), 0xaaaa5); bool ok = v_wait(UVD(1), 0xfffff, 0xaaaa0, 100); say("tiles for the start %s: %x\n", ok ? "have power" : "HAVE NO POWER", gr(UVD(1))); if (ok) say("video part: version %x, status %x, reset %x, memory %x\n", gr(UVD(0x5c9)), gr(UVD(0x26f)), gr(UVD(0x260)), gr(UVD(0x227)));
    sleep_ms(500); gmask(UVD(4), 3, 1); gw(UVD(0), 0xaaaaa); bool off = v_wait(UVD(1), 0xfffff, 0xaaaaa, 100); say("tiles %s: %x\n", off ? "off again" : "NOT OFF", gr(UVD(1))); a = smu(SMU_VIDEO_OFF); say("power off: answer %x\n", a); look(); return ok && off && a == 1; }
static bool once(int k) {
    u64 t = g_now(); bool ok = video_on(); say("start %d: %s after %lu ms\n", k, ok ? "runs" : "FAILED", (g_now() - t) / 1000000); if (!ok) return false; video_state("started"); gw(UVD(0x1d), 0xcafedead); vput(0x504, 0); vcmd(10); vput(0xc01d, 0xdeadbeef); vcmd(11); vgo();
    bool w = v_wait(UVD(0x1d), ~0u, 0xdeadbeef, 300); say("a register written by its ring: %x, %s\n", gr(UVD(0x1d)), w ? "right" : "WRONG"); if (!w) { video_state("does not fetch"); say("ring control %x; let it fetch\n", gr(UVD(0x269))); gmask(UVD(0x269), 1 << 16, 0); w = v_wait(UVD(0x1d), ~0u, 0xdeadbeef, 300); say("now %x, %s\n", gr(UVD(0x1d)), w ? "right: fetching must be allowed" : "WRONG"); }
    bool f = false; if (w) { t = g_now(); u32 n = vrun(0, 0, 0); while (!(f = vfinished(n)) && g_now() - t < 500000000) {} say("fence %u: %s after %lu us\n", n, f ? "done" : "MISSING", (g_now() - t) / 1000); int i = 0; t = g_now(); for (; f && i < 2000; i++) { while (!vroom()) {} n = vrun(0, 0, 0); if (i % 32 == 31) { u64 u = g_now(); while (!vfinished(n) && g_now() - u < 500000000) {} if (!vfinished(n)) break; } } if (f) { say("%d empty jobs, %lu us each\n", i, (g_now() - t) / 1000 / MAX(i, 1)); f = i == 2000; } }
    if (!f) video_state("stuck"); video_off(); say("stopped: tiles %x\n", gr(UVD(1))); return w && f && (gr(UVD(1)) & 0xfffff) == 0xaaaaa; }
int main(int c, char **v) {
    if (c < 2 || !lab_open()) return 1; logfd = open("/root/video.log", O_WRONLY | O_CREAT | O_APPEND, 0644); say("--- %s\n", v[1]); bool ok = true; look(); if (!strcmp(v[1], "version")) ok = version(); else if (!strcmp(v[1], "power")) ok = version() && power(); else if (!strcmp(v[1], "start")) {
        ok = version(); gv = mmap(0, 128 << 20, 3, 1, lab, 0); if (ok) { ok = chip_start(); say("chip %s, video firmware at %lx, %u bytes\n", ok ? "started" : "DOES NOT START", vid.fw, vid.size); } if (ok) ok = vid.fw != 0; if (ok && c > 2) { u64 l; u32 *x = g_file("vcn", &l); ok = psp_open() && psp_give("video", (u8 *)x + x[6], x[5], 13); if (ok) video_where(gv[V_CMD / 4 + 218], gv[V_CMD / 4 + 219], l); psp_close(); say("firmware loaded again: %d, at %lx\n", ok, vid.fw); } for (int k = 1; ok && k <= 3; k++) ok = once(k); chip_stop(); }
    say("%s\n", ok ? "PASS" : "FAIL"); return !ok; }
