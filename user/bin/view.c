// The picture viewer: the wheel zooms, dragging moves, 0 fits the window, 1 shows every pixel, the right button has a menu.
#include "../lib/gui.h"
static surf img; static bool ok; static float zoom; static int ox, oy, dx, dy; static bool dr; static char path[1024]; enum { FIT = 1, FULL, WALL };
static float fit(void) { return MIN(MIN((float)win.s.w / img.w, (float)win.s.h / img.h), 1); }
static void draw(void) {
    surf *s = &win.s; fill(s, (rect){0, 0, s->w, s->h}, 0xff101216); if (!ok) { text(s, f_sans, 15, 30, 50, 0xffe6e9ef, T("Cannot open this image.")); return; }
    float z = zoom ? zoom : fit(); int w = MAX(img.w * z, 1), h = MAX(img.h * z, 1), x0 = (s->w - w) / 2 + ox, y0 = (s->h - h) / 2 + oy, n = z < .75f ? (int)(1 / z + .5f) : 1;
    for (int y = MAX(y0, 0); y < MIN(y0 + h, s->h); y++) for (int x = MAX(x0, 0); x < MIN(x0 + w, s->w); x++) {
        int sx = MIN((x - x0) / z, img.w - 1), sy = MIN((y - y0) / z, img.h - 1); u32 p;
        if (n == 1) p = img.px[(s64)sy * img.w + sx]; else { u32 r = 0, g = 0, b = 0, a = 0, c = 0; for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) { u32 q = img.px[(s64)MIN(sy + j, img.h - 1) * img.w + MIN(sx + i, img.w - 1)]; r += q >> 16 & 255; g += q >> 8 & 255; b += q & 255; a += q >> 24; c++; } p = a / c << 24 | r / c << 16 | g / c << 8 | b / c; }
        u32 a = p >> 24; if (a < 255) { u32 q = ((x ^ y) & 8) ? 0x50 : 0x38, o = 0xff; for (int k = 16; k >= 0; k -= 8) o = o << 8 | (((p >> k & 255) * a + q * (255 - a)) / 255); p = o; } s->px[(s64)y * s->stride + x] = p; }
    menu_paint(); ask_paint();
}
static void act(int id) { if (id == FIT) { zoom = 0; ox = oy = 0; } if (id == FULL) zoom = 1; if (id == WALL && !wallpaper_set(path)) ask_show(T("Wallpaper"), T("This picture cannot be used"), 0, false); win_redraw(); }
static void mouse(int x, int y, int b, int chg, int wh) {
    if (ask_mouse(x, y, b, chg) >= 0) return; int q = menu_mouse(x, y, b, chg); if (q >= 0) { if (q) act(q); return; } if (!ok) return;
    if (wh && (wh = win_steps(wh, 60))) { if (!zoom) zoom = fit(); zoom = CLAMP(wh > 0 ? zoom * 1.2f : zoom / 1.2f, .02f, 16); win_redraw(); }
    if (chg == 2 && b & 2) { item m[] = {{"Set as wallpaper", 0, WALL}, {0}, {"Fit to window", "0", FIT, .mark = !zoom}, {"Actual size", "1", FULL, .mark = zoom == 1}}; menu_show(x, y, m, 4); win_redraw(); return; }
    if (chg == 1) { dr = b & 1; dx = x - ox; dy = y - oy; } else if (dr && b & 1) { ox = x - dx; oy = y - dy; win_redraw(); }
}
static void key(int c, int m, int ch) { if (ask_key(c, ch) >= 0) return; int q = menu_key(c, ch); if (q >= 0) { if (q) act(q); return; } if (ch == '0' || ch == ' ') act(FIT); if (ch == '1') act(FULL); if (c == K_ESC) exit(0); }
int main(int c, char **v) {
    if (c < 2) { dprintf(2, "usage: view IMAGE\n"); return 1; } if (*v[1] == '/') strlcpy(path, v[1], sizeof path); else { char d[700]; if (getcwd(d, 700) <= 0) *d = 0; snprintf(path, sizeof path, "%s/%s", d, v[1]); }
    ok = image_load(v[1], &img); char *b = strrchr(v[1], '/'); win.icon = "image"; if (!win_open(b ? b + 1 : v[1], ok ? CLAMP(img.w, 320, 1100) : 480, ok ? CLAMP(img.h, 240, 700) : 300)) return 1; win.draw = draw; win.mouse = mouse; win.key = key; win_loop(); }
