// Moving pictures of windows: scaled smoothly, faded, or bent like a cloth that is pulled into the taskbar. Used by desk.c; about 1 ns a pixel.
#pragma once
#include <immintrin.h>
#include "gfx.h"
static void zoom_row(u32 *o, int n, const u32 *a, const u32 *b, int fy, s32 sx, s32 st, int sw, int al) { // a, b: two source rows, fy 0..127 between them; sx, st: place and step in 1/65536 pixels; al 0..256
    static u32 *mem; static int cap; int lo = CLAMP(sx >> 16, 0, sw - 1), hi = CLAMP((int)((sx + (s64)st * (n - 1)) >> 16) + 1, 0, sw - 1); if (sw < 2 || n < 1) return;
    if (fy > 0) { if (cap < sw + 16) { free(mem); mem = malloc((cap = sw + 16) * 4); } __m256i w = _mm256_set1_epi16((128 - fy) | fy << 8); int i = lo;
        for (; i + 8 <= hi + 1; i += 8) { __m256i p = _mm256_loadu_si256((void *)(a + i)), q = _mm256_loadu_si256((void *)(b + i)), l = _mm256_srli_epi16(_mm256_maddubs_epi16(_mm256_unpacklo_epi8(p, q), w), 7), h = _mm256_srli_epi16(_mm256_maddubs_epi16(_mm256_unpackhi_epi8(p, q), w), 7); _mm256_storeu_si256((void *)(mem + i), _mm256_packus_epi16(l, h)); }
        for (; i <= hi; i++) { u32 p = a[i], q = b[i], c = 0; for (int k = 0; k < 32; k += 8) c |= ((p >> k & 255) * (128 - fy) + (q >> k & 255) * fy) >> 7 << k; mem[i] = c; } a = mem; }
    const __m256i mix_ = _mm256_setr_epi8(0, 4, 1, 5, 2, 6, 3, 7, 8, 12, 9, 13, 10, 14, 11, 15, 0, 4, 1, 5, 2, 6, 3, 7, 8, 12, 9, 13, 10, 14, 11, 15), A = _mm256_set1_epi16(al), B = _mm256_set1_epi16(256 - al); int i = 0;
#define AT(k) s32 x##k = sx + st * k, i##k = CLAMP(x##k >> 16, 0, sw - 2), f##k = CLAMP((x##k - (i##k << 16)) >> 9, 1, 127)
#define W4(f) ((u64)(u16)((128 - f) | f << 8) * 0x0001000100010001ull)
    for (; i + 4 <= n; i += 4, sx += 4 * st) {
        AT(0); AT(1); AT(2); AT(3); __m128i l = _mm_unpacklo_epi64(_mm_loadl_epi64((void *)(a + i0)), _mm_loadl_epi64((void *)(a + i1))), h = _mm_unpacklo_epi64(_mm_loadl_epi64((void *)(a + i2)), _mm_loadl_epi64((void *)(a + i3)));
        __m256i r = _mm256_srli_epi16(_mm256_maddubs_epi16(_mm256_shuffle_epi8(_mm256_set_m128i(h, l), mix_), _mm256_setr_epi64x(W4(f0), W4(f1), W4(f2), W4(f3))), 7);
        if (al < 256) r = _mm256_srli_epi16(_mm256_add_epi16(_mm256_mullo_epi16(r, A), _mm256_mullo_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((void *)(o + i))), B)), 8);
        _mm_storeu_si128((void *)(o + i), _mm256_castsi256_si128(_mm256_permute4x64_epi64(_mm256_packus_epi16(r, r), 0xd8)));
    }
    for (; i < n; i++, sx += st) { AT(0); u32 p = a[i0], q = a[i0 + 1], d = o[i], c = 0; for (int k = 0; k < 32; k += 8) c |= ((((p >> k & 255) * (128 - f0) + (q >> k & 255) * f0) >> 7) * al + (d >> k & 255) * (256 - al)) >> 8 << k; o[i] = c; }
}
static void zoom_line(surf *d, const surf *s, int y, float v, float x0, float x1, int al) {      // row y of d gets row v of s, stretched from x0 to x1
    int a = MAX((int)(x0 + .5f), d->clip.x), b = MIN((int)(x1 + .5f), d->clip.x + d->clip.w); if (a >= b || x1 - x0 < 1) return; v = MAX(v, 0); int j = MIN((int)v, s->h - 1), k = MIN(j + 1, s->h - 1); float st = s->w / (x1 - x0);
    zoom_row(d->px + (s64)y * d->stride + a, b - a, s->px + (s64)j * s->stride, s->px + (s64)k * s->stride, MIN((int)((v - j) * 128), 127), (s32)(((a + .5f - x0) * st - .5f) * 65536), (s32)(st * 65536), s->w, al); }
static void zoom(surf *d, const surf *s, rect r, int al) { for (int y = MAX(r.y, d->clip.y), e = MIN(r.y + r.h, d->clip.y + d->clip.h); y < e; y++) zoom_line(d, s, y, (y - r.y + .5f) * s->h / r.h - .5f, r.x, r.x + r.w, al); }
static void suck(surf *d, const surf *s, rect f, rect t, float bend, float slide, int al, int rad) { // from window f into button t: first the sides bend, then it slides down between them
    float top = f.y + (t.y - f.y) * slide, bot = f.y + f.h + (t.y + t.h / 2.f - f.y - f.h) * bend, deep = MAX(t.y - f.y, 1); if (bot - top < 1) return;
    for (int y = MAX((int)top, d->clip.y), e = MIN((int)bot, d->clip.y + d->clip.h); y < e; y++) {
        float q = CLAMP((y - f.y) / deep, 0.f, 1.f); q = q * q * (3 - 2 * q) * bend; float x0 = f.x + (t.x - f.x) * q, x1 = f.x + f.w + (t.x + t.w - f.x - f.w) * q, v = (y + .5f - top) / (bot - top) * s->h - .5f;
        float c = v < rad ? rad - v : v > s->h - 1 - rad ? v - (s->h - 1 - rad) : 0, in = c > 0 ? rad - f_sqrt(MAX(rad * rad - c * c, 0.f)) : 0, w = (x1 - x0) / s->w; surf z = surf_clip(*d, (rect){(int)(x0 + in * w), y, (int)(x1 - x0 - 2 * in * w) + 1, 1}); zoom_line(&z, s, y, v, x0, x1, al); }
}
