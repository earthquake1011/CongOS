// The yin and yang that turns while the kernel starts, until the desktop takes over with the same picture (user/lib/swirl.h, without its opening arms; here in whole numbers). The second processor draws it
// before it joins the others. It needs no lock, so it turns on when the rest is busy or stuck: a start that takes longer than 20 seconds gets the log on the screen instead, and the last line says where it is.
#include "k.h"
#define ABS(a) ((a) < 0 ? -(a) : (a))
#define CLAMP(v, a, b) ((v) < (a) ? (a) : (v) > (b) ? (b) : (v))
static volatile u32 state; static volatile bool busy; static bool full; static u16 *ang, *rad; static int n, spin;      // state: 0 not yet, 1 turning, 2 over; ang, rad: angle and distance for every second pixel of the middle; n: half its width; full: they are filled in
static int root_(u32 v) { u32 r = 0; for (u32 b = 1u << 30; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = r / 2 + b; } else r /= 2; } return r; }
static int angle(int y, int x) { int a = ABS(x), b = ABS(y), z = a | b ? (MIN(a, b) << 14) / MAX(a, b) : 0, t = (z * 8192 + (z * (16384 - z) >> 14) * 2848) >> 14; if (b > a) t = 16384 - t; if (x < 0) t = 32768 - t; return (y < 0 ? -t : t) & 65535; }      // 65536 is a full turn
static int sine(int a) { a &= 65535; s64 p = (s64)(a & 32767) * (32768 - (a & 32767)); int s = (p << 18) / ((5ll << 30) - 4 * p); return a & 32768 ? -s : s; }      // times 16384; after Bhaskara
static void frame(void) {
    static u32 row[2048]; int R = MIN(con_w, con_h) * 17 / 100, mx = con_w / 2, my = con_h / 2, cy = my - con_h / 40; s64 c = sine(spin * 3 / 2 + 16384), s = sine(spin * 3 / 2), r4 = 4 * R, big = r4 * r4 / 4, dot = r4 * r4 * 26 / 1000;
    for (int y = -2 * n; y < 2 * n && state == 1; y++) {
        const u16 *A = ang + (y + 2 * n) / 2 * 2 * n, *D = rad + (y + 2 * n) / 2 * 2 * n;
        for (int x = 0; x < 2 * n; x++) { int r = D[x], t = (s16)(u16)(A[x] * 2 + r * 5 - spin * 2), l = CLAMP((ABS(t) - 16384) / 24 + 128, 0, 255), f = r < 12000 ? (12000 - r) / 90 : 0; u32 g = 12 + l * f / 255; row[x * 2] = row[x * 2 + 1] = (g + g / 12 + 4) | g << 8 | g << 16; }
        int dy = my + y - cy; if (dy >= -R && dy <= R) for (int x = -R; x <= R; x++) { int in = 0, li = 0; for (int j = 0; j < 4; j++) { s64 X = 4 * x + (j & 1) * 2 + 1, Y = 4 * dy + (j >> 1) * 2 + 1; if (X * X + Y * Y > r4 * r4) continue; in++; s64 px = (X * c + Y * s) >> 14, py = (Y * c - X * s) >> 14, a = px * px + (py + r4 / 2) * (py + r4 / 2), b = px * px + (py - r4 / 2) * (py - r4 / 2); li += a < dot ? 0 : b < dot ? 1 : a < big ? 1 : b < big ? 0 : px > 0; }
            if (!in) continue; u32 g = (li * 240 + (in - li) * 16) / in, *q = &row[x + 2 * n], b = *q; *q = ((b & 0xff00ff) * (4 - in) + (g << 16 | g) * in) >> 2 & 0xff00ff; *q |= ((b & 0xff00) * (4 - in) + (g << 8) * in) >> 2 & 0xff00; }
        memcpy(con_fb + (my + y) * con_pitch + mx - 2 * n, row, 16 * n); } }
static bool room(void) { if (ang) return true; int m = root_((con_w / 4) * (con_w / 4) + (con_h / 4) * (con_h / 4)), o = 0; n = MIN(MIN(m * 12000 / 32767 + 1, (int)MIN(con_w, con_h) / 4 - 1), 510); if (n < 40) return false; while (PAGE << o < (u64)n * n * 16) o++; ang = page_alloc(o); rad = ang + 4 * n * n; return ang; }
static void table(void) { int m = root_((con_w / 4) * (con_w / 4) + (con_h / 4) * (con_h / 4)); for (int y = 0; y < 2 * n; y++) for (int x = 0; x < 2 * n; x++) { int dx = 2 * (x - n) + 1, dy = 2 * (y - n) + 1; ang[y * 2 * n + x] = angle(dy, dx); rad[y * 2 * n + x] = MIN(root_((dx * dx + dy * dy) * 64) * 2048 / m, 32767); } full = true; }
void swirl_paint(void) { if (con_fb) for (u32 y = 0; y < con_h; y++) for (u32 x = 0; x < con_w; x++) con_fb[y * con_pitch + x] = 0x0c0c11; }
void swirl_init(void) { if (state) return; if (!con_fb || !room()) { state = 2; return; } state = 1; if (ncpu < 2) { table(); frame(); } }      // a single processor only shows it
void swirl_run(void) {                                               // on a processor of its own, without the lock, with interrupts
    while (!state) __asm__ volatile("pause"); if (state != 1) return; busy = true; if (!full) table(); u64 t0 = now_ns(), last = t0;
    while (state == 1) { u64 t = now_ns(); if (t - t0 > 20000000000ull) { con_show("This takes long. The last line says at what."); for (int i = 0; i < 1000 && state == 1; i++) udelay(1000); continue; }
        spin += (t - last) * 3 / 95874; last = t; frame(); while (state == 1 && now_ns() < t + 16000000) __asm__ volatile("pause"); } busy = false; }      // 3 radians a second
int swirl_stop(void) { bool on = state == 1; state = 2; for (int i = 0; i < 100000 && busy; i++) udelay(1); return on ? spin & 0x3ffff : -1; }      // gives the angle, 65536 for a turn: the desktop goes on from there. -1: it did not turn
static void again(void *a) { (void)a; kernel_unlock(); swirl_run(); kernel_lock(false); thread_exit(); }
void swirl_again(void) { if (!con_fb || state == 1) return; swirl_paint(); if (!room()) return; if (!full) table(); state = 1; frame(); if (ncpu > 1) { struct thread *t = thread_new("swirl", again, 0); if (t) thread_ready(t); } }      // before another kernel takes over
