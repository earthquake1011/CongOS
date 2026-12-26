// The command processor of the graphics part: starts it and hands it commands. After gfx_v9_0.c and soc15d.h of Linux's amdgpu driver, Copyright Advanced Micro Devices, Inc., MIT licence
// (text in kernel/display.c).
#pragma once
#include "hub.h"
struct cs_extent_def { const unsigned *extent; unsigned reg_index, reg_count; }; enum { SECT_NONE, SECT_CONTEXT }; struct cs_section_def { const struct cs_extent_def *section; int id; };
#include "clearstate_gfx9.h"                                         // AMD's table, unchanged
enum { CPRING = 70 << 20, RINGWORDS = 16384, CPNOTE = CPRING + (1 << 20), CLEAN = CPNOTE + 0x4000 };
static u32 wp, nfence; static u32 P3(u32 op, u32 n) { return 3u << 30 | (n - 1) << 16 | op << 8; }       // n: words that follow
static void put(u32 v) { vm[CPRING / 4 + wp++ % RINGWORDS] = v; }
static void put64(u64 v) { put(v); put(v >> 32); }
static void pulse(const char *when) { static const u32 r[] = {GC(0x1a5), GC(0x1a6), GC(0x1a7)}; printf("  %-24s", when); for (int k = 0; k < 3; k++) { printf(" %s", (const char *[]){"PFP", "ME", "CE"}[k]); for (int i = 0; i < 3; i++) printf(" %x", rd(r[k])); } printf("; status %08x %08x, stalled %x %x %x, cp %08x, read %x of %x\n", rd(GC(4)), rd(GC(2)), rd(GC(0x19d)), rd(GC(0x19e)), rd(GC(0x19c)), rd(GC(0x1a0)), rd(GC(0x1c0)), wp); flush(); }
static bool cp_go(const char *what) {                                 // a fence behind the commands, then wait for it
    put(P3(0x49, 7)); put(1 << 16 | 1 << 17 | 1 << 21 | 1 << 15 | 0x14 | 5 << 8); put(1 << 29); put64(mc + CPNOTE); put(++nfence); put(0); put(0); while (wp & 7) put(0xffff1000);
    settle(); u64 t = now_ns(); wr(GC(0x1054), wp); wr(GC(0x1055), 0); bool ok = false; while (now_ns() - t < 1000000000 && !ok) { fresh(); ok = vm[CPNOTE / 4] == nfence; } t = now_ns() - t; printf("%-34s %s after %lu us\n", what, ok ? "done" : "NOT DONE", t / 1000); if (!ok) { pulse("stuck"); faults(); } flush(); return ok; }
static void cp_off(void) { wr(GC(0x1b6), 0x15000000); wr(GC(0x8d), 0x50000000); sleep_ms(1); printf("command processor halted, status %08x\n", rd(GC(4))); }
// Starts the graphics part afresh, as Linux does after a hang: nothing of an earlier try stays behind. The screen has nothing to do with it.
static void gfx_reset(void) { if (!go) return; wr(GC1(0x4c00), rd(GC1(0x4c00)) & ~1u); wr(GC(0x1b6), 0x15000000); wr(GC(0x8d), 0x50000000); sleep_ms(1); u32 r = rd(GC(8)); wr(GC(8), r | 0x10001); (void)rd(GC(8)); sleep_ms(1); wr(GC(8), r & ~0x10001u); (void)rd(GC(8)); sleep_ms(1); wr(GC1(0x4c00), rd(GC1(0x4c00)) | 1); sleep_ms(2); printf("graphics part reset, status %08x %08x\n", rd(GC(4)), rd(GC(2))); flush(); }
// The state every program starts from. It lies in memory for the list controller, and goes through the ring once.
static u32 clean_state(void (*w)(u32)) { u32 n = 0;
#define W(v) (w(v), n++)
    W(P3(0x4a, 1)); W(2u << 28); W(P3(0x28, 2)); W(0x80000000); W(0x80000000); for (const struct cs_extent_def *e = gfx9_SECT_CONTEXT_defs; e->extent; e++) { W(P3(0x69, e->reg_count + 1)); W(e->reg_index - 0xa000); for (u32 i = 0; i < e->reg_count; i++) W(e->extent[i]); }
    W(P3(0x4a, 1)); W(3u << 28); W(P3(0x12, 1)); W(0); return n; }
static u32 cleanat; static void to_memory(u32 v) { if (go) vm[CLEAN / 4 + cleanat] = v; cleanat++; }
static void cp_on(void) {
    printf("command processor\n"); set("register patience", GC(0), 0xff); bits("list controller, short stop", GC1(0x4c00), 1, 0); if (go) sleep_ms(2); cleanat = 0; clean_state(to_memory); if (go) settle(); set("clean state, address high", GC1(0x4ca3), (mc + CLEAN) >> 32); set("clean state, address", GC1(0x4ca2), mc + CLEAN); set("clean state, words", GC1(0x4ca4), cleanat); set("clock gating off", GC1(0x4c49), 0); bits("list controller", GC1(0x4c00), 1, 1); if (go) sleep_ms(2);
    bits("address layout", GC(0x63e), 0xf3e777ff, 0x24000042); if (!go) { bits(0, GC(0x642), 0xf3e777ff, 0x24000042); } else bits("address layout, reading", GC(0x642), 0xf3e777ff, 0x24000042);
    if (go) { wr(GC(0x1b6), 0x15000000); for (int i = 0; i < RINGWORDS; i++) vm[CPRING / 4 + i] = 0xffff1000; for (int i = 0; i < 1024; i++) vm[CPNOTE / 4 + i] = 0; } u32 c = 13 | 11 << 8; u64 b = (mc + CPRING) >> 8;
    set("write pointer delay", GC(0x1c1), 0); set("its address space", GC(0x1051), 0); set("ring control", GC(0x1041), c); set("write pointer", GC(0x1054), 0); set(0, GC(0x1055), 0); set("report read pointer to", GC(0x1043), mc + CPNOTE + 64); set(0, GC(0x1044), (mc + CPNOTE + 64) >> 32 & 0xffff); set(0, GC(0x1046), mc + CPNOTE + 128); set(0, GC(0x1047), (mc + CPNOTE + 128) >> 32); if (go) sleep_ms(1);
    set("ring control", GC(0x1041), c); set("ring address", GC(0x1040), b); set("ring address, high", GC(0x10b1), b >> 32); bits("doorbell off", GC(0x1059), 1 << 30, 0); set("contexts", GC(0x10ae), 7); set("device number", GC(0x104b), 1); wp = 0; set("compute engine runs", GC(0x8d), 0);      // the prefetch parser waits until this one has prepared the scratch memory they share
    if (go) { sleep_ms(2); pulse("halted"); } bits("engines run", GC(0x1b6), 0x15000000, 0); if (go) { sleep_ms(1); pulse("running"); clean_state(put); put(P3(0x11, 3)); put(3); put(0x8000); put(0x8000); put(P3(0x79, 2)); put(2 << 28 | 0x243); put(0); cp_go("clean state"); } }
