// Glass and light, shared by the desktop and the programs, so that menus and buttons look alike everywhere.
#include "gui.h"
#include "zoom.h"
const surf *glass_alone;                                              // set while something is drawn with nothing behind it: the blurred wallpaper to use instead
// Glass shows what is behind it, blurred and with stronger colors. It is made of the picture as far as it has been drawn, so a piece of glass must always be drawn whole: see paint().
void frost(surf *s, rect r) {
    r = rect_and(r, s->clip); if (!r.w) return; if (glass_alone) { blit(s, r.x, r.y, glass_alone, r); return; } int w = MAX((r.w + 7) / 8, 2), h = MAX((r.h + 7) / 8, 2); surf a = surf_new(w, h), b = surf_new(w, h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int x0 = r.x + x * r.w / w, y0 = r.y + y * r.h / h; u32 rb = 0, g = 0; for (int j = 0; j < 4; j++) { const u32 *q = s->px + (s64)MIN(y0 + j * 2, r.y + r.h - 1) * s->stride; for (int i = 0; i < 4; i++) { u32 p = q[MIN(x0 + i * 2, r.x + r.w - 1)]; rb += p & 0xff00ff; g += p >> 8 & 255; } }
        int R = rb >> 20, G = g >> 4, B = (rb & 0xffff) >> 4, l = (R * 77 + G * 150 + B * 29) >> 8; R = CLAMP(l + (R - l) * 11 / 8, 0, 255); G = CLAMP(l + (G - l) * 11 / 8, 0, 255); B = CLAMP(l + (B - l) * 11 / 8, 0, 255); a.px[y * w + x] = 0xff000000 | R << 16 | G << 8 | B; }
    surf_blur(&b, &a, 1); zoom(s, &b, r, 256); free(a.px); free(b.px);
}
void streaks(surf *s, rect r) {                               // light that falls across the glass; it stays where it is when windows move
    r = rect_and(r, s->clip); for (int y = r.y; y < r.y + r.h; y++) { u32 *p = s->px + (s64)y * s->stride; for (int x = r.x; x < r.x + r.w; x++) { int u = (x * 2 + y * 3) % 1500, a = u < 420 ? u * 44 / 420 : u < 560 ? 12 : u > 900 && u < 1050 ? (u - 900) * 30 / 150 : 0; if (!a) continue; u32 q = p[x], rb = q & 0xff00ff, g = q & 0xff00; rb += (0xff00ff - rb) * a >> 8 & 0xff00ff; g += (0xff00 - g) * a >> 8; p[x] = 0xff000000 | (rb & 0xff00ff) | (g & 0xff00); } } }
void glassy(surf *s, rect r, int rad, u32 tint) {
    static u32 c[4 * 16 * 16]; if (rad) round_corners(s, r, rad, c, false);
    if (tint >> 24 < 255) frost(s, r); fill(s, r, tint); if (look.shine && sheer) { streaks(s, r); if (rad) for (int y = 0; y < 26 && y < r.h; y++) fill(s, (rect){r.x, r.y + y, r.w, 1}, SEE(0xffffff, 90 - y * 7 / 2)); } if (rad) { round_corners(s, r, rad, c, true); round_frame(s, r, rad, look.light ? 0x90ffffff : 0x48ffffff); }
}
u32 pale(u32 c) { return ((c & 0xfefefe) >> 1) + 0x7f7f7f; }
void gleam(surf *s, rect r, int rad, int cx, int cy, int far, u32 c, int a) { // a soft light around cx, cy that stays inside r
    static u32 cs[4 * 16 * 16]; if (a < 2) return; round_corners(s, r, rad, cs, false); rect o = rect_and(r, s->clip); u32 f2 = far * far; for (int y = o.y; y < o.y + o.h; y++) { u32 *p = s->px + (s64)y * s->stride; for (int x = o.x; x < o.x + o.w; x++) { u32 d = (x - cx) * (x - cx) + (y - cy) * (y - cy); if (d >= f2) continue; u32 k = (u32)((u64)(f2 - d) * 256 / f2), m = (k * k >> 8) * a >> 8, q = p[x], rb = q & 0xff00ff, g = q & 0xff00; rb += ((c & 0xff00ff) - rb) * m >> 8; g += ((c & 0xff00) - g) * m >> 8; p[x] = 0xff000000 | (rb & 0xff00ff) | (g & 0xff00); } } round_corners(s, r, rad, cs, true); }
void plate(surf *s, rect r, int rad, int a, int x, int y) {          // what lies under a chosen or pointed line; a: how strongly, 0 to 255; the light is where the mouse is
    if (a < 2) return; if (look.buttons == 1) { round_rect(s, r, rad, SEE(0xffffff, 0x90 * a >> 8)); round_rect(s, r, rad, SEE(C_ACC, 0x48 * a >> 8)); for (int i = 2; i < r.h / 2; i++) fill(s, (rect){r.x + 2, r.y + i, r.w - 4, 1}, SEE(0xffffff, (0x78 - i * 3) * a >> 8)); } else round_rect(s, r, rad, SEE(C_ACC, 0x48 * a >> 8));
    gleam(s, r, rad, CLAMP(x, r.x, r.x + r.w), CLAMP(y, r.y, r.y + r.h), 130, look.buttons == 1 ? 0xe8fbff : 0xffffff, a / 3); if (look.buttons == 1) round_frame(s, (rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, rad - 1, SEE(0xffffff, 0xa0 * a >> 8)); round_frame(s, r, rad, SEE(C_ACC, 0x98 * a >> 8)); }
void row_back(surf *s, rect r, int rad, bool on, bool hot) { if (look.buttons == 1) plate(s, r, rad, on ? 255 : hot ? 120 : 0, r.x + r.w / 2, r.y + r.h); else if (on || hot) round_rect(s, r, rad, on ? C_HOVER : C_CARD); }      // the lines at the left of Files and Settings
