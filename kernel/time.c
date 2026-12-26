#include "os.h"
u64 tsc_khz; static u64 tsc0, wall0;
static u64 mult;                                          // ns = ticks * mult >> 32
u64 now_ns(void) { return (unsigned __int128)(rdtsc() - tsc0) * mult >> 32; }
u64 wall_ns(void) { return wall0 + now_ns(); }
void udelay(u64 us) { u64 e = rdtsc() + us * (tsc_khz ? tsc_khz : 4000000) / 1000; while (rdtsc() < e) __asm__ volatile("pause"); }
static u8 cmos(u8 r) { outb(0x70, r | 0x80); return inb(0x71); }
static u64 rtc_read(void) {
    static const u8 regs[6] = {0, 2, 4, 7, 8, 9}; u8 a[6], b[6];
    do {
        for (int i = 0; i < 100000 && cmos(10) & 0x80; i++);
        for (int i = 0; i < 6; i++) a[i] = cmos(regs[i]);
        for (int i = 0; i < 6; i++) b[i] = cmos(regs[i]);
    } while (memcmp(a, b, 6));
    u8 st = cmos(11); bool pm = a[2] & 0x80; a[2] &= 0x7f;
    if (!(st & 4)) for (int i = 0; i < 6; i++) a[i] = (a[i] >> 4) * 10 + (a[i] & 15);
    if (!(st & 2)) a[2] = a[2] % 12 + (pm ? 12 : 0);
    s64 y = 2000 + a[5], m = a[4], d = a[3];
    y -= m <= 2; s64 era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    s64 days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return (days * 86400 + a[2] * 3600 + a[1] * 60 + a[0]) * 1000000000ull;
}
static u64 pit_measure(void) {                            // TSC ticks during 10 ms of PIT channel 2
    u16 n = 11932;
    outb(0x61, (inb(0x61) & ~2) | 1); outb(0x43, 0xb0); outb(0x42, n & 255); outb(0x42, n >> 8);
    u64 s = rdtsc(), i = 0;
    while (!(inb(0x61) & 0x20)) if (++i > 10000000) return 0;
    return rdtsc() - s;
}
void lapic_calibrate(void);
void time_init(void) {
    u64 best = ~0ull;
    for (int i = 0; i < 3; i++) { u64 t = pit_measure(); if (t && t < best) best = t; }   // smallest = least disturbed
    if (best == ~0ull) panic("PIT is not counting");
    tsc_khz = best / 10; mult = (1000000ull << 32) / tsc_khz; tsc0 = rdtsc();
    wall0 = rtc_read(); lapic_calibrate();
}

static void not_ahead(struct node *n, u64 now) { for (; n; n = n->next) { if (n->mtime > now) n->mtime = now; if (n->child) not_ahead(n->child, now); } }
void clock_local(void) {                                            // real computers shared with Windows keep local time in the clock chip; virtual machines keep UTC
    if (in_vm) return;
    struct node *n = path_lookup(root, "/etc/timezone", true); char b[8] = {0}; if (IS_ERR(n)) return; node_read(n, b, 7, 0); node_put(n); s64 h = 0; bool neg = b[0] == '-'; for (char *p = b + neg; *p >= '0' && *p <= '9'; p++) h = h * 10 + *p - '0'; wall0 -= (neg ? -h : h) * 3600 * 1000000000ll; not_ahead(root, wall_ns());      // what was made until now has the time of the clock chip
}
