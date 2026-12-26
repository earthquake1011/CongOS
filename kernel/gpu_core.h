// The graphics part (GFX 9) of AMD's Renoir and Lucienne chips: starting it, address spaces for programs, and running their commands. Included by kernel/gpu.c, and by tools/gpu/core.c, which tries
// the same code from a program through /dev/gpulab. Whoever includes it gives: gr(r), gw(r, v) registers; gv the first 128 MiB of the chip's memory; gv_done() what was written there has arrived;
// gv_fresh() reads there are not old copies; g_ms(n); udelay(us); g_now(); g_say(...) log; g_file(name, &size) a firmware file; g_pages(order, &physical) zeroed memory.
// After Linux's amdgpu driver (psp_v12_0.c, gfxhub_v1_0.c, mmhub_v1_0.c, gfx_v9_0.c, gmc_v9_0.c, soc15d.h), Copyright Advanced Micro Devices, Inc., MIT licence; its text is in kernel/display.c.
#pragma once
#define GC(r) (0x2000 + (r))
#define GC1(r) (0xa000 + (r))
#define MMHUB(r) (0x1a000 + (r))
#define MP0(r) (0x16000 + (r))
enum { MB = 1 << 20, V_QUEUE = 64 * MB, V_CMD = V_QUEUE + 0x1000, V_FENCE = V_QUEUE + 0x2000, V_FW = 65 * MB, V_TABLE = 68 * MB, V_STRAY = 69 * MB, V_CLEAN = V_STRAY + 0x4000, V_TMR = 96 * MB, V_PT = 104 * MB, V_END = 128 * MB,      // the chip's memory; the screen lies at its start
    WINPAGES = 65536, RINGORDER = 5, RINGWORDS = (4096 << RINGORDER) / 4, NPT = (V_END - V_PT) / 4096, NSPACE = 15 };
#define WINDOW 0x40000000ull                                          // where the chip sees our ring and fences
struct cs_extent_def { const unsigned *extent; unsigned reg_index, reg_count; }; enum { SECT_NONE, SECT_CONTEXT }; struct cs_section_def { const struct cs_extent_def *section; int id; };
#include "gpu_clear.h"
static struct { bool on, dead; u64 mc, end, pa; volatile u32 *ring, *note; u32 wp, winused; u64 sent, seen; u32 psp, fence; u8 pt[NPT / 8]; u32 ptused; } G;
struct gspace { u32 root; int id; };                                  // root: number of the first table page; id: the chip's number for this address space, 1 to 15
// --- the security processor: checks AMD's firmware and loads it
static bool psp_answer(void) { for (int i = 0; i < 500; i++) { u32 v = gr(MP0(0x80)); if (v & 0x80000000) return !(v & 0xffff); g_ms(4); } return false; }
static bool psp_do(const char *what, u32 id, const u32 *arg, int n) {
    u32 c = V_CMD / 4, f = (V_QUEUE + G.psp * 4) / 4; for (int i = 0; i < 256; i++) gv[c + i] = 0; gv[c + 2] = id; for (int i = 0; i < n; i++) gv[c + 7 + i] = arg[i]; G.fence++; for (int i = 0; i < 16; i++) gv[f + i] = 0;
    gv[f] = G.mc + V_CMD; gv[f + 1] = (G.mc + V_CMD) >> 32; gv[f + 3] = G.mc + V_FENCE; gv[f + 4] = (G.mc + V_FENCE) >> 32; gv[f + 5] = G.fence; gv_done(); G.psp = (G.psp + 16) % 0x400; gw(MP0(0x83), G.psp);
    int t = 0; for (;; t++) { gv_fresh(); if (gv[V_FENCE / 4] == G.fence) break; if (t == 3000) { g_say("gpu: %s: the security processor does not answer\n", what); return false; } g_ms(1); } u32 st = gv[c + 216]; if (st) g_say("gpu: %s refused, %x\n", what, st); return !st; }
