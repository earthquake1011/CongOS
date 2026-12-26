// Tries kernel/gpu_core.h, the heart of the driver, from a program: two address spaces with the same addresses and different memory, a program that reads where it must not, and many jobs.
//   core CARDS.bin PICTURE.png
#include "lab.h"
#include "../../user/lib/gfx.h"
static volatile u32 *gv; static u32 gr(u32 r) { return rd(r); } static void gw(u32 r, u32 v) { wr(r, v); } static void udelay(u64 n) { for (u64 t = now_ns() + n * 1000; now_ns() < t;) __asm__ volatile("pause"); } static void g_ms(int n) { sleep_ms(n); } static u64 g_now(void) { return now_ns(); }
#define g_say(...) (printf(__VA_ARGS__), flush())
static void gv_fresh(void) { wr(0xf20 + 0xd1, 1); __asm__ volatile("mfence"); } static void gv_done(void) { __asm__ volatile("sfence"); (void)gv[(65 << 20) / 4 - 1]; __asm__ volatile("mfence"); sleep_ms(1); }
static void *g_file(const char *n, u64 *l) { char p[100]; snprintf(p, 100, "/lib/firmware/amdgpu/renoir_%s.bin", n); return read_file(p, l); }
static void *g_pages(int o, u64 *phys) { u64 a[4] = {o}; if (SC(16, lab, 2, a, 0, 0, 0) < 0) return 0; *phys = a[0]; void *p = mmap(0, 4096ull << o, 3, 1, lab, (1ull << 41) + a[0]); return (s64)p < 0 && (s64)p > -4096 ? 0 : p; }
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((u64)(a) - 1))
#include "../../kernel/gpu_core.h"
#include "../../kernel/gpu_video.h"
enum { PW = 1920, PH = 1080, PICPAGES = (PW * PH * 4 + 4095) / 4096 };
#define VA 0x123456000ull                                             // the same in both spaces: commands, code, picture
static struct prog { struct gspace s; u32 *mem; u64 phys; } P[2]; static u32 *cb; static void sh(u32 r, u32 v) { *cb++ = P3(0x76, 2); *cb++ = r - 0x2c00; *cb++ = v; }
static u32 commands(struct prog *p, int w, int h, u64 to) {          // what Mesa would write
    cb = p->mem; *cb++ = P3(0x58, 6); *cb++ = 1 << 29 | 1 << 27 | 1 << 22 | 1 << 23 | 1 << 18; *cb++ = ~0u; *cb++ = 0xff; *cb++ = 0; *cb++ = 0; *cb++ = 10; u64 c = (VA + 4096) >> 8; *cb++ = P3(0x76, 3); *cb++ = 0x20c; *cb++ = c; *cb++ = c >> 32;
    sh(0x2e12, 7 | 3 << 6 | 0xc0 << 12 | 1 << 21); sh(0x2e13, 4 << 1 | 1 << 7 | 1 << 8); sh(0x2e15, 0); sh(0x2e16, ~0u); sh(0x2e17, ~0u); sh(0x2e19, ~0u); sh(0x2e1a, ~0u); sh(0x2e18, 0); sh(0x2e07, 64); sh(0x2e08, 1); sh(0x2e09, 1); sh(0x2e40, to); sh(0x2e41, to >> 32); sh(0x2e42, w); sh(0x2e43, h);
    *cb++ = P3(0x15, 4); *cb++ = w / 64; *cb++ = h; *cb++ = 1; *cb++ = 1 | 1 << 2 | 1 << 6; *cb++ = P3(0x46, 1); *cb++ = 7 | 4 << 8; while ((cb - p->mem) & 7) *cb++ = 0xffff1000; return cb - p->mem; }
static u32 *page(struct prog *p, int i) { return p->mem + (i < 2 ? i : 2 + PICPAGES - 1 - (i - 2)) * 1024; }        // the picture's pages lie in memory the other way round
static u32 sum(struct prog *p, int w, int h) { u32 s = 0; for (int i = 0; i < w * h; i++) s = s * 31 + page(p, 2 + i / 1024)[i % 1024]; return s; }
static bool job(int k, int w, int h, u64 to, const char *what) { struct gib ib = {VA, commands(&P[k], w, h, to), false}; u64 t = g_now(), f = run(&P[k].s, &ib, 1, false, 0, 0); bool ok = wait_for(f, 1000); printf("%-44s %s, %lu us\n", what, ok ? "done" : "NOT DONE", (g_now() - t) / 1000); if (!ok) chip_state("stuck"); flush(); return ok; }
static void diagnose(void) {                                          // the fence did not come back: was it written, and only not seen?
    if (!G.note) return; volatile u32 *n = G.note; printf("note as seen: %x %x, read pointer %x\n", n[0], n[1], n[16]); for (int i = 0; i < 64; i += 16) __asm__ volatile("clflush %0" :: "m"(n[i])); __asm__ volatile("mfence"); printf("note in memory: %x %x, read pointer %x\n", n[0], n[1], n[16]); u32 id; u64 at; if (!chip_fault(&id, &at)) printf("no bad address reported\n"); gv_fresh();
    int k = 1 << RINGORDER; printf("table: ring %x%08x, note %x%08x; stray page %x %x\nend of the ring:", gv[V_TABLE / 4 + 1], gv[V_TABLE / 4], gv[V_TABLE / 4 + k * 2 + 1], gv[V_TABLE / 4 + k * 2], gv[V_STRAY / 4], gv[V_STRAY / 4 + 1]); for (u32 i = G.wp - 16; i < G.wp; i++) printf(" %x", G.ring[i % RINGWORDS]); printf("\n"); }
