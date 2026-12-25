// The yin and yang that turns while CongOS starts and stops. Two spiral arms open onto the desktop, or close over it. Drawn by desk.c, one frame per call;
// angles and distances come from a table at half resolution, so a full screen costs a few milliseconds.
#pragma once
#include "gfx.h"
static struct { int on; float mask, disc, spin; const char *say; } fx;  // mask 0: only the effect, 1: only the desktop; disc: size of the symbol, 0 to 1
static u16 *fx_ang, *fx_rad; static int fx_w, fx_h;
static float f_sqrt(float x) { __asm__("sqrtss %0, %0" : "+x"(x)); return x; }
static float f_atan2(float y, float x) { float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, a = (ax < ay ? ax : ay) / ((ax > ay ? ax : ay) + 1e-9f), s = a * a, r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a; if (ay > ax) r = 1.57079637f - r; if (x < 0) r = 3.14159274f - r; return y < 0 ? -r : r; }
static float f_sin(float x) { x /= 6.2831853f; x -= (int)x; if (x < 0) x += 1; x = x < .5f ? x * 4 - 1 : 3 - x * 4; x = x < 0 ? -x : x; float t = 1 - x; bool n = false; (void)n; return t * (1.5707963f - t * t * (0.6459641f - t * t * 0.0796926f)); }      // of the folded quarter
static float wave(float x) { x /= 6.2831853f; x -= (int)x; if (x < 0) x += 1; return x < .5f ? f_sin(x * 6.2831853f) : -f_sin((x - .5f) * 6.2831853f); }
static float ease(float t) { t = CLAMP(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
static void fx_table(int W, int H) { fx_w = (W + 1) / 2; fx_h = (H + 1) / 2; fx_ang = malloc((u64)fx_w * fx_h * 2); fx_rad = malloc((u64)fx_w * fx_h * 2); float cx = fx_w / 2.f, cy = fx_h / 2.f, m = f_sqrt(cx * cx + cy * cy); for (int y = 0; y < fx_h; y++) for (int x = 0; x < fx_w; x++) { float dx = x + .5f - cx, dy = y + .5f - cy; fx_ang[y * fx_w + x] = (int)(f_atan2(dy, dx) * 10430.378f) & 65535; fx_rad[y * fx_w + x] = MIN(f_sqrt(dx * dx + dy * dy) / m * 32767, 32767.f); } }
static int yin(float x, float y) {                                   // 1 light, 0 dark, inside the unit circle
    float a = x * x + (y + .5f) * (y + .5f), b = x * x + (y - .5f) * (y - .5f); if (a < .026f) return 0; if (b < .026f) return 1; if (a < .25f) return 1; if (b < .25f) return 0; return x > 0; }
static void fx_frame(surf *out, const surf *under, bool swap) {      // out: the screen; swap: its red and blue are the other way round
    int W = out->w, H = out->h; if (!fx_ang) fx_table(W, H); int spin = (int)(fx.spin * 10430.378f), P = (int)((fx.mask * 1.5f - .25f) * 32767); static u32 *row; if (!row) row = malloc((u64)W * 4);
    int R = (int)(MIN(W, H) * .17f * fx.disc), cx = W / 2, cy = H / 2 - H / 40; float c = wave(fx.spin * 1.5f + 1.5707963f), s = wave(fx.spin * 1.5f);
    for (int y = 0; y < H; y++) {
        const u16 *A = fx_ang + (y / 2) * fx_w, *D = fx_rad + (y / 2) * fx_w; const u32 *u = under->px + (s64)y * under->stride;
        if (fx.mask >= 1) memcpy(row, u, (u64)W * 4); else for (int x = 0; x < W; x += 2) {
            int r = D[x / 2], t = (s16)(u16)(A[x / 2] * 2 + r * 5 - spin * 2); if (t < 0) t = -t; int k = fx.mask <= 0 ? 0 : (P - (r + (t - 16384) / 2)) / 6; k = CLAMP(k, 0, 256);       // t: 0 to 32768 across an arm
            int l = CLAMP((t - 16384) / 24 + 128, 0, 255), f = r < 12000 ? (12000 - r) / 90 : 0; u32 g = 12 + l * f / 255, col = (g + g / 12 + 4) | g << 8 | g << 16; for (int q = x; q < x + 2 && q < W; q++) { u32 b = u[q]; row[q] = k == 256 ? b : k == 0 ? col : (((b & 0xff00ff) * k + (col & 0xff00ff) * (256 - k)) >> 8 & 0xff00ff) | (((b & 0xff00) * k + (col & 0xff00) * (256 - k)) >> 8 & 0xff00); } }
        int dy = y - cy; if (R > 2 && dy > -R - 2 && dy < R + 2) for (int x = MAX(cx - R - 2, 0); x < MIN(cx + R + 2, W); x++) {
            int in = 0, li = 0; for (int j = 0; j < 4; j++) { float px = (x - cx + (j & 1) * .5f + .25f) / R, py = (dy + (j >> 1) * .5f + .25f) / R; if (px * px + py * py > 1) continue; in++; li += yin(px * c + py * s, py * c - px * s); } if (!in) continue; u32 g = (li * 240 + (in - li) * 16) / in, b = row[x], a = in * 64; row[x] = ((b & 0xff00ff) * (256 - a) + (g << 16 | g) * a) >> 8 & 0xff00ff; row[x] |= ((b & 0xff00) * (256 - a) + (g << 8) * a) >> 8 & 0xff00; }
        u32 *o = out->px + (s64)y * out->stride; if (!swap) memcpy(o, row, (u64)W * 4); else for (int x = 0; x < W; x++) o[x] = (row[x] & 0xff00) | (row[x] >> 16 & 255) | (row[x] & 255) << 16; }
}