static bool psp_give(const char *what, const u8 *p, u32 n, u32 type) { if (!n || n > MB) return false; for (u32 k = 0; k < (n + 3) / 4; k++) { u32 w = 0; memcpy(&w, p + k * 4, MIN(4u, n - k * 4)); gv[V_FW / 4 + k] = w; } u64 a = G.mc + V_FW; return psp_do(what, 6, (u32[]){a, a >> 32, n, type}, 4); }
static bool psp_open(void) { for (int i = 0; i < 0x3000 / 4; i++) gv[V_QUEUE / 4 + i] = 0; gv_done(); u64 q = G.mc + V_QUEUE; gw(MP0(0x85), q); gw(MP0(0x86), q >> 32); gw(MP0(0x87), 0x1000); gw(MP0(0x80), 2 << 16); g_ms(20); if (!psp_answer()) { g_say("gpu: no queue to the security processor\n"); return false; } G.psp = gr(MP0(0x83)) % 0x400; G.fence = 0; return true; }
static void psp_close(void) { gw(MP0(0x80), 3 << 16); g_ms(20); psp_answer(); }
static void video_where(u32 lo, u32 hi, u32 size), video_find(void);
static bool firmware(void) {
    if (gr(GC1(0x4c00)) & 1) { video_find(); return true; }                             // still there from before a handover
    if (!gr(MP0(0x91)) || (gr(MP0(0x80)) & 0x8000ffff) != 0x80000000) { g_say("gpu: the security processor is not ready\n"); return false; }
    static const struct { const char *n; u8 type; } f[] = {{"sdma", 9}, {"ce", 3}, {"pfp", 2}, {"me", 1}, {"mec", 4}, {"rlc", 8}}; u32 *h[6], *v; u64 l[6], vl = 0; for (int i = 0; i < 6; i++) { h[i] = g_file(f[i].n, &l[i]); if (!h[i] || l[i] < 160 || h[i][0] != l[i] || h[i][6] + (u64)h[i][5] > l[i]) { g_say("gpu: firmware file %s is missing or broken\n", f[i].n); return false; } }
    if (!psp_open()) return false;
    u64 t = G.mc + V_TMR, p = G.pa + V_TMR; bool ok = psp_do("protected memory", 5, (u32[]){t, t >> 32, 4 * MB, 2, p, p >> 32}, 6);
    for (int i = 0; i < 6 && ok; i++) { u32 *x = h[i], n = x[5]; u8 *c = (u8 *)x + x[6];
        if (i == 4) { u32 jo = x[9] * 4, jn = x[10] * 4; ok = jo + (u64)jn <= n && psp_give("mec", c, n - jn, 4) && psp_give("mec table", c + jo, jn, 5); continue; }
        if (i == 5) { for (int k = 0; k < 3 && ok; k++) { u32 s = x[29 + k * 4], o = x[30 + k * 4]; ok = o + (u64)s <= l[5] && psp_give("rlc list", (u8 *)x + o, s, (u8[]){22, 20, 21}[k]); } if (!ok) break; } ok = psp_give(f[i].n, c, n, f[i].type); }
    if (ok && (v = g_file("vcn", &vl)) && vl > 160 && v[0] == vl && v[6] + (u64)v[5] <= vl && psp_give("video", (u8 *)v + v[6], v[5], 13)) video_where(gv[V_CMD / 4 + 218], gv[V_CMD / 4 + 219], vl);      // without it everything but video works
    psp_close(); return ok; }
// --- the memory hubs
static u32 pt_page(void) { for (u32 i = 0; i < NPT; i++) if (!(G.pt[i / 8] >> (i & 7) & 1)) { G.pt[i / 8] |= 1 << (i & 7); G.ptused++; for (int k = 0; k < 1024; k++) gv[(V_PT + i * 4096) / 4 + k] = 0; return i + 1; } return 0; }      // number of a zeroed table page, 0: none left
static void gmask(u32 r, u32 mask, u32 v) { gw(r, (gr(r) & ~mask) | (v & mask)); }
// The chip forgets the addresses of some views. It answers in microseconds, but remembers only the last question: with two at a time, one who decodes and one who draws, the first waited half a second for an
// answer that had been wiped out. So one after the other, without sleeping at first, and an answer that stays away is asked for again.
static bool forget(u32 L, u32 ids) { static bool asked; while (asked) g_ms(1); asked = true; bool ok = false;
    for (int turn = 0; turn < 50 && !ok; turn++) { gw(L + 0x63, 0x7c0000 | ids); gr(L + 0x63); for (int i = 0; i < 100 && !(ok = (gr(L + 0x75) & ids) == ids); i++) udelay(1); for (int i = 0; i < 3 && !ok; i++) { g_ms(1); ok = (gr(L + 0x75) & ids) == ids; } }
    asked = false; if (!ok) { static bool told; if (!told) g_say("gpu: does not answer that it forgot old addresses\n"); told = true; } return ok; }
