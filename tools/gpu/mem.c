// What lies in the chip's own memory, a line for every 8 MiB. Reads only.
#include "lab.h"
int main(void) {
    if (!lab_open()) return 1; volatile u32 *m = mmap(0, win_size, 1, 1, lab, 0); if ((s64)m < 0 && (s64)m > -4096) { printf("cannot be mapped\n"); return 1; }
    static u32 a[4096]; for (u64 o = 0; o < win_size; o += 8 << 20) { u32 zero = 0, ones = 0, changed = 0, bits = 0, k = 0; for (u64 p = o; p < o + (8 << 20) && k < 4096; p += 2048 + 4, k++) { u32 v = m[p / 4]; a[k] = v; zero += !v; ones += v == ~0u; bits += __builtin_popcount(v); } sleep_ms(30); k = 0; for (u64 p = o; p < o + (8 << 20) && k < 4096; p += 2048 + 4, k++) changed += m[p / 4] != a[k];
        printf("%3lu MiB: %3u%% zero, %3u%% all ones, %2u of 32 bits set, %u changed; %08x %08x %08x %08x\n", o >> 20, zero * 100 / k, ones * 100 / k, bits / k, changed, m[o / 4], m[o / 4 + 1], m[o / 4 + 2], m[o / 4 + 3]); } return 0; }
