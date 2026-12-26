// The graphics chip copies pictures for the desktop and the bridge for Wayland: rectangles from one buffer into another, or onto the screen. No shaders, no Mesa; kernel/drm.c, io_copy().
#pragma once
#include "gfx.h"
struct chip_rect { u32 sx, sy, dx, dy, w, h; };
static int chip_fd = -1;                                             // was called chip once, as something in desk.c that was then the same variable: C allows that without a word
static u32 chip_take(int fd) { if (chip_fd < 0) chip_fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC, 0); u32 a[3] = {0, 0, fd}; return chip_fd >= 0 && SC(16, chip_fd, 0xc00c642e, a, 0, 0, 0) >= 0 ? a[0] : 0; }      // a buffer that came as a file; 0: it is none
static void chip_drop(u32 h) { u32 a[2] = {h}; if (h) SC(16, chip_fd, 0x40086409, a, 0, 0, 0); }
static bool chip_idle(u32 h, u64 ns) { u64 a[2] = {h, now_ns() + ns}; return SC(16, chip_fd, 0xc0106447, a, 0, 0, 0) >= 0 && !(u32)a[0]; }      // waits until the chip is done with it
// To buffer d, or with d = 0 onto the screen behind fb. Gives the number of the job, 0 when it cannot be done.
__attribute__((unused)) static s64 chip_err;      // why the last copy was refused
static u64 chip_copy(u32 s, int spitch, u64 soff, u32 d, int dpitch, int fb, const struct chip_rect *r, int n) { struct { u32 src, dst, fb, n; u64 rects; u32 spitch, dpitch; u64 soff, doff, job, pad; } q = {s, d, fb, n, (u64)r, spitch, dpitch, soff, 0, 0, 0}; s64 e = SC(16, chip_fd, 0xc040649e, &q, 0, 0, 0); if (e < 0) chip_err = e; return e < 0 ? 0 : q.job; }
// ns 0: only looks
__attribute__((unused)) static bool chip_wait(u64 job, u64 ns) { u64 a[4] = {job, ns ? now_ns() + ns : 0}; return SC(16, chip_fd, 0xc0206449, a, 0, 0, 0) >= 0 && !a[0]; }