static bool hub(u32 L, u32 M) {
    u64 t = (G.pa + V_TABLE) | 1, s = G.pa + V_STRAY; gw(L + 0xab, t); gw(L + 0xac, t >> 32); gw(L + 0xcb, WINDOW >> 12); gw(L + 0xcc, WINDOW >> 44); gw(L + 0xeb, (WINDOW >> 12) + WINPAGES - 1); gw(L + 0xec, WINDOW >> 44);
    gw(M + 4, 0); gw(M + 3, 0xffffff); gw(M + 2, 0); gw(M + 5, G.mc >> 18); gw(M + 6, (G.end >> 18) + 1); gw(M - 0x14, s >> 12); gw(M - 0x13, s >> 44); gw(L + 14, s >> 12); gw(L + 15, s >> 44); gmask(L + 8, 1 << 18, 1 << 18);
    gmask(M + 7, 0x3879, 0x3859); gmask(L, 0x3fc0103 | 0x180000, 0x80003); gmask(L + 1, 3, 3); gw(L + 2, 0x80130009); gw(L + 0x17, 1); gmask(L + 0x40, 0x87, 1); gw(L + 0x11, 0xffffffff); gw(L + 0x12, 15); for (int i = 0x13; i < 0x17; i++) gw(L + i, 0);
    for (int i = 0; i < 15; i++) { gmask(L + 0x41 + i, 0x5554ff, 0x555407); for (int k = 0; k < 2; k++) { gw(L + 0xad + i * 2 + k, 0); gw(L + 0xcd + i * 2 + k, 0); gw(L + 0xed + i * 2 + k, k ? 15 : ~0u); } }
    for (int i = 0; i < 18; i++) { gw(L + 0x87 + i * 2, ~0u); gw(L + 0x88 + i * 2, 0x1f); } return forget(L, 1); }
// --- the ring of commands
static u32 P3(u32 op, u32 n) { return 3u << 30 | (n - 1) << 16 | op << 8; }       // n: words that follow
static void put(u32 v) { G.ring[G.wp++ % RINGWORDS] = v; } static void put64(u64 v) { put(v); put(v >> 32); }
static u32 room(void) { return RINGWORDS - 8 - (G.wp - gr(GC(0x1c0))) % RINGWORDS; }
static u32 clean_state(void (*w)(u32)) { u32 n = 0;
#define W(v) (w(v), n++)
    W(P3(0x4a, 1)); W(2u << 28); W(P3(0x28, 2)); W(0x80000000); W(0x80000000); for (const struct cs_extent_def *e = gfx9_SECT_CONTEXT_defs; e->extent; e++) { W(P3(0x69, e->reg_count + 1)); W(e->reg_index - 0xa000); for (u32 i = 0; i < e->reg_count; i++) W(e->extent[i]); } W(P3(0x4a, 1)); W(3u << 28); W(P3(0x12, 1)); W(0); return n; }
static u32 cleanat; static void to_memory(u32 v) { gv[V_CLEAN / 4 + cleanat++] = v; }
static void fence(u64 at, u64 n, u32 tell) { put(P3(0x49, 7)); put(1 << 16 | 1 << 17 | 1 << 21 | 1 << 15 | 0x14 | 5 << 8); put(2 << 29 | tell << 24); put64(at); put64(n); put(0); }
static u64 finish(bool swap) {                                             // a fence behind the commands; its number comes back in G.note when they are done, and an interrupt after it if somebody switched those on
    u64 n = ++G.sent, a = WINDOW + ((u64)4096 << RINGORDER); fence(a, n, 2); if (swap) { put(P3(0x8b, 1)); put(0); } while (G.wp & 7) put(0xffff1000);
    __asm__ volatile("mfence"); gw(GC(0x1054), G.wp); gw(GC(0x1055), 0); return n; }
