// The yin and yang of dots that turns while the kernel starts, until the desktop takes over with the same picture (dots.h). The second processor draws it before it joins the others. It needs no lock, so it
// turns on when the rest is busy or stuck: a start that takes longer than 20 seconds gets the log on the screen instead, and the last line says where it is.
#include "k.h"
#include "dots.h"
static volatile u32 state; static volatile bool busy; static u32 *pic, T; static int n, R; static bool swap;      // state: 0 not yet, 1 turning, 2 over; pic: the middle of the screen, n: half its width
static void frame(int a) {
    for (int i = 0; i < 4 * n * n; i++) pic[i] = DOTS_BACK; struct dots d = {pic, 2 * n, 2 * n, 2 * n, swap}; dots_draw(&d, n, n, R, T, 0, a);
    u32 *to = con_fb + (con_h / 2 - con_h / 40 - n) * con_pitch + con_w / 2 - n; for (int y = 0; y < 2 * n && state == 1; y++) memcpy(to + y * con_pitch, pic + y * 2 * n, 8 * n); }
static bool room(void) { if (pic) return true; int m = MIN(con_w, con_h), o = 0; R = m * 16 / 100; n = MIN(R * DOTS_REACH / 4096 + 4, m / 2 - m / 40 - 1); if (n < 40) return false; while (PAGE << o < (u64)n * n * 16) o++; return pic = page_alloc(o); }
void swirl_paint(void) { if (con_fb) for (u32 y = 0; y < con_h; y++) for (u32 x = 0; x < con_w; x++) con_fb[y * con_pitch + x] = DOTS_BACK; }
void swirl_init(bool bgr) { if (state) return; swap = !bgr; if (!con_fb || !room()) { state = 2; return; } state = 1; if (ncpu < 2) frame(256); }      // a single processor only shows it
void swirl_run(void) {                                               // on a processor of its own, without the lock, with interrupts
    while (!state) __asm__ volatile("pause"); if (state != 1) return; busy = true; u64 t0 = now_ns(); u32 T0 = T;
    while (state == 1) { u64 t = now_ns(); if (t - t0 > 20000000000ull) { con_show("This takes long. The last line says at what."); for (int i = 0; i < 1000 && state == 1; i++) udelay(1000); continue; }
        T = T0 + (t - t0) / 1000000; frame(MIN(256, (t - t0) / 1200000)); while (state == 1 && now_ns() < t + 16000000) __asm__ volatile("pause"); } busy = false; }
int swirl_stop(void) { bool on = state == 1; state = 2; for (int i = 0; i < 100000 && busy; i++) udelay(1); return on ? (int)T : -1; }      // gives the time of the picture in ms: the desktop goes on from there. -1: it did not turn
static void again(void *a) { (void)a; kernel_unlock(); swirl_run(); kernel_lock(false); thread_exit(); }
void swirl_again(void) { if (!con_fb || state == 1) return; swirl_paint(); if (!room()) return; state = 1; if (ncpu > 1) { struct thread *t = thread_new("swirl", again, 0); if (t) thread_ready(t); } else frame(256); }      // before another kernel takes over
