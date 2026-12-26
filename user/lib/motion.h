// Moving pictures of windows: bent like a cloth that is pulled into the taskbar. Used by desk.c.
#pragma once
#include "zoom.h"
static void suck(surf *d, const surf *s, rect f, rect t, float bend, float slide, int al, int rad) { // from window f into button t: first the sides bend, then it slides down between them
    float top = f.y + (t.y - f.y) * slide, bot = f.y + f.h + (t.y + t.h / 2.f - f.y - f.h) * bend, deep = MAX(t.y - f.y, 1); if (bot - top < 1) return;
    for (int y = MAX((int)top, d->clip.y), e = MIN((int)bot, d->clip.y + d->clip.h); y < e; y++) {
        float q = CLAMP((y - f.y) / deep, 0.f, 1.f); q = q * q * (3 - 2 * q) * bend; float x0 = f.x + (t.x - f.x) * q, x1 = f.x + f.w + (t.x + t.w - f.x - f.w) * q, v = (y + .5f - top) / (bot - top) * s->h - .5f;
        float c = v < rad ? rad - v : v > s->h - 1 - rad ? v - (s->h - 1 - rad) : 0, in = c > 0 ? rad - f_sqrt(MAX(rad * rad - c * c, 0.f)) : 0, w = (x1 - x0) / s->w; surf z = surf_clip(*d, (rect){(int)(x0 + in * w), y, (int)(x1 - x0 - 2 * in * w) + 1, 1}); zoom_line(&z, s, y, v, x0, x1, al); }
}