static bool finished(u64 n) { G.seen = *(volatile u64 *)G.note; return G.seen >= n; }
static bool wait_for(u64 n, u32 ms) { u64 t = g_now(); while (!finished(n)) if (g_now() - t > ms * 1000000ull) return false; return true; }
static void chip_stop(void) { gw(GC(0x1b6), 0x15000000); gw(GC(0x8d), 0x50000000); g_ms(1); G.on = false; }
static void chip_state(const char *why) { g_say("gpu: %s: status %x %x, stalled %x %x %x, engines at %x %x %x, ring %x of %x, done %lu of %lu\n", why, gr(GC(4)), gr(GC(2)), gr(GC(0x19d)), gr(GC(0x19e)), gr(GC(0x19c)), gr(GC(0x1a5)), gr(GC(0x1a6)), gr(GC(0x1a7)), gr(GC(0x1c0)), G.wp, G.seen, G.sent); }
static bool chip_fault(u32 *id, u64 *at) { u32 L = GC(0x840), s = gr(L + 11); if (!s) return false; *id = s >> 20 & 15; *at = ((u64)(gr(L + 13) & 15) << 32 | gr(L + 12)) << 12; g_say("gpu: address space %u: bad address %lx, %s, sender %x, %x\n", *id, *at, s >> 18 & 1 ? "writing" : "reading", s >> 9 & 511, s); gmask(L + 7, 1, 1); return true; }
static bool chip_start(void) {
    G.mc = (u64)(gr(MMHUB(0x82c)) & 0xffffff) << 24; G.end = ((u64)(gr(MMHUB(0x82d)) & 0xffffff) << 24) + 0xffffff; G.pa = (u64)gr(MMHUB(0x817)) << 24; if (!G.mc || !G.pa || G.end - G.mc < 2 * (u64)V_END - 1) { g_say("gpu: unexpected memory layout\n"); return false; } if (!firmware()) return false;
    gw(GC1(0x4c00), gr(GC1(0x4c00)) & ~1u); chip_stop(); u32 r = gr(GC(8)); gw(GC(8), r | 0x10001); (void)gr(GC(8)); g_ms(1); gw(GC(8), r & ~0x10001u); (void)gr(GC(8)); g_ms(1);
    static u64 p, q; if (!G.ring) { G.ring = g_pages(RINGORDER, &p); G.note = g_pages(0, &q); if (!G.ring || !G.note) return false; for (u32 i = 0; i < WINPAGES * 2; i++) gv[V_TABLE / 4 + i] = 0; }
    for (u32 i = 0; i <= 1u << RINGORDER; i++) { u64 e = (i >> RINGORDER ? q : p + i * 4096) | 0x77 | 3ull << 57; gv[V_TABLE / 4 + i * 2] = e; gv[V_TABLE / 4 + i * 2 + 1] = e >> 32; }      // not kept in the chip's cache: a fence must be seen at once. Written at every start
    for (int i = 0; i < 1024; i++) gv[V_STRAY / 4 + i] = 0; cleanat = 0; clean_state(to_memory); gv_done(); if (!hub(MMHUB(0x680), MMHUB(0x82c)) || !hub(GC(0x840), GC(0x980))) { g_say("gpu: a memory hub does not answer\n"); return false; }
    gw(GC(0), 0xff); u64 c = G.mc + V_CLEAN; gw(GC1(0x4ca3), c >> 32); gw(GC1(0x4ca2), c); gw(GC1(0x4ca4), cleanat); gw(GC1(0x4c49), 0); gw(GC1(0x4c00), gr(GC1(0x4c00)) | 1); g_ms(2);
    static const u32 fix[][3] = {{GC(0x680), 0xfffdf3cf, 0x00014104}, {GC(0x682), 0xff7fffff, 0x0a000000}, {GC(0x60d), 0xf00fffff, 0x400}, {GC(0x63e), 0xf3e777ff, 0x24000042}, {GC(0x642), 0xf3e777ff, 0x24000042}, {GC(0x2fc), 0x3fffffff, 1}, {GC(0x2fd), ~0u, 0x04040000}, {GC1(0x2281), 0xff0f, 0}, {GC(0x542), 0xfffffeef, 0x010b0000}, {GC(0xb04), ~0u, 0}, {GC(0xb03), ~0u, 0x3120}, {GC(0x70c), ~0u, 0xcccc}}; for (u32 i = 0; i < NELEM(fix); i++) gmask(fix[i][0], fix[i][1], fix[i][2]);      // AMD's corrections for this chip
    gw(GC1(0x2200), 0xe0000000); for (u32 i = 0; i < 16; i++) { gw(GC(0x22), i << 4); gw(GC(0x30d), 3 << 3 | 1 << 12); gw(GC(0x30a), i ? 0x20001000 : 0); } gw(GC(0x22), 0);      // unaligned addresses are allowed; a wrong one is reported once and skipped, not tried for ever
    for (u32 i = 0; i < RINGWORDS; i++) G.ring[i] = 0xffff1000; *(volatile u64 *)G.note = G.sent; G.wp = 0; int o = RINGORDER + 9; u32 k = o | (o - 2) << 8; u64 n = WINDOW + ((u64)4096 << RINGORDER); gw(GC(0x1c1), 0); gw(GC(0x1051), 0); gw(GC(0x1041), k); gw(GC(0x1054), 0); gw(GC(0x1055), 0); gw(GC(0x1043), n + 64); gw(GC(0x1044), 0); gw(GC(0x1046), n + 128); gw(GC(0x1047), 0); g_ms(1); gw(GC(0x1041), k);
    gw(GC(0x1040), WINDOW >> 8); gw(GC(0x10b1), 0); gmask(GC(0x1059), 1 << 30, 0); gw(GC(0x10ae), 7); gw(GC(0x104b), 1); gw(GC(0x8d), 0); g_ms(2); gw(GC(0x1b6), 0); g_ms(1);      // the compute engine first: it prepares the scratch memory for the others
    clean_state(put); put(P3(0x11, 3)); put(3); put(0x8000); put(0x8000); put(P3(0x79, 2)); put(2 << 28 | 0x243); put(0); if (!wait_for(finish(false), 1000)) { chip_state("the command processor does not start"); chip_stop(); return false; } G.on = true; return true; }
