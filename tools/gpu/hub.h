// The two memory hubs (one for graphics, one for everything else): what the chip's own addresses mean. After mmhub_v1_0.c and gfxhub_v1_0.c of Linux's amdgpu driver, Copyright Advanced Micro Devices,
// Inc., MIT licence (text in kernel/display.c). Addresses from f400000000 are the chip's memory. A window of 256 MiB at WINDOW leads through a table of pages to the computer's memory.
#pragma once
#include "lab.h"
#define WINDOW 0x40000000ull
enum { WINPAGES = 65536, TABLE = 68 << 20, STRAY = TABLE + (1 << 20) };       // places in the chip's memory
static u64 mc, mcend, pa; static volatile u32 *vm; static bool go;
static void set(const char *what, u32 r, u32 v) { u32 o = rd(r); if (what) { printf("  %-34s %05x: %08x -> %08x\n", what, r, o, v); flush(); } if (go) wr(r, v); }
static void bits(const char *what, u32 r, u32 mask, u32 v) { set(what, r, (rd(r) & ~mask) | (v & mask)); }
static void fresh(void) { wr(0xf20 + 0xd1, 1); __asm__ volatile("mfence"); }     // forget old copies of the chip's memory
static void settle(void) { __asm__ volatile("sfence"); (void)vm[STRAY / 4]; __asm__ volatile("mfence"); sleep_ms(1); }      // let writes arrive there
static bool chip_open(void) { if (!lab_open()) return false; mc = (u64)(rd(MMHUB(0x82c)) & 0xffffff) << 24; mcend = ((u64)(rd(MMHUB(0x82d)) & 0xffffff) << 24) + 0xffffff; pa = (u64)rd(MMHUB(0x817)) << 24; if (!mc || !pa || mcend - mc != 0x1fffffff) { printf("STOP: unexpected memory layout\n"); return false; } if (!(rd(GC1(0x4c00)) & 1)) { printf("STOP: the firmware is not loaded, \"psp go\" comes first\n"); return false; } vm = mmap(0, 128 << 20, 3, 1, lab, 0); if ((s64)vm < 0 && (s64)vm > -4096) { printf("STOP: no memory window\n"); return false; } return true; }
static bool hub_forget(u32 L, u32 vmids) { wr(L + 0x63, 0x7c0000 | vmids); for (int i = 0; i < 1000; i++) { if ((rd(L + 0x75) & vmids) == vmids) return true; sleep_ms(1); } return false; }       // old translations
static bool hub_on(const char *name, u32 L, u32 M) {                  // L: first register of its second-level cache, M: its memory layout
    printf("%s\n", name); u64 t = (pa + TABLE) | 1; set("table of pages", L + 0xab, t); set("table of pages, high", L + 0xac, t >> 32); set("window from", L + 0xcb, WINDOW >> 12); set(0, L + 0xcc, WINDOW >> 44); set("window to", L + 0xeb, (WINDOW >> 12) + WINPAGES - 1); set(0, L + 0xec, WINDOW >> 44);
    set(0, M + 4, 0); set(0, M + 3, 0xffffff); set(0, M + 2, 0); set("direct range from", M + 5, mc >> 18); set("direct range to", M + 6, (mcend >> 18) + 1); set("stray accesses go to", M - 0x14, (pa + STRAY) >> 12); set(0, M - 0x13, (pa + STRAY) >> 44); set(0, L + 14, (pa + STRAY) >> 12); set(0, L + 15, (pa + STRAY) >> 44); bits(0, L + 8, 1 << 18, 1 << 18);
    bits("first-level cache", M + 7, 0x3879 | 1, 0x3859); bits("second-level cache", L, 0x3fc0103 | 0x180000, 0x80003); bits("forget everything", L + 1, 3, 3); set("cache sizes", L + 2, 0x80130009); set("table reads", L + 0x17, 1); bits("system addresses", L + 0x40, 0x87, 1);
    set(0, L + 0x11, 0xffffffff); set(0, L + 0x12, 15); for (int i = 0x13; i < 0x17; i++) set(0, L + i, 0);
    for (int i = 0; i < 15; i++) { bits(i ? 0 : "address spaces of programs", L + 0x41 + i, 0x555400 | 0xff, 0x555400 | 3 << 1 | 1); set(0, L + 0xad + i * 2, 0); set(0, L + 0xae + i * 2, 0); set(0, L + 0xcd + i * 2, 0); set(0, L + 0xce + i * 2, 0); set(0, L + 0xed + i * 2, 0xffffffff); set(0, L + 0xee + i * 2, 15); }
    for (int i = 0; i < 18; i++) { set(0, L + 0x87 + i * 2, 0xffffffff); set(0, L + 0x88 + i * 2, 0x1f); } if (!go) return true; bool ok = hub_forget(L, 1); printf("  old translations forgotten: %s\n", ok ? "yes" : "NO ANSWER"); flush(); return ok; }
#define HUB MMHUB(0x680), MMHUB(0x82c)
#define GFXHUB GC(0x840), GC(0x980)
static void faults(void) { for (int g = 0; g < 2; g++) { u32 L = g ? GC(0x840) : MMHUB(0x680), s = rd(L + 11); printf("faults, %s: %08x%s", g ? "graphics hub" : "memory hub", s, s ? "" : "\n"); if (s) printf(" at %x%08x000, program %u, sender %x, %s\n", rd(L + 13) & 15, rd(L + 12), s >> 20 & 15, s >> 9 & 0x1ff, s >> 18 & 1 ? "writing" : "reading"); } }
static bool hubs_on(void) { if (go) { for (u32 i = 0; i < WINPAGES * 2; i++) vm[TABLE / 4 + i] = 0; for (int i = 0; i < 1024; i++) vm[STRAY / 4 + i] = 0; settle(); } bool a = hub_on("memory hub", HUB), b = hub_on("graphics hub", GFXHUB); return a && b; }
