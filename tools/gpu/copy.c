// Step 3: the copy engine (SDMA 4.1) runs commands of ours: it writes a word, copies 4 MiB inside the chip's memory and reports that it is done. Needs "psp go" first, for its firmware.
//   copy       shows what would change and writes nothing to the chip;  copy go   does it, and halts the engine again at the end
// Follows sdma_v4_0.c and mmhub_v1_0.c of Linux's amdgpu driver, Copyright Advanced Micro Devices, Inc., MIT licence (text in kernel/display.c).
#include "lab.h"
enum { AT = 66 << 20, RING = AT, NOTE = AT + 0x1000, SPARE = AT + 0x2000, FROM = 72 << 20, TO = 80 << 20, SIZE = 4 << 20 };
static volatile u32 *vm; static bool go;
static void set(const char *what, u32 r, u32 v) { u32 o = rd(r); printf("  %-34s %05x: %08x -> %08x\n", what, r, o, v); flush(); if (go) wr(r, v); }
static void bits(const char *what, u32 r, u32 mask, u32 v) { set(what, r, (rd(r) & ~mask) | (v & mask)); }
static void fresh(void) { wr(0xf20 + 0xd1, 1); __asm__ volatile("mfence"); }
static void faults(void) { u32 s = rd(MMHUB(0x68b)); printf("faults of the memory hub: %08x, address %x%08x000\n", s, rd(MMHUB(0x68d)) & 15, rd(MMHUB(0x68c))); }
int main(int argc, char **v) {
    go = argc > 1 && !strcmp(v[1], "go"); if (!lab_open()) return 1; u64 mc = (u64)(rd(MMHUB(0x82c)) & 0xffffff) << 24, end = ((u64)(rd(MMHUB(0x82d)) & 0xffffff) << 24) + 0xffffff, pa = (u64)rd(MMHUB(0x817)) << 24;
    if (!(rd(GC1(0x4c00)) & 1)) { printf("STOP: the firmware is not loaded, \"psp go\" comes first\n"); return 1; } if (!mc || !pa || end - mc != 0x1fffffff) { printf("STOP: unexpected memory layout\n"); return 1; }
    vm = mmap(0, 128 << 20, 3, 1, lab, 0); if ((s64)vm < 0 && (s64)vm > -4096) { printf("STOP: no memory window\n"); return 1; } faults();
    printf("memory hub\n"); set("shared window, top (closed)", MMHUB(0x82e), 0); set("shared window, bottom", MMHUB(0x82f), 0xffffff); set("direct range from", MMHUB(0x831), mc >> 18); set("direct range to", MMHUB(0x832), (end >> 18) + 1);
    set("where stray accesses go, low", MMHUB(0x818), (pa + SPARE) >> 12); set("where stray accesses go, high", MMHUB(0x819), (pa + SPARE) >> 44); bits("address cache", MMHUB(0x833), 0x1 | 0x18 | 0x20 | 0x40 | 0x1800 | 0x2000, 0x1 | 0x18 | 0x40 | 0x1800 | 0x2000);
    printf("copy engine\n"); bits("address layout", SDMA(0x1e), 0x0018773f, 2); bits("address layout, reading", SDMA(0x1f), 0x0018773f, 2); bits("switches", SDMA(0x1d), 0xfe931f07, 0x02831f07); bits("addresses", SDMA(0x48), 0x3ff, 0x3e0); set("clock", SDMA(0x1b), 0x3f000100);
    u64 ring = mc + RING, note = mc + NOTE; u32 rc = (rd(SDMA(0x80)) & ~(0x7eu | 1)) | 10 << 1; set("wait limit", SDMA(0x21), 0); set("ring control", SDMA(0x80), rc); set("read pointer", SDMA(0x83), 0); set("read pointer, high", SDMA(0x84), 0); set("write pointer", SDMA(0x85), 0); set("write pointer, high", SDMA(0x86), 0);
    set("report read pointer to, high", SDMA(0x88), (note + 64) >> 32); set("report read pointer to", SDMA(0x89), note + 64); set("ring address", SDMA(0x81), ring >> 8); set("ring address, high", SDMA(0x82), ring >> 40); bits("doorbell off", SDMA(0x92), 1 << 28, 0);
    if (go) { for (int i = 0; i < 1024; i++) vm[RING / 4 + i] = vm[NOTE / 4 + i] = vm[SPARE / 4 + i] = 0; for (u32 i = 0; i < SIZE / 4; i++) { vm[FROM / 4 + i] = i * 2654435761u; vm[TO / 4 + i] = 0; } }
    u32 p[32], n = 0; p[n++] = 2; p[n++] = note; p[n++] = note >> 32; p[n++] = 0; p[n++] = 0xdeadbeef; p[n++] = 1; p[n++] = SIZE - 1; p[n++] = 0; p[n++] = mc + FROM; p[n++] = (mc + FROM) >> 32; p[n++] = mc + TO; p[n++] = (mc + TO) >> 32; p[n++] = 5; p[n++] = note + 4; p[n++] = note >> 32; p[n++] = 0x600d; while (n & 7) p[n++] = 0;
    if (!go) { printf("  then the ring and the engine are switched on, with %u words of commands\ndry run: nothing was written\n", n); return 0; }
    for (u32 i = 0; i < n; i++) vm[RING / 4 + i] = p[i]; __asm__ volatile("sfence"); (void)vm[RING / 4]; sleep_ms(2);
    set("ring on", SDMA(0x80), rc | 0x1000 | 1); bits("commands from memory", SDMA(0x8a), 1, 1); bits("address cache of the engine", SDMA(0x1c), 2, 2); bits("engine runs", SDMA(0x2a), 1, 0); sleep_ms(2); printf("  engine status %08x\n  go\n", rd(SDMA(0x25))); flush();
    u64 t = now_ns(); wr(SDMA(0x85), n * 4); u32 w = 0; while (now_ns() - t < 1000000000) { fresh(); if ((w = vm[NOTE / 4 + 1]) == 0x600d) break; } t = now_ns() - t; fresh();
    u32 bad = 0; for (u32 i = 0; i < SIZE / 4; i++) bad += vm[TO / 4 + i] != i * 2654435761u; printf("word written: %08x (%s)\nreport: %x (%s) after %lu us\ncopy of 4 MiB: %u of %u words are wrong\nread pointer %x of %x, status %08x\n", vm[NOTE / 4], vm[NOTE / 4] == 0xdeadbeef ? "right" : "WRONG", w, w == 0x600d ? "right" : "NONE", t / 1000, bad, SIZE / 4, rd(SDMA(0x83)), n * 4, rd(SDMA(0x25))); faults();
    printf("engine off\n"); bits("ring off", SDMA(0x80), 1, 0); bits("engine halted", SDMA(0x2a), 1, 1); return bad || w != 0x600d; }