// --- address spaces: four levels of tables with 512 entries, like the processor's own
static u64 pt_get(u32 page, u32 i) { u32 a = (V_PT + (page - 1) * 4096 + i * 8) / 4; return gv[a] | (u64)gv[a + 1] << 32; } static void pt_set(u32 page, u32 i, u64 v) { u32 a = (V_PT + (page - 1) * 4096 + i * 8) / 4; gv[a] = v; gv[a + 1] = v >> 32; }
static bool space_new(struct gspace *s, int id) { s->id = id; return (s->root = pt_page()) != 0; }
static u32 pt_walk(struct gspace *s, u64 va, bool make) { u32 p = s->root; for (int sh = 39; sh > 12; sh -= 9) { u64 e = pt_get(p, va >> sh & 511); if (!e) { if (!make) return 0; u32 n = pt_page(); if (!n) return 0; e = (G.pa + V_PT + (u64)(n - 1) * 4096) | 1; pt_set(p, va >> sh & 511, e); } p = ((e & 0xfffffffff000) - G.pa - V_PT) / 4096 + 1; } return p; }
static struct { u32 root, page; u64 at; } lastpt;                    // the table used last: most pages come in a row, and reading tables is slow
static bool space_map(struct gspace *s, u64 va, u64 phys, u64 flags) { u32 p = lastpt.root == s->root && lastpt.at == va >> 21 ? lastpt.page : pt_walk(s, va, true); if (p) { lastpt.root = s->root; lastpt.at = va >> 21; lastpt.page = p; } if (!p) return false; pt_set(p, va >> 12 & 511, phys ? phys | flags : 0); return true; }      // one page; phys 0 takes it away. flags: 0x77 = valid, the computer's memory, coherent, may be run, read, written
static void pt_drop(u32 page, int level) { if (level) for (u32 i = 0; i < 512; i++) { u64 e = pt_get(page, i); if (e) pt_drop(((e & 0xfffffffff000) - G.pa - V_PT) / 4096 + 1, level - 1); } G.pt[(page - 1) / 8] &= ~(1 << ((page - 1) & 7)); G.ptused--; }
static void space_free(struct gspace *s) { lastpt.root = 0; if (s->root) pt_drop(s->root, 3); s->root = 0; }
static void reg(u32 r, u32 v) { put(P3(0x37, 4)); put(1 << 30 | 1 << 20); put(r); put(0); put(v); }
struct gib { u64 va; u32 words; bool ce; };
static u64 run(struct gspace *s, const struct gib *ib, int n, bool preamble, u64 also, u32 video) {      // programs give their commands as buffers in their own address space
    u32 L = GC(0x840), e = 4; u64 root = (G.pa + V_PT + (u64)(s->root - 1) * 4096) | 1; if (video) { u64 f = WINDOW + ((u64)4096 << RINGORDER) + 256; put(P3(0x3c, 6)); put(1 << 4 | 5); put64(f); put(video); put(~0u); put(4); } reg(L + 0xab + s->id * 2, root); reg(L + 0xac + s->id * 2, root >> 32); put(P3(0x3c, 6)); put(1 << 8 | 1 << 6 | 3); put(L + 0x63 + e); put(L + 0x75 + e); put(0x7c0000 | 1 << s->id); put(1 << s->id); put(32); put(P3(0x42, 1)); put(0);
    put(P3(0x28, 2)); put(0x81018003 | (preamble ? 0x10000000 : 0)); put(0); for (int i = 0; i < n; i++) { put(P3(ib[i].ce ? 0x33 : 0x3f, 3)); put64(ib[i].va); put(ib[i].words | s->id << 24); } if (also) fence(also, G.sent + 1, 0); return finish(true); }      // also: a second place for the number, where the program looks by itself; video: the chip first waits until the video part has done this job