int main(int argc, char **v) {
    if (argc < 3 || !lab_open()) return 1; u64 n; u8 *code = (void *)read_file(v[1], &n); if (!code || n > 4096) return 1; gv = mmap(0, 128 << 20, 3, 1, lab, 0); u64 t = g_now(); if (!chip_start()) { diagnose(); chip_stop(); return 1; } printf("started in %lu ms\n", (g_now() - t) / 1000000);
    for (int k = 0; k < 2; k++) { P[k].mem = g_pages(11, &P[k].phys); if (!P[k].mem || !space_new(&P[k].s, k + 1)) return 1; memcpy(P[k].mem + 1024, code, n); for (int i = 0; i < 2 + PICPAGES; i++) if (!space_map(&P[k].s, VA + i * 4096ull, P[k].phys + ((u8 *)page(&P[k], i) - (u8 *)P[k].mem), 0x77)) { printf("no table\n"); return 1; } } gv_done(); printf("tables: %u pages\n", G.ptused);
    bool ok = job(0, PW, PH, VA + 8192, "program 1: a full picture"); u32 a = sum(&P[0], PW, PH), b0 = sum(&P[1], PW, PH); ok &= job(1, 1280, 720, VA + 8192, "program 2: a smaller one, same addresses"); u32 a2 = sum(&P[0], PW, PH), b = sum(&P[1], 1280, 720);
    printf("  program 1's picture %08x, afterwards %08x (%s); program 2's before %08x, after %08x\n", a, a2, a == a2 ? "untouched" : "CHANGED", b0, b); ok &= a == a2 && b != b0; u32 id; u64 at; if (chip_fault(&id, &at)) ok = false;
    bool c = job(1, 1280, 720, 0x777000000ull, "program 2 writes where nothing is"); bool f = chip_fault(&id, &at); printf("  %s\n", f && id == 2 && at >> 24 == 0x777 ? "reported with the right program and address" : "NOT REPORTED"); ok &= f; if (!c) { printf("  starting the chip again\n"); if (!chip_start()) return 1; }
    memset(P[0].mem + 2048, 0, PICPAGES * 4096); ok &= job(0, PW, PH, VA + 8192, "program 1 draws again"); u32 a3 = sum(&P[0], PW, PH); printf("  %s\n", a3 == a ? "the same picture as before" : "ANOTHER PICTURE"); ok &= a3 == a; if (chip_fault(&id, &at)) ok = false;
    struct gib ib[2] = {{VA, commands(&P[0], 64, 8, VA + 8192)}, {VA, commands(&P[1], 64, 8, VA + 8192)}}; t = g_now(); int done = 0; for (; done < 4000; done++) { while (room() < 256) {} u64 m = run(&P[done & 1].s, &ib[done & 1], 1, false, 0, 0); if (done % 16 == 15 && !wait_for(m, 1000)) break; } t = g_now() - t; printf("%d small jobs in turn: %lu us each%s\n", done, t / 1000 / MAX(done, 1), done < 4000 ? ", STUCK" : ""); ok &= done == 4000; if (done < 4000) chip_state("stuck");
    static u32 pic[PW * PH]; commands(&P[0], PW, PH, VA + 8192); job(0, PW, PH, VA + 8192, "last picture"); for (int i = 0; i < PW * PH; i++) pic[i] = page(&P[0], 2 + i / 1024)[i % 1024]; surf s = surf_wrap(pic, PW, PH, PW); u64 l; u8 *q = png_make(&s, &l); int o = open(v[2], O_WRONLY | O_CREAT | O_TRUNC, 0644); write(o, q, l); close(o);
    space_free(&P[0].s); space_free(&P[1].s); printf("tables left: %u pages\n", G.ptused); ok &= !G.ptused; chip_stop(); printf("%s\n", ok ? "PASS" : "FAIL"); return !ok; }
