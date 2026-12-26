// Step 4, first half: the command processor sets a register, writes and copies memory and reports back. Needs "psp go" first.   cp: dry run;  cp go
#include "ring.h"
enum { FROM = 72 << 20, TO = 80 << 20, SIZE = 1 << 20 };
int main(int argc, char **v) {
    go = argc > 1 && !strcmp(v[1], "go"); if (!chip_open()) return 1; gfx_reset(); faults(); if (!hubs_on()) return 1; cp_on(); if (!go) { printf("dry run: nothing was written\n"); return 0; }
    wr(GC1(0x2040), 0xcafedead); put(P3(0x79, 2)); put(0x40); put(0xdeadbeef); bool ok = cp_go("register"); u32 s = rd(GC1(0x2040)); printf("  scratch register: %08x (%s)\n", s, s == 0xdeadbeef ? "right" : "WRONG");
    if (ok) { put(P3(0x37, 4)); put(5 << 8 | 1 << 20); put64(mc + CPNOTE + 256); put(0x12345678); ok = cp_go("word in memory"); fresh(); u32 w = vm[CPNOTE / 4 + 64]; printf("  word: %08x (%s)\n", w, w == 0x12345678 ? "right" : "WRONG"); }
    if (ok) { for (u32 i = 0; i < SIZE / 4; i++) { vm[FROM / 4 + i] = i * 2654435761u; vm[TO / 4 + i] = 0; } put(P3(0x50, 6)); put(1u << 31); put64(mc + FROM); put64(mc + TO); put(SIZE); ok = cp_go("copy of 1 MiB"); fresh(); u32 bad = 0; for (u32 i = 0; i < SIZE / 4; i++) bad += vm[TO / 4 + i] != i * 2654435761u; printf("  %u of %u words are wrong\n", bad, SIZE / 4); ok &= !bad; }
    pulse("at the end"); faults(); cp_off(); return !ok; }
