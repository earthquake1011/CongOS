// The yin and yang that turns while CongOS starts and stops, made of dots (kernel/dots.h). At the start they fly apart and the desktop appears behind them, at the end they come back from everywhere.
// Drawn by desk.c, one frame per call.
#pragma once
#include "gfx.h"
#include "../../kernel/dots.h"
static struct { int on; float T; const char *say; } fx; static u32 *fx_px;
static float f_sqrt(float x) { __asm__("sqrtss %0, %0" : "+x"(x)); return x; }
static float ease(float t) { t = CLAMP(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
static void fx_free(void) { free(fx_px); fx_px = 0; }
static void fx_frame(surf *out, const surf *under, float show, float loose, float a, bool swap) {      // out: the screen; under: the desktop, show: how much of it can be seen; swap: red and blue of the screen are the other way round
    int W = out->w, H = out->h; if (!fx_px && !(fx_px = malloc((u64)W * H * 4))) return; u32 k = show * 256, q = 256 - k, br = (DOTS_BACK & 0xff00ff) * q, bg = (DOTS_BACK & 0xff00) * q;
    for (int y = 0; y < H; y++) { u32 *p = fx_px + (s64)y * W; const u32 *u = under->px + (s64)y * under->stride; if (k) for (int x = 0; x < W; x++) p[x] = (((u[x] & 0xff00ff) * k + br) >> 8 & 0xff00ff) | (((u[x] & 0xff00) * k + bg) >> 8 & 0xff00); else for (int x = 0; x < W; x++) p[x] = DOTS_BACK; }
    struct dots d = {fx_px, W, W, H, false}; dots_draw(&d, W / 2, H / 2 - H / 40, MIN(W, H) * 16 / 100, (u32)fx.T, loose * 4096, a * 256);
    for (int y = 0; y < H; y++) { u32 *o = out->px + (s64)y * out->stride, *p = fx_px + (s64)y * W; if (!swap) memcpy(o, p, (u64)W * 4); else for (int x = 0; x < W; x++) o[x] = (p[x] & 0xff00) | (p[x] >> 16 & 255) | (p[x] & 255) << 16; }
}
