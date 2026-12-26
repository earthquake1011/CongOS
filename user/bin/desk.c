// The desktop: compositor, window manager, panel, launcher menu and desktop icons.
#include "../lib/gui.h"
#include "../lib/wifi.h"
#include "../lib/chip.h"
#include "../lib/swirl.h"
#include "../lib/motion.h"
#define TITLE_H 34
#define SHADE(front) (look.light ? front ? 110 : 60 : front ? 170 : 90)
#define RAD look.rad                                                 // at most 16
#define BHI(a) SEE(look.btext == 0xff1d1d1f || look.btext == 0xff1b1b1f ? 0 : 0xffffff, a)      // a veil on the taskbar
#include "../lib/telex.h"
typedef struct cl { int fd; u32 *map; u64 maplen; surf s; rect r; char title[64], icon[32]; bool mapped, min, max, plain, full; rect old, before; struct cl *below; int off; char part[sizeof(msg)];
    u32 *nmap; u64 nlen; surf ns; u32 gem, ngem; bool bare, smax, sfull, wait, asked, startmax, startfull, runs; int look, edge, askw, askh, minw, minh; u64 askat; rect want; struct anim *an; bool born; } cl;   // r is the content area, max and full what was asked for, smax and sfull what is on the screen. ns: the next picture, not drawn yet. gem, ngem: their numbers when the graphics chip can read them. bare: draws its own title
static cl *top; static surf fb, back, wall, glass; static int W, H, mx, my, btn, mods; static bool bgr, vi, menu, ctx, caps; static rect dmg[16]; static int ndmg; static int lsock, inp; static cl *drag, *grab; static int dragmode, ox, oy; static rect dr0; static int ctxx, ctxy; static u64 lastclick; static int lx, ly;
static struct { const char *name, *icon; char *argv[5]; surf img; } apps[40] = {{"Files", "folder", {"files", 0}}, {"Terminal", "term", {"term", 0}}, {"Text Editor", "edit", {"edit", 0}}, {"Claude Code", "claude", {"term", "sh", "-c", "cd /D; [ -x /usr/bin/claude ] || install claude; claude; exec sh", 0}}, {"Task Manager", "tasks", {"tasks", 0}}, {"Settings", "gear", {"settings", 0}}, {"Screenshot", "shot", {"shot", 0}}}; static int napps = 7;
static cl *base; static bool ondesk; static u64 baseat;             // base: `files --desktop`, the icons on the wallpaper; ondesk: it has the keyboard
#define SH 30                                                       // how far window shadows reach
static rect pad(rect m) { return (rect){m.x - SH, m.y - SH, m.w + 2 * SH, m.h + 2 * SH}; }
// Programs that bring a .desktop file (anything from "install") join the menu and the search.
static u64 appsat; static int nbuilt; static void pic(surf *s, int x, int y, int z, const surf *m) { for (int j = 0; j < z; j++) for (int i = 0; i < z; i++) { int x0 = i * m->w / z, x1 = MAX((i + 1) * m->w / z, x0 + 1), y0 = j * m->h / z, y1 = MAX((j + 1) * m->h / z, y0 + 1); u32 a = 0, r = 0, g = 0, b = 0, c = 0; for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) { u32 p = m->px[(s64)v * m->stride + u], k = p >> 24; a += k; r += (p >> 16 & 255) * k; g += (p >> 8 & 255) * k; b += (p & 255) * k; c++; } if (a) fill(s, (rect){x + i, y + j, 1, 1}, a / c << 24 | r / a << 16 | g / a << 8 | b / a); } }
static void icon_any(surf *s, int x, int y, int z, const char *n) { if (*n == '#') pic(s, x, y, z, &apps[n[1] - 'A'].img); else icon_draw(s, x, y, z, n); }
static void load_apps(void) {
    struct stat st; if (!nbuilt) nbuilt = napps; u64 t = stat("/usr/share/applications", &st) < 0 ? 1 : (u64)st.mtime * 1000000000 + st.mtn; if (t == appsat) return; appsat = t; napps = nbuilt; struct stat fx; if (stat("/usr/bin/firefox", &fx) < 0) { int k = napps++; apps[k].name = "Get Firefox"; apps[k].icon = "globe"; apps[k].argv[0] = "term"; apps[k].argv[1] = "sh"; apps[k].argv[2] = "-c"; apps[k].argv[3] = "install firefox && echo Firefox is now in the menu.; exec sh"; apps[k].argv[4] = 0; }
    int f = open("/usr/share/applications", O_RDONLY | O_DIRECTORY, 0); if (f < 0) return; char b[8192]; s64 r;
    while ((r = getdents(f, b, sizeof b)) > 0) for (s64 i = 0; i < r && napps < 24;) { struct dirent *d = (void *)(b + i); i += d->reclen; char p[400], nm[64] = "", ex[300] = "", ic[100] = ""; bool hide = false, term = false, in = false; if (!strstr(d->name, ".desktop")) continue; snprintf(p, sizeof p, "/usr/share/applications/%s", d->name); char *x = read_file(p, 0); for (char *l = x; l && *l;) { char *e = strchr(l, '\n'); if (e) *e = 0; if (*l == '[') in = !strcmp(l, "[Desktop Entry]"); if (in) { if (!strncmp(l, "Name=", 5)) strlcpy(nm, l + 5, 64); if (!strncmp(l, "Exec=", 5)) strlcpy(ex, l + 5, 300); if (!strncmp(l, "Icon=", 5)) strlcpy(ic, l + 5, 100); hide |= !strncmp(l, "NoDisplay=true", 14) || !strncmp(l, "Hidden=true", 11); term |= !strncmp(l, "Terminal=true", 13); } if (!e) break; l = e + 1; } free(x); if (hide || !*nm || !*ex) continue;
        char *o = ex; for (char *q = ex; *q; q++) if (*q == '%' && q[1]) q++; else *o++ = *q; *o = 0; int k = napps++; apps[k].name = strdup(nm); apps[k].argv[0] = term ? "term" : "wayrun"; apps[k].argv[1] = "sh"; apps[k].argv[2] = "-c"; char c[340]; snprintf(c, sizeof c, "cd /D; exec %s", ex); apps[k].argv[3] = strdup(c); apps[k].argv[4] = 0; apps[k].icon = term ? "term" : "file"; static const char *sz[] = {"128x128", "64x64", "48x48", "256x256", "32x32"}; for (int z = 0; z < 6; z++) { if (z < 5) { if (*ic == '/') strlcpy(p, ic, sizeof p); else snprintf(p, sizeof p, "/usr/share/icons/hicolor/%s/apps/%s.png", sz[z], ic); } else snprintf(p, sizeof p, "/usr/share/pixmaps/%s.png", ic); if (image_load(p, &apps[k].img)) { static char tag[40][3]; tag[k][0] = '#'; tag[k][1] = 'A' + k; apps[k].icon = tag[k]; break; } } }
    close(f); }
static rect screen(void) { return (rect){0, 0, W, H}; }
static void damage(rect r) {
    r = rect_and(r, screen()); if (!r.w) return;
    for (int i = 0; i < ndmg; i++) { rect u = rect_or(dmg[i], r); if ((s64)u.w * u.h <= (s64)dmg[i].w * dmg[i].h + (s64)r.w * r.h + 4096) { dmg[i] = u; return; } }
    if (ndmg == 16) { for (int i = 1; i < 16; i++) dmg[0] = rect_or(dmg[0], dmg[i]); ndmg = 1; }
    dmg[ndmg++] = r;
}
static cl *active(void); static bool covered(void) { cl *c = active(); return c && c->sfull; }      // a window fills the whole screen: no title, no taskbar
static int th(cl *c) { return c->bare ? 0 : TITLE_H; }                // the title above a window
static int rim(cl *c) { return c->bare || c->smax ? 1 : MAX(look.edge, 1); }
static rect frame(cl *c) { if (c->sfull) return c->r; int t = c->bare ? 1 : TITLE_H, e = rim(c); return (rect){c->r.x - e, c->r.y - t, c->r.w + 2 * e, c->r.h + t + e}; }
static rect outer(cl *c) { rect f = frame(c); return (rect){f.x - SH, f.y - SH, f.w + 2 * SH, f.h + 2 * SH}; }
static int shape;                                                    // of the pointer: 0 the arrow, otherwise the edges it would pull: 1 left, 2 right, 4 top, 8 bottom
static rect curs(void) { return (rect){mx - 13, my - 13, 27, 34}; }
static rect panel(void) { return covered() ? (rect){0, H, 0, 0} : (rect){0, H - PANEL_H, W, PANEL_H}; }
static int wlan = -1, vol = -1;                                     // Wi-Fi: -1 no adapter, 0 not connected, 1 to 4 signal, 5 connecting; sound volume, -1: no sound output
static int ntask(void) { int n = 0; for (cl *c = top; c; c = c->below) n += c->mapped; return n; }
static int sboxw(void) { return look.bar ? MIN(170, W / 7) : MIN(260, W / 5); } static int taskw(void) { int n = ntask(); return look.bar ? n ? MIN(look.bar == 3 ? 60 : 46, (W - 560 - sboxw()) / n) : 0 : 0; }
static int barx(void) { return look.bar && look.bar != 3 ? MAX((W - 48 - sboxw() - 10 - ntask() * taskw()) / 2, 8) : 8; }      // where the start button stands
static rect logo(void) { return (rect){barx(), H - PANEL_H + 6, 40, 36}; }
static rect sbox(void) { return (rect){barx() + 48, H - PANEL_H + 6, sboxw(), 36}; }
static int bat = -1, bstate, blimit, light = -1; static bool bopen, bdrag;      // battery in percent, what it does (B_...), how far it is charged; brightness of the screen. -1: not known
enum { B_IDLE, B_IN, B_OUT, B_FULL };
static int trayw0(void) { return wlan >= 0 ? 226 : vol >= 0 ? 188 : 146; } static bool lamps(void) { return bat >= 0 || light >= 0; } static int trayw(void) { return trayw0() + (lamps() ? 38 : 0); }
static rect dock(int i) { int x = barx() - 8; return i ? (rect){W - trayw(), H - PANEL_H + 1, trayw() - 6, PANEL_H - 4} : (rect){x, H - PANEL_H + 1, W - 2 * x, PANEL_H - 4}; }      // the two islands of a dock
static rect wifir(void) { return (rect){W - 180, H - PANEL_H + 7, 34, 34}; }
static bool vmute, vopen, vdrag; static u64 vshow;                // The slider also appears for a moment when a volume key is pressed
static rect volr(void) { return (rect){W - (wlan >= 0 ? 218 : 180), H - PANEL_H + 7, 34, 34}; }
static int volo(void); static rect volp(void) { return (rect){W - 308, H - PANEL_H - 8 - 60 + volo(), 300, 60}; }
static rect volt(void) { rect p = volp(); return (rect){p.x + 54, p.y + 10, p.w - 54 - 58, 40}; }
static rect batr(void) { return (rect){W - trayw0() - 30, H - PANEL_H + 7, 34, 34}; }
static int bato(void); static rect batp(void) { int h = (light >= 0 ? 56 : 8) + (bat >= 0 ? 36 : 0); return (rect){W - 328, H - PANEL_H - 8 - h + bato(), 320, h}; } static rect batt(void) { rect p = batp(); return (rect){p.x + 54, p.y + 8, p.w - 54 - 58, 40}; }
static rect langr(void) { return (rect){W - 138, H - PANEL_H + 11, 34, 26}; }
static rect sr_(void), tabs_(void);
// Menus rise a little and fade in when they open.
enum { P_MENU, P_CTX, P_FIND, P_VOL, P_TABS, P_OVER, P_BAT, NPOP }; static struct { u64 at; int off, al; } pop[NPOP] = {{0, 0, 256}, {0, 0, 256}, {0, 0, 256}, {0, 0, 256}, {0, 0, 256}, {0, 0, 256}, {0, 0, 256}};
static void pop_up(int i) { if (!moves) return; pop[i].at = now_ns(); pop[i].al = 0; pop[i].off = 14; }
static rect menur(void) { return (rect){look.bar ? CLAMP(barx() - 20, 8, W - 260) : 8, H - PANEL_H - 8 - (napps + 3) * 40 - 8 + pop[P_MENU].off, 250, (napps + 3) * 40 + 8}; }
static int volo(void) { return pop[P_VOL].off; } static int bato(void) { return pop[P_BAT].off; }
static const char *ctxi[4]; static int nctx; static cl *ctxc;          // the small menu: of a window (ctxc) or of the taskbar
static rect ctxr(void) { return (rect){CLAMP(ctxx, 4, W - 200), MIN(ctxy, H - PANEL_H - 12 - nctx * 32) + pop[P_CTX].off / 2, 196, 8 + nctx * 32}; }
static void task_layout(int i, rect *r) { int n = ntask(); rect b = sbox(); int x = b.x + b.w + 10, w = look.bar ? taskw() : n ? MIN(180, (W - 232 - x) / n) : 0; *r = (rect){x + i * w, H - PANEL_H + 6, w - 6, 36}; }
static int by_fd(const void *a, const void *b) { return (*(cl **)a)->fd - (*(cl **)b)->fd; }
static int tasks(cl **o) { int n = 0; for (cl *c = top; c; c = c->below) if (c->mapped && n < 32) o[n++] = c; sort(o, n, 8, by_fd); return n; }
static cl *active(void) { if (ondesk && base) return base; for (cl *c = top; c; c = c->below) if (c->mapped && !c->min) return c; return base; }
static void draw_cursor(surf *s) {
    if (shape == 16) { for (int k = 0; k < 2; k++) { float w = k ? 1.5f : 4; u32 col = k ? 0xffffffff : 0xff101216; line(s, mx - 9, my + .5f, mx + 10, my + .5f, w, col); line(s, mx + .5f, my - 9, mx + .5f, my + 10, w, col); } return; }
    if (shape) for (int way = 0; way < 2; way++) {                   // two arrow heads and a line between them, light on dark
        float dx = shape & 3 ? 1 : 0, dy = shape & 12 ? 1 : 0; if (dx && dy) { dx = .72f; dy = shape == 5 || shape == 10 ? .72f : -.72f; } if (shape == 15) { dx = !way; dy = way; }
        for (int k = 0; k < 2; k++) { float w = k ? 1.7f : 4.2f; u32 col = k ? 0xffffffff : 0xff101216; line(s, mx - dx * 9, my - dy * 9, mx + dx * 9, my + dy * 9, w, col); for (int e = -1; e < 2; e += 2) for (int q = -1; q < 2; q += 2) { float px = mx + e * dx * 10, py = my + e * dy * 10; line(s, px, py, px - e * dx * 5 - q * dy * 5, py - e * dy * 5 + q * dx * 5, w, col); } } if (way || shape != 15) return;
    }
    static const char *m[] = {"X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X", "X.........X", "X......XXXXX", "X...X..X", "X..XX..X", "X.X  X..X", "XX   X..X", "X     X..X", "      X..X", "       XX"};
    for (int y = 0; y < NELEM(m); y++) for (int x = 0; m[y][x]; x++) if (m[y][x] != ' ') fill(s, (rect){mx + x, my + y, 1, 1}, m[y][x] == 'X' ? 0xff101216 : 0xffffffff);
}
// Whatever the mouse is on lights up, and goes out more slowly when it has left. heat(): how bright r is now, 0 to 255.
static struct { rect r; float k; } warm[24]; static cl *pointed;      // pointed: the window under the mouse, 0 when a menu or the taskbar is above it
static int heat(rect r) { int f = -1; for (int i = 0; i < NELEM(warm); i++) { if (!warm[i].r.w) f = i; else if (warm[i].r.x == r.x && warm[i].r.y == r.y && warm[i].r.w == r.w && warm[i].r.h == r.h) return (int)(warm[i].k * 255); } if (f < 0 || drag || !rect_has(r, mx, my)) return 0; warm[f].r = r; warm[f].k = moves ? .02f : 1; return moves ? 5 : 255; }
static rect around(rect r) { return (rect){r.x - 14, r.y - 14, r.w + 28, r.h + 28}; }
static bool heat_step(u64 now) { static u64 last; float dt = MIN((now - last) / 1e9f, .04f); last = now; bool busy = false; for (int i = 0; i < NELEM(warm); i++) if (warm[i].r.w) { bool on = !drag && rect_has(warm[i].r, mx, my); float o = warm[i].k, k = moves ? CLAMP(o + (on ? dt / .11f : -dt / .28f), 0.f, 1.f) : on; warm[i].k = k; if (k != o) { damage(around(warm[i].r)); busy = true; } if (!on && k <= 0) warm[i].r.w = 0; } return busy; }
static void lamp(surf *s, rect r, int rad, int a) { if (a < 2) return; round_rect(s, r, rad, BHI(0x1c * a >> 8)); gleam(s, r, rad, CLAMP(mx, r.x, r.x + r.w), r.y + r.h, MAX(r.w, 60) * 3 / 4, pale(C_ACC), look.bar == 3 ? a * 3 / 4 : a * 7 / 16); round_frame(s, r, rad, BHI(0x38 * a >> 8)); }      // on the taskbar
// The buttons of a title: 0 close, 1 maximize, 2 minimize.
static rect wbtn(cl *c, int i) { rect f = frame(c); switch (look.buttons) { case 1: return i ? (rect){f.x + f.w - 8 - 46 - 28 * i, f.y, 28, 20} : (rect){f.x + f.w - 8 - 46, f.y, 46, 20}; case 2: return (rect){f.x + 9 + (i ? 3 - i : 0) * 21, f.y + 6, 21, 22}; case 3: return (rect){f.x + f.w - 34 - i * 28, f.y + 4, 28, 26}; } return (rect){f.x + f.w - 44 * (i + 1), f.y, 44, TITLE_H}; }
static void draw_btn(surf *s, cl *c, int i, bool act) {
    rect b = wbtn(c, i); int hot = glass_alone || c != pointed ? 0 : heat(b); bool h = !drag && rect_has(b, mx, my), any = false; int cx = b.x + b.w / 2, cy = b.y + b.h / 2; u32 k = act || h ? look.ttext : look.ttext2; if (look.buttons == 2) for (int j = 0; j < 3; j++) any |= rect_has(wbtn(c, j), mx, my);
    if (look.buttons == 1) {                                         // glossy: light above, dark in the middle, light again below, and a glow from below when the mouse comes
        rect r = {b.x, b.y - 6, b.w, b.h + 6}; bool red = !i && (act || hot); u32 lo = i ? 0x2f8fe0 : 0xff3a18; if (hot) halo(s, (rect){b.x, b.y - 6, b.w, b.h + 5}, 5, 0, 0, 12, SEE(i ? 0x6cc4ff : 0xff6a48, hot)); surf t = surf_clip(*s, b);
        round_rect(&t, r, 5, red ? act ? 0xd8b8301c : SEE(0xc8402c, 0x60 + hot / 2) : SEE(0xffffff, act ? 0x44 : 0x2c)); if (hot) round_rect(&t, r, 5, SEE(i ? 0x4aa8f0 : 0xf04a2c, hot * 3 / 4)); for (int y = 0; y < b.h - 1; y++) { bool up = y < b.h * 9 / 20; int a = up ? 0x88 - y * 5 : (y - b.h * 9 / 20) * 7; fill(&t, (rect){b.x + 1, b.y + y, b.w - 2, 1}, SEE(0xffffff, MAX(a, 0))); if (!up) fill(&t, (rect){b.x + 1, b.y + y, b.w - 2, 1}, SEE(0, 0x14)); }
        gleam(&t, (rect){b.x + 1, b.y, b.w - 2, b.h - 1}, 3, cx, b.y + b.h, b.w * 2 / 3, i ? 0xb8f4ff : 0xffd890, hot); (void)lo; round_frame(&t, (rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, 4, 0x70ffffff); round_frame(&t, r, 5, act ? 0xa0203448 : 0x68203448); k = i ? hot > 128 ? 0xff0a2a48 : 0xff1c2e42 : red ? 0xffffffff : 0xff1c2e42; cy--; }
    if (look.buttons == 2) { static const u32 d[] = {0xffff5f57, 0xff28c840, 0xfffebc2e}; round_rect(s, (rect){cx - 6, cy - 6, 12, 12}, 6, act || any ? d[i] : 0xffcfcfd4); if (hot) { halo(s, (rect){cx - 6, cy - 6, 12, 12}, 6, 0, 0, 9, SEE(d[i], hot)); round_rect(s, (rect){cx - 6, cy - 6, 12, 12}, 6, SEE(0xffffff, 0x50 * hot >> 8)); } round_frame(s, (rect){cx - 6, cy - 6, 12, 12}, 6, 0x28000000); if (!any) return; k = 0xa0000000; }
    if (look.buttons == 3) { round_rect(s, (rect){cx - 11, cy - 11, 22, 22}, 11, !i && act ? look.acc : SEE(0xffffff, 0x1c)); if (hot) { halo(s, (rect){cx - 11, cy - 11, 22, 22}, 11, 0, 0, 9, SEE(i ? 0xffffff : 0xff9a6a, hot * 3 / 4)); round_rect(s, (rect){cx - 11, cy - 11, 22, 22}, 11, SEE(0xffffff, 0x40 * hot >> 8)); } if (!i && act) k = 0xffffffff; }
    if (!look.buttons && hot) { fill(s, b, i ? HI(0x20 * hot >> 8) : SEE(C_RED, hot)); gleam(s, b, 0, cx, b.y + b.h, 40, i ? pale(C_ACC) : 0xffc0a0, hot / 2); if (!i && hot > 100) k = 0xffffffff; } int z = look.buttons == 2 ? 3 : 4;
    if (i == 0) { line(s, cx - z, cy - z, cx + z + 1, cy + z + 1, 1.3f, k); line(s, cx + z + 1, cy - z, cx - z, cy + z + 1, 1.3f, k); } else if (i == 1) { if (look.buttons == 2) { fill(s, (rect){cx - 3, cy, 7, 1}, k); fill(s, (rect){cx, cy - 3, 1, 7}, k); } else round_frame(s, (rect){cx - z - 1, cy - z - 1, 2 * z + 2, 2 * z + 2}, 2, k); } else fill(s, (rect){cx - z - 1, cy, 2 * z + 2, 1}, k);
}
// The glass of a window: its title, and with a wide edge also the three other sides.
static int panes(cl *c, rect *o) { if (c->bare || c->sfull) return 0; rect f = frame(c); int e = rim(c), n = 0, h = f.h - TITLE_H - e; o[n++] = (rect){f.x, f.y, f.w, TITLE_H}; if (e > 1) { o[n++] = (rect){f.x, f.y + TITLE_H, e, h}; o[n++] = (rect){f.x + f.w - e, f.y + TITLE_H, e, h}; o[n++] = (rect){f.x, f.y + f.h - e, f.w, e}; } return n; }
static void glow_text(surf *s, int x, int y, u32 c, const char *t) { static const s8 d[][2] = {{-3, 0}, {3, 0}, {0, -3}, {0, 3}, {-2, -2}, {2, 2}, {-2, 2}, {2, -2}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}}; for (int i = 0; i < NELEM(d); i++) text(s, f_bold, 14, x + d[i][0], y + d[i][1], 0x48ffffff, t); text(s, f_bold, 14, x, y, c, t); }      // dark letters stay readable on any glass
static void draw_win(surf *s, cl *c, bool act, bool flat) {           // flat: only what is inside the frame, for a moving picture
    rect f = frame(c); if (!rect_and(outer(c), s->clip).w) return; u32 tint = act ? look.title : look.title2; bool box = !c->smax && !c->sfull && !flat;
    static u32 cs[4 * 16 * 16]; if (box) { shadow(s, f, SH, SHADE(act)); round_corners(s, f, RAD, cs, false); } if (c->bare || c->sfull) goto content; rect t = {f.x, f.y, f.w, TITLE_H}, gl[4]; int ng = panes(c, gl); glass_alone = flat ? &glass : 0;
    for (int i = 0; i < ng; i++) { if (tint >> 24 < 255) frost(s, gl[i]); fill(s, gl[i], tint); if (look.shine && sheer) streaks(s, gl[i]); } if (look.buttons == 1) for (int i = 0; i < 16; i++) fill(s, (rect){t.x, t.y + i, t.w, 1}, SEE(0xffffff, 90 - i * 4));      // gloss
    int x0 = look.buttons == 2 ? f.x + 78 : f.x + 10, x1 = look.buttons == 2 ? f.x + f.w - 12 : wbtn(c, 2).x - 6, iw = c->icon[0] ? 28 : 0, tw = text_w(f_bold, 14, c->title, -1) + iw, x = look.middle ? CLAMP(f.x + (f.w - tw) / 2, x0, MAX(x1 - tw, x0)) : x0; surf q = surf_clip(*s, (rect){x0, f.y, x1 - x0, TITLE_H}); if (iw) icon_draw(&q, x, f.y + 7, 20, c->icon);
    if (look.buttons == 1) glow_text(&q, x + iw, f.y + 22, act ? look.ttext : look.ttext2, c->title); else text(&q, f_bold, 14, x + iw, f.y + 22, act ? look.ttext : look.ttext2, c->title); for (int i = 0; i < 3; i++) draw_btn(s, c, i, act); glass_alone = 0;
    if (rim(c) > 2) { round_frame(s, (rect){c->r.x - 2, c->r.y - 2, c->r.w + 4, c->r.h + 4}, 0, 0x60ffffff); round_frame(s, (rect){c->r.x - 1, c->r.y - 1, c->r.w + 2, c->r.h + 2}, 0, 0x90304860); }
content:
    blit(s, c->r.x, c->r.y, &c->s, (rect){0, 0, c->r.w, c->r.h});
    if (c->s.w < c->r.w) fill(s, (rect){c->r.x + c->s.w, c->r.y, c->r.w - c->s.w, c->r.h}, C_BG);
    if (c->s.h < c->r.h) fill(s, (rect){c->r.x, c->r.y + c->s.h, c->r.w, c->r.h - c->s.h}, C_BG);
    if (!c->smax && !c->sfull && rim(c) < 2) round_frame(s, f, 0, C_LINE); if (box) { round_corners(s, f, RAD, cs, true); if (rim(c) > 2) round_frame(s, (rect){f.x + 1, f.y + 1, f.w - 2, f.h - 2}, RAD - 1, 0x88ffffff); round_frame(s, f, RAD, look.light ? act ? 0x60000000 : 0x38000000 : act ? 0x50ffffff : 0x28ffffff); }
}
// --- windows that move: a picture of the window is scaled and faded until it is where it belongs. Everything goes by the clock, so a slow moment shortens nothing.
enum { A_OPEN = 1, A_CLOSE, A_MIN, A_UNMIN, A_SIZE };
struct anim { int kind, al, al0; u64 at; surf pic; rect from, to, cur; float bend, slide; bool genie, done; }; static struct anim *ghosts[6];      // ghosts: windows that are closed already
static rect between(rect a, rect b, float k) { return (rect){a.x + (int)((b.x - a.x) * k), a.y + (int)((b.y - a.y) * k), a.w + (int)((b.w - a.w) * k), a.h + (int)((b.h - a.h) * k)}; }
static rect small(rect r, float k) { int w = MAX((int)(r.w * k), 2), h = MAX((int)(r.h * k), 2); return (rect){r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h}; }
static rect reach(struct anim *a) { return pad(a->genie ? rect_or(a->from, a->to) : a->cur); }
static void anim_free(struct anim *a) { if (a) { free(a->pic.px); free(a); } }
static rect task_of(cl *c) { cl *t[32]; int k = tasks(t); rect r = {W / 2, H - PANEL_H + 6, 40, 36}; for (int i = 0; i < k; i++) if (t[i] == c) task_layout(i, &r); r.w = MIN(r.w, 46); return r; }
static struct anim *anim_new(cl *c, int kind, bool act) {            // the picture is taken now
    rect f = frame(c); if (!moves || fx.on || c->startfull || c->sfull || !c->s.px || f.w < 8 || f.h < 8 || f.w > 4096 || f.h > 4096) return 0; struct anim *a = calloc(1, sizeof *a), *o = c->an; a->kind = kind; a->al0 = 256; a->pic = surf_new(f.w, f.h); surf s = {a->pic.px - (s64)f.y * f.w - f.x, W, H, f.w, f}; s.w = f.x + f.w; s.h = f.y + f.h; draw_win(&s, c, act, true);
    a->from = a->to = f; if (kind == A_OPEN) { a->from = small(f, .92f); a->al0 = 0; } if (kind == A_CLOSE) a->to = small(f, .92f); if (kind == A_MIN || kind == A_UNMIN) { a->to = task_of(c); a->genie = look.genie && !c->smax ? true : look.genie; if (kind == A_UNMIN && !a->genie) { rect t = a->to; a->to = f; a->from = t; a->al0 = 0; } }
    if (o) { if (!o->genie && !a->genie) { a->from = o->cur; a->al0 = o->al; } damage(reach(o)); anim_free(o); } a->cur = a->from; a->al = a->al0; c->an = 0; return a;
}
static void anim_step(struct anim *a, u64 now) {
    static const int ms[] = {0, 190, 150, 220, 210, 200}; if (!a->at) a->at = now; float k = MIN((now - a->at) / ((a->genie ? 360 : ms[a->kind]) * 1e6f), 1.f), z = 1 - k, e = 1 - z * z * z; damage(reach(a));
    if (a->genie) { if (a->kind == A_UNMIN) k = 1 - k; a->bend = ease(k / .5f); a->slide = ease((k - .25f) / .75f); a->al = k > .85f ? (int)((1 - k) / .15f * 256) : 256; }
    else if (a->kind == A_CLOSE || a->kind == A_MIN) { e = a->kind == A_MIN ? ease(k) : k; a->cur = between(a->from, a->to, e); a->al = (int)(a->al0 * (a->kind == A_MIN ? 1 - k * k : 1 - k)); }
    else { a->cur = between(a->from, a->to, e); a->al = a->al0 + (int)((256 - a->al0) * MIN(k * 1.7f, 1.f)); } damage(reach(a)); a->done = now - a->at >= (u64)(a->genie ? 360 : ms[a->kind]) * 1000000;
}
static void card(surf *s, const surf *p, rect r, int al, bool act) {  // a picture of a window: shadow, round corners, faded
    int rad = MIN(RAD, MIN(r.w, r.h) / 2); static u32 cs[4 * 16 * 16]; if (rad < 1 || !p->px || !rect_and(pad(r), s->clip).w) return; shadow(s, r, SH, SHADE(act) * al >> 8); round_corners(s, r, rad, cs, false);
    if (p->w == r.w && p->h == r.h && al >= 256) blit(s, r.x, r.y, p, (rect){0, 0, r.w, r.h}); else zoom(s, p, r, al); round_corners(s, r, rad, cs, true); round_frame(s, r, rad, SEE(look.light ? 0 : 0xffffff, 0x40 * al >> 8));
}
static void anim_draw(surf *s, struct anim *a, bool act) { if (!rect_and(reach(a), s->clip).w || !a->al) return; if (a->genie) suck(s, &a->pic, a->from, a->to, a->bend, a->slide, a->al, RAD); else card(s, &a->pic, a->cur, a->al, act); }
static void ghost(struct anim *a) { if (!a) return; for (int i = 0; i < NELEM(ghosts); i++) if (!ghosts[i]) { ghosts[i] = a; return; } anim_free(a); }
// --- messages in the corner: they slide in, stay five seconds, or as long as the mouse is on them, and leave
static struct note { char title[64], text[136], icon[32]; u64 at, gone; float x, y; } notes[4]; static int nnotes; static u64 notet;
static int noteh(void) { return 72; } static rect noter(int i) { return (rect){W - 396 + (int)notes[i].x, (int)notes[i].y, 380, noteh() - 8}; } static float notey(int i) { return H - PANEL_H - 6 - (nnotes - i) * noteh(); }
static void note_add(const char *t, const char *x, const char *ic) { if (nnotes == 4) { damage(pad(noter(0))); memmove(notes, notes + 1, 3 * sizeof *notes); nnotes--; } struct note *n = &notes[nnotes++]; memset(n, 0, sizeof *n); strlcpy(n->title, t, 64); strlcpy(n->text, x, 136); strlcpy(n->icon, ic, 32); n->at = now_ns(); n->x = moves ? 412 : 0; n->y = notey(nnotes - 1); damage(pad(noter(nnotes - 1))); }
static void note_draw(surf *s, int i) { rect r = noter(i); if (!rect_and(pad(r), s->clip).w) return; struct note *n = &notes[i]; shadow(s, r, SH, 150); glassy(s, r, 12, POP(0xdc)); icon_draw(s, r.x + 14, r.y + 14, 36, n->icon); surf q = surf_clip(*s, (rect){r.x, r.y, r.w - 14, r.h}); text(&q, f_bold, 14, r.x + 64, r.y + (*n->text ? 27 : 37), C_TEXT, n->title); text(&q, f_sans, 13, r.x + 64, r.y + 47, C_DIM, n->text); }
static bool notes_step(u64 now) {                                    // true while something moves
    float dt = MIN((now - notet) / 1e9f, .05f), k = MIN(dt * 13, 1.f); notet = now; bool busy = false; for (int i = 0; i < nnotes; i++) { struct note *n = &notes[i]; rect o = noter(i); if (!n->gone && now - n->at > 5000000000ull) { if (rect_has(o, mx, my)) n->at = now - 4000000000ull; else n->gone = now; }
        float tx = n->gone ? 420 : 0, ty = notey(i); if (!moves) { n->x = tx; n->y = ty; } else { n->x += (tx - n->x) * k; n->y += (ty - n->y) * k; if (n->x - tx < 1 && tx - n->x < 1) n->x = tx; if (n->y - ty < 1 && ty - n->y < 1) n->y = ty; } rect r = noter(i); if (r.x != o.x || r.y != o.y) { damage(pad(o)); damage(pad(r)); } busy |= n->x != tx || n->y != ty;
        if (n->gone && n->x == tx) { damage(pad(r)); memmove(n, n + 1, (--nnotes - i) * sizeof *n); i--; busy = true; } } return busy;
}
static bool ov_step(u64);
// In "Cool and quiet" the processor may still run at full speed for a moment after a click, Enter or a new window; a video or a page that scrolls needs none of it.
static u64 quick_until; static void speed(bool on) { int f = open("/dev/power", O_WRONLY | O_CLOEXEC, 0); if (f >= 0) { write(f, on ? "boost 1" : "boost 0", 7); close(f); } }
static void quick(void) { if (!quick_until) speed(true); quick_until = now_ns() + 3000000000; }
static int quick_wait(int t) { if (!quick_until) return t; u64 n = now_ns(); if (n >= quick_until) { char on[8]; conf_get("boost", on, 8); speed(*on == 0x31); quick_until = 0; return t; } int l = (quick_until - n) / 1000000 + 1; return t < 0 || t > l ? l : t; }
static struct { cl *c, *last; float v, rest; u64 at; } glide;         // c: the window that still scrolls by itself; v: 1/120 steps in a millisecond
static void send(cl *, msg);
static bool glide_step(u64 now) { cl *c = glide.c; if (!c) return false; float dt = MIN(now - glide.at, 50000000) / 1e6f; glide.at = now; glide.rest += glide.v * dt; glide.v *= MAX(1 - dt / 325, 0.f); int k = glide.rest; glide.rest -= k; if (k) send(c, (msg){.type = M_SCROLL, .a = mx - c->r.x, .b = my - c->r.y, .d = k}); if (glide.v < .05f && glide.v > -.05f) glide.c = 0; return true; }
static bool motion_step(void) {                                      // moves everything on; false when all is at rest
    u64 now = now_ns(); bool busy = heat_step(now); if (nnotes) busy |= notes_step(now); busy |= ov_step(now); busy |= glide_step(now); for (cl *c = top; c; c = c->below) if (c->an) { anim_step(c->an, now); if (c->an->done) { anim_free(c->an); c->an = 0; } else busy = true; } for (int i = 0; i < NELEM(ghosts); i++) if (ghosts[i]) { anim_step(ghosts[i], now); if (ghosts[i]->done) { anim_free(ghosts[i]); ghosts[i] = 0; } else busy = true; }
    static rect (*const place_[NPOP])(void) = {menur, ctxr, sr_, volp, tabs_, screen, batp}; for (int i = 0; i < NPOP; i++) if (pop[i].at) { float k = MIN((now - pop[i].at) / 1.3e8f, 1.f), z = 1 - k; damage(pad(place_[i]())); pop[i].al = 256 - (int)(z * z * 256); pop[i].off = (int)(z * z * 14); if (k >= 1) { pop[i].at = 0; pop[i].al = 256; pop[i].off = 0; } else busy = true; damage(pad(place_[i]())); } return busy;
}
// What is drawn between veil and unveil appears as far as the menu has faded in.
static struct { u32 *px; rect r; } under; static void veil(surf *s, rect r, int i) { under.px = 0; if (pop[i].al >= 256) return; under.r = rect_and(r, s->clip); if (!under.r.w) return; under.px = malloc((u64)under.r.w * under.r.h * 4); surf u = surf_wrap(under.px, under.r.w, under.r.h, under.r.w); blit(&u, 0, 0, s, under.r); }
static void unveil(surf *s, int i) { if (!under.px) return; u32 a = 256 - pop[i].al; rect r = under.r; for (int y = 0; y < r.h; y++) { u32 *o = s->px + (s64)(r.y + y) * s->stride + r.x, *u = under.px + (s64)y * r.w; for (int x = 0; x < r.w; x++) { u32 p = o[x], q = u[x]; o[x] = 0xff000000 | (((p & 0xff00ff) * (256 - a) + (q & 0xff00ff) * a) >> 8 & 0xff00ff) | (((p & 0xff00) * (256 - a) + (q & 0xff00) * a) >> 8 & 0xff00); } } free(under.px); under.px = 0; }
static void draw_rows(surf *s, rect m, int n, int rh, const char *(*name)(int), const char *(*icon)(int)) { shadow(s, m, SH, 150); glassy(s, m, look.rad + 2, POP(0xd4)); for (int i = 0; i < n; i++) { rect r = {m.x + 6, m.y + 4 + i * rh, m.w - 12, rh}; { rect o = {r.x, r.y + 1, r.w, r.h - 2}; plate(s, o, 7, heat(o), mx, my); } const char *ic = icon ? icon(i) : 0; if (ic) icon_any(s, r.x + 8, r.y + (rh - 24) / 2, 24, ic); text(s, f_sans, 14, r.x + (ic ? 44 : 12), r.y + rh / 2 + 5, C_TEXT, T(name(i))); } }
static const char *mname(int i) { return i < napps ? apps[i].name : (const char *[]){"Sleep", "Restart", "Shut Down"}[i - napps]; }
static const char *micon(int i) { return i < napps ? apps[i].icon : "power"; } static const char *cname(int i) { return ctxi[i]; }
// --- search: apps, settings, open windows, folders, files, and text inside files
static const struct { const char *name, *tab, *icon, *words; } sets[] = {
    {"Wallpaper", "wallpaper", "image", "background desktop picture hinh nen anh nen personalization"}, {"Themes", "themes", "theme", "look style appearance dark light animations effects transparency giao dien chu de hieu ung trong suot sang toi personalization"}, {"Language", "language", "globe", "tieng viet english ngon ngu dich vietnamese"}, {"Display", "display", "desktop", "screen resolution graphics man hinh do phan giai monitor"}, {"Wi-Fi", "wi-fi", "wifi", "wifi wireless network internet mang khong day ket noi mat khau"}, {"Storage", "storage", "drive", "disk space drive o dia o cung dung luong bo nho luu tru free"},
    {"Power", "power", "power", "nguon battery pin brightness do sang man hinh sac"}, {"Sleep", "power", "power", "ngu suspend"}, {"Restart", "power", "power", "khoi dong lai reboot"}, {"Shut down", "power", "power", "tat may power off"}, {"About this computer", "about", "gear", "thong tin may system info cpu ram memory processor version bo xu ly phien ban"}};
static const char *akeys[] = {"thu muc explorer o dia tep tin file manager", "cmd console shell cli dong lenh lenh", "notepad soan thao van ban note ghi chu", "ai tro ly lap trinh code assistant anthropic", "quan ly tac vu tien trinh process cpu ram memory kill end task tat chuong trinh treo lag", "cai dat thiet lap control panel tuy chinh"};
enum { R_APP, R_SET, R_WIN, R_DIR, R_FILE, R_TEXT }; static const char *kinds[] = {"App", "Setting", "Window", "Folder", "File", "Text match"}, *chips[] = {"All", "Apps", "Settings", "Folders", "Files"};
static struct res { int kind, idx, score; } rs[80]; static int nrs, ssel, stop_, chip; static bool sopen; static char q[200], typed[200]; static bool typed_ok; static char recent[16][300]; static int nrecent; static int cpipe = -1, cpid; static u64 cat_; static char cq[200];
// The overview: all windows side by side in a sheet of glass over the desktop, with the search above them. Opened by Win, or Alt twice.
struct tile { cl *c; rect from, to, cur; surf pic; bool on, asks, old; u64 closing; };        // on: matches what is typed; pic: scaled down with care, made when all is at rest and again, twice a second at most, when the program has drawn (old)
static struct { bool on, leave, redo, rest; int n, sel, hot; float fade, f0; u64 at, fat, hat, made; struct tile t[32]; rect list; surf pane; bool stale; } ov; static void ov_end(void), ov_layout(void); static bool ov_key(int, int);
static rect sr(void) { if (ov.on && !ov.leave) return ov.list; return (rect){look.bar && look.bar != 3 ? (W - MIN(640, W - 80)) / 2 : 56, H - PANEL_H - 10 - MIN(560, H - PANEL_H - 30) + pop[P_FIND].off, MIN(640, W - 80), MIN(560, H - PANEL_H - 30)}; }
static rect sr_(void) { return sr(); }
static int srows(void) { return (sr().h - 58) / 54; }
static void cstop(void) { if (cpipe >= 0) { close(cpipe); cpipe = -1; kill(cpid, SIGKILL); } }
static void add_res(int kind, int idx, int score) { if (chip && !(chip == 1 ? kind == R_APP || kind == R_WIN : chip == 2 ? kind == R_SET : chip == 3 ? kind == R_DIR : kind == R_FILE || kind == R_TEXT)) return; int i = nrs; if (nrs == 80) { if (rs[79].score >= score) return; i = 79; } else nrs++; for (; i && rs[i - 1].score < score; i--) rs[i] = rs[i - 1]; rs[i] = (struct res){kind, idx, score}; }
static int words(char *b, char **w) { int n = 0; for (char *p = b; *p && n < 8;) { while (*p == ' ') p++; if (!*p) break; w[n++] = p; while (*p && *p != ' ') p++; if (*p) *p++ = 0; } return n; }
static int by_path(const char *p) { for (int i = 1; i < nsix; i++) { const char *s = strrchr(p, '/'); char t[600]; if (!s || strcmp(s + 1, snames + six[i].name)) continue; index_path(i, t, sizeof t); if (!strcmp(t, p)) return i; } return -1; }
static void search_for(void) {
    char b[200], *w[8]; fold(q, b, sizeof b); int nw = words(b, w), sc; nrs = ssel = stop_ = 0; cstop(); cat_ = 0; index_refresh();
    if (!nw) { for (int i = 0; i < nrecent; i++) { int k = by_path(recent[i]); if (k > 0) add_res((six[k].mode & S_MT) == S_DIR ? R_DIR : R_FILE, k, 1000 - i); } for (int i = 0; i < napps; i++) add_res(R_APP, i, 500 - i); return; }
    char t[1300], fn[1300]; for (int i = 0; i < napps; i++) { fold(apps[i].name, fn, 200); sc = match_score(fn, w, nw); if (!sc && lang) { fold(T(apps[i].name), fn, 200); sc = match_score(fn, w, nw); } if (sc) add_res(R_APP, i, sc + 90); else if (i < NELEM(akeys) && (sc = match_score(akeys[i], w, nw))) add_res(R_APP, i, sc + 40); }
    for (int i = 0; i < NELEM(sets); i++) { fold(sets[i].name, fn, 200); sc = match_score(fn, w, nw); if (!sc && lang) { fold(T(sets[i].name), fn, 200); sc = match_score(fn, w, nw); } if (sc) add_res(R_SET, i, sc + 70); else if ((sc = match_score(sets[i].words, w, nw))) add_res(R_SET, i, sc + 35); }
    for (cl *c = top; c; c = c->below) if (c->mapped) {                       // by its title, or by the program it belongs to; in the overview what runs comes before what could be started
        fold(c->title, fn, 200); sc = match_score(fn, w, nw); for (int i = 0; i < napps && !sc && c->icon[0]; i++) if (!strcmp(apps[i].icon, c->icon)) { fold(apps[i].name, fn, 200); sc = match_score(fn, w, nw); if (!sc && i < NELEM(akeys)) sc = match_score(akeys[i], w, nw) / 2; } if (sc) add_res(R_WIN, c->fd, sc + (ov.on ? 150 : 50)); }
    bool dots = *q == '.';
    for (int i = 1; i < nsix; i++) {
        const char *f = sfold + six[i].fold; if (*f == '.' && !dots) continue; if ((sc = match_score(f, w, nw)) == 0) { if (nw < 2) continue; bool any = false; for (int k = 0; k < nw && !any; k++) any = strstr(f, w[k]) != 0; if (!any) continue; index_path(i, t, sizeof t); fold(t, fn, sizeof fn); if (!(sc = match_score(fn, w, nw))) continue; sc = sc / 2 + 5; }   // several words may be spread over the folder names
        int a = i; bool hid = false; while (six[a].parent) { a = six[a].parent; hid |= snames[six[a].name] == '.'; } if (hid && !dots) continue; const char *r = snames + six[a].name; bool dir = (six[i].mode & S_MT) == S_DIR; bool own = !strcmp(r, "D") || !strcmp(r, "E") || !strcmp(r, "root"); if (a == i) { if (own) continue; } sc += (own ? 25 : -25) + (dir ? 6 : 0); index_path(i, t, sizeof t); for (int k = 0; k < nrecent; k++) if (!strcmp(t, recent[k])) sc += 25; if (sc < 1) sc = 1; add_res(dir ? R_DIR : R_FILE, i, sc);
    }
    if (strlen(q) >= 3 && (!chip || chip == 4)) { cat_ = now_ns() + 200000000; strlcpy(cq, b, sizeof cq); fold(q, cq, sizeof cq); }
}
// typed holds the keys as pressed: Telex turns "wifi" into "ưìi", which finds nothing
static void search_two(void); static void search_run(void) { search_two(); if (ov.on && !ov.leave) ov_layout(); }
static void search_two(void) {
    search_for(); if (nrs || !vi || !typed_ok || !*typed || !strcmp(typed, q)) return; char keep[sizeof q]; strlcpy(keep, q, sizeof keep); strlcpy(q, typed, sizeof q); search_for(); strlcpy(q, keep, sizeof q);
}
static void content_start(void) {                                    // a child scans file contents, so typing never waits for the disk
    int p[2]; cat_ = 0; if (pipe2(p, O_CLOEXEC) < 0) return; if (!(cpid = fork())) { char *w[8]; int nw = words(cq, w), hits = 0; static char d[65536], fd_[140000]; char t[1300]; close(p[0]);
        for (int i = 1; i < nsix && hits < 40; i++) { if ((six[i].mode & S_MT) != S_REG || !six[i].size || six[i].size > 4 << 20) continue; int a = i; bool hid = snames[six[i].name] == '.'; while (six[a].parent) { a = six[a].parent; hid |= snames[six[a].name] == '.'; } const char *r = snames + six[a].name; if (hid || (strcmp(r, "D") && strcmp(r, "E") && strcmp(r, "root"))) continue; index_path(i, t, sizeof t); int f = open(t, O_RDONLY, 0); if (f < 0) continue; bool hit = false; s64 n; while (!hit && (n = read(f, d, sizeof d - 1)) > 0) { if (memcmp(d, "\x7f" "ELF", 4) == 0) break; bool bin = false; for (int k = 0; k < n && k < 1000; k++) bin |= !d[k]; if (bin) break; d[n] = 0; fold(d, fd_, sizeof fd_); hit = true; for (int k = 0; k < nw; k++) hit &= strstr(fd_, w[k]) != 0; } close(f); if (hit) { hits++; write(p[1], &i, 4); } } exit(0); }
    close(p[1]); cpipe = p[0];
}
static void content_read(void) { int v[32]; s64 n = read(cpipe, v, sizeof v); if (n <= 0) { close(cpipe); cpipe = -1; return; } for (int i = 0; i < n / 4; i++) { bool dup = false; for (int k = 0; k < nrs; k++) dup |= rs[k].kind >= R_DIR && rs[k].idx == v[i]; if (!dup) add_res(R_TEXT, v[i], 0); } damage(pad(sr())); }
static void sopen_set(bool on) { if (sopen == on) return; damage(pad(sr())); sopen = on; if (!on && ov.on) ov_end(); if (on) { pop_up(P_FIND); load_apps(); q[0] = typed[0] = 0; chip = 0; search_run(); } else cstop(); damage(pad(sr())); damage(panel()); }
static void remember(const char *p) { int i = 0; while (i < nrecent && strcmp(recent[i], p)) i++; if (i == nrecent && nrecent < 16) nrecent++; if (i == 16) i = 15; memmove(recent + 1, recent, i * sizeof *recent); strlcpy(recent[0], p, 300); mkdir("/root/.config", 0755); int f = open("/root/.config/recent", O_WRONLY | O_CREAT | O_TRUNC, 0600); for (i = 0; i < nrecent; i++) dprintf(f, "%s\n", recent[i]); close(f); }
static void raise(cl *);
static void sgo(int i, bool where) {
    if (i < 0 || i >= nrs) return; struct res r = rs[i]; char t[1300]; if (r.kind >= R_DIR) index_path(r.idx, t, sizeof t); sopen_set(false);
    if (r.kind == R_APP) launch(apps[r.idx].argv); else if (r.kind == R_SET) { char *a[] = {"settings", (char *)sets[r.idx].tab, 0}; launch(a); } else if (r.kind == R_WIN) { for (cl *c = top; c; c = c->below) if (c->fd == r.idx) { raise(c); break; } }
    else if (where) { char *a[] = {"files", "-s", t, 0}; launch(a); } else { remember(t); if (!strncmp(t, "/bin/", 5)) { char *a[] = {"term", "sh", "-c", 0, 0}; char cmd[1500]; snprintf(cmd, sizeof cmd, "%s; exec sh", t); a[3] = cmd; launch(a); } else open_path(t); }
}
// --- programs that take too much memory: the kernel pauses them and we ask what to do
static struct { int pid, mb; char name[24]; bool closed; u64 until; } warn; static rect wr(void) { return (rect){(W - 460) / 2, H / 2 - 90, 460, warn.closed ? 96 : 168}; }
static void warn_read(int fd) { char b[128]; s64 n = read(fd, b, 127); if (n <= 0) return; b[n] = 0; char *p = strchr(b, ' '); if (!p) return; char *e; int pid = strtol(p, &e, 10), mb = strtol(e, &e, 10); if (*e == ' ') e++; char *nl = strchr(e, '\n'); if (nl) *nl = 0; bool cl = *b == 'c'; if (cl && warn.pid && !warn.closed && warn.pid != pid) return; warn.pid = pid; warn.mb = mb; warn.closed = cl; strlcpy(warn.name, e, 24); warn.until = cl ? now_ns() + 7000000000 : 0; damage(pad(wr())); }
static rect wb(int i) { rect r = wr(); return (rect){r.x + 20 + i * 214, r.y + 114, 206, 36}; }
static void draw_warn(surf *s) {
    rect r = wr(); shadow(s, r, SH, 190); glassy(s, r, 14, POP(0xe4)); char m[160], z[24]; fmt_size(z, 24, (u64)warn.mb << 20); icon_draw(s, r.x + 20, r.y + 24, 40, "tasks"); snprintf(m, sizeof m, warn.closed ? T("%s was closed") : T("%s is using %s of memory"), warn.name, z); text(s, f_bold, 16, r.x + 76, r.y + 40, C_TEXT, m); text(s, f_sans, 13, r.x + 76, r.y + 62, C_DIM, T(warn.closed ? "It used up the memory the computer needs to stay fast." : "It is paused so that the computer stays fast."));
    if (!warn.closed) for (int i = 0; i < 2; i++) { rect b = wb(i); bool h = rect_has(b, mx, my); round_rect(s, b, 8, i ? HI(h ? 0x40 : 0x24) : h ? 0xffef6a62 : C_RED); const char *t = T(i ? "Let it continue" : "Close program"); text(s, f_bold, 14, b.x + (b.w - text_w(f_bold, 14, t, -1)) / 2, b.y + 23, i ? C_TEXT : 0xffffffff, t); }
}
static void draw_search(surf *s) {
    rect m = sr(); if (ov.on) round_rect(s, m, 12, SEE(look.light ? 0xffffff : 0, 0x98)); else { shadow(s, m, SH, 170); glassy(s, m, 14, POP(0xd8)); } int x = m.x + 14;
    for (int i = 0; i < NELEM(chips); i++) { int w = text_w(f_sans, 13, T(chips[i]), -1) + 26; rect r = {x, m.y + 12, w, 28}; round_rect(s, r, 14, i == chip ? C_ACC : HI(rect_has(r, mx, my) ? 0x30 : 0x18)); text(s, i == chip ? f_bold : f_sans, 13, x + 13, r.y + 19, i == chip ? 0xffffffff : C_TEXT, T(chips[i])); x += w + 8; }
    if (!nrs) { const char *n = T("No results"); text(s, f_sans, 15, m.x + (m.w - text_w(f_sans, 15, n, -1)) / 2, m.y + m.h / 2, C_DIM, n); }
    for (int i = stop_; i < nrs && i < stop_ + srows(); i++) {
        rect r = {m.x + 8, m.y + 50 + (i - stop_) * 54, m.w - 16, 52}; bool h = rect_has(r, mx, my); if (i == ssel) { round_rect(s, r, 9, SEE(C_ACC, 0x38)); round_rect(s, (rect){r.x, r.y + 14, 3, 24}, 1, C_ACC); } { int a = heat(r); if (a) { if (i != ssel) round_rect(s, r, 9, HI(0x18 * a >> 8)); gleam(s, r, 9, CLAMP(mx, r.x, r.x + r.w), CLAMP(my, r.y, r.y + r.h), 170, pale(C_ACC), a / 3); } } (void)h;
        char sub[400], t[1300]; const char *nm = "", *ic = "file"; struct res *e = &rs[i]; if (e->kind == R_APP) { nm = T(apps[e->idx].name); ic = apps[e->idx].icon; strlcpy(sub, T("App"), sizeof sub); } else if (e->kind == R_SET) { nm = T(sets[e->idx].name); ic = sets[e->idx].icon; strlcpy(sub, T("Setting"), sizeof sub); } else if (e->kind == R_WIN) { for (cl *c = top; c; c = c->below) if (c->fd == e->idx) { nm = c->title; ic = c->icon; } strlcpy(sub, T("Open window"), sizeof sub); } else { nm = snames + six[e->idx].name; ic = file_icon(nm, six[e->idx].mode); index_path(six[e->idx].parent, t, sizeof t); path_show(t, sub, sizeof sub); }
        icon_any(s, r.x + 12, r.y + 10, 32, ic); const char *kd = e->kind == R_FILE && !strcmp(sub, "A: › bin") ? T("Command") : T(kinds[e->kind]); int kw = text_w(f_sans, 12, kd, -1); surf c = surf_clip(*s, (rect){r.x, r.y, r.w - kw - 28, r.h}); text(&c, f_bold, 14, r.x + 56, r.y + 23, C_TEXT, nm); text(&c, f_sans, 12, r.x + 56, r.y + 41, C_DIM, sub); text(s, f_sans, 12, r.x + r.w - kw - 14, r.y + 31, C_DIM, kd);
    }
}
static bool skey(int code, int m, int ch) {                          // keyboard while the search panel is open
    if (ov.on && !*q && ov_key(code, ch)) return true; int l = strlen(q); damage(pad(sr())); damage(panel());
    if (code == K_ESC) { if (*q) { q[0] = 0; search_run(); } else sopen_set(false); } else if (code == K_DOWN || code == K_UP) { ssel = CLAMP(ssel + (code == K_DOWN ? 1 : -1), 0, MAX(nrs - 1, 0)); if (ssel < stop_) stop_ = ssel; if (ssel >= stop_ + srows()) stop_ = ssel - srows() + 1; } else if (code == K_TAB) { chip = (chip + (m & MOD_SHIFT ? NELEM(chips) - 1 : 1)) % NELEM(chips); search_run(); } else if (ch == '\n') sgo(ssel, m & MOD_CTRL);
    else if (code == K_BS) { if (m & MOD_CTRL) l = 0; else if (l) do l--; while (l && (q[l] & 0xc0) == 0x80); q[l] = 0; search_run(); } else if (ch >= 32 && !(m & (MOD_CTRL | MOD_ALT)) && l < 190) { l += utf8_put(q + l, ch); q[l] = 0; search_run(); } return true;
}
// --- battery and brightness of the screen
static void bat_look(void) {
    int o = bat, os = bstate, ol = light, oh = blimit; char *t = read_file("/dev/battery", 0), *p; bat = -1; if (t && !strncmp(t, "charge ", 7) && !strstr(t, "state none")) { bat = strtol(t + 7, 0, 10); bstate = strstr(t, "state charging") ? B_IN : strstr(t, "state discharging") ? B_OUT : strstr(t, "state full") ? B_FULL : B_IDLE; if ((p = strstr(t, "limit "))) blimit = strtol(p + 6, 0, 10); } free(t);
    light = -1; if ((t = read_file("/dev/backlight", 0)) && !strncmp(t, "brightness ", 11)) light = strtol(t + 11, 0, 10); free(t); if (o != bat || os != bstate || ol != light || oh != blimit) { damage(panel()); if (bopen) damage(pad(batp())); } }
static void light_set(int v) { if (light < 0) return; char b[24]; v = CLAMP(v, 5, 100); if (v == light) return; int f = open("/dev/backlight", O_WRONLY | O_CLOEXEC, 0); if (f < 0) return; snprintf(b, 24, "brightness %d", v); write(f, b, strlen(b)); close(f); light = v; snprintf(b, 24, "%d", v); conf_set("bright", b); if (bopen) damage(pad(batp())); }
static void vol_open(bool); static void bat_open(bool on) { if (on == bopen) return; damage(pad(batp())); bopen = on; if (on) { vol_open(false); pop_up(P_BAT); } bdrag = false; damage(pad(batp())); damage(panel()); }
static void bat_first(void) {                                        // what was chosen last time; the kernel leaves the battery's controller alone when it is so already
    static bool lit, told, low; char b[24], v[8]; if (light >= 0 && !lit) { lit = true; conf_get("bright", v, 8); if (*v) light_set(strtol(v, 0, 10)); } if (bat >= 0 && !told) { told = true; conf_get("charge", v, 8); if (*v) { snprintf(b, 24, "limit %d", (int)strtol(v, 0, 10)); int f = open("/dev/battery", O_WRONLY | O_CLOEXEC, 0); if (f >= 0) { write(f, b, strlen(b)); close(f); } } }
    if (bstate == B_OUT && bat >= 0 && bat <= 15) { if (!low) { char m[100]; snprintf(m, 100, T("%d%% left. Plug the charger in."), bat); note_add(T("The battery is low"), m, "power"); } low = true; } else if (bstate != B_OUT || bat > 20) low = false; }
static void sun(surf *s, int x, int y, u32 c) { round_rect(s, (rect){x + 6, y + 6, 8, 8}, 4, c); static const signed char d[8][4] = {{9, 1, 9, 3}, {9, 16, 9, 18}, {1, 9, 3, 9}, {16, 9, 18, 9}, {4, 4, 5, 5}, {14, 14, 15, 15}, {4, 15, 5, 14}, {14, 5, 15, 4}}; for (int i = 0; i < 8; i++) line(s, x + d[i][0], y + d[i][1], x + d[i][2], y + d[i][3], 2, c); }
static void battery(surf *s, int x, int y, u32 c, u32 inner) {       // 22 x 20; a bolt when the charger is in, the filling is green while it charges
    u32 g = look.light ? 0xff1f9d55 : 0xff5fe08a; round_frame(s, (rect){x, y + 4, 20, 12}, 3, c); round_rect(s, (rect){x + 20, y + 8, 2, 4}, 1, c); round_rect(s, (rect){x + 2, y + 6, MAX(16 * bat / 100, 2), 8}, 1, bstate == B_OUT && bat <= 15 ? C_RED : bstate == B_IN ? g : c); if (bstate == B_OUT) return;
    static const signed char d[3][4] = {{12, 3, 7, 10}, {7, 10, 13, 10}, {13, 10, 8, 17}}; for (int w = 4; w; w -= 2) for (int i = 0; i < 3; i++) line(s, x + d[i][0], y + d[i][1], x + d[i][2], y + d[i][3], w, w == 4 ? inner : c); }
static void bat_draw(surf *s) {
    rect v = batp(); veil(s, pad(v), P_BAT); shadow(s, v, SH, 130); glassy(s, v, 10, POP(0xe6)); int y = v.y + 12; char n[120];
    if (light >= 0) { rect t = batt(); sun(s, v.x + 18, v.y + 18, C_TEXT); int at = t.w * (light - 5) / 95; round_rect(s, (rect){t.x, t.y + 18, t.w, 4}, 2, HI(0x40)); if (at) round_rect(s, (rect){t.x, t.y + 18, at, 4}, 2, C_ACC); round_rect(s, (rect){t.x + at - 8, t.y + 12, 16, 16}, 8, look.light ? C_ACC : 0xffffffff); snprintf(n, 8, "%d", light); text(s, f_bold, 14, v.x + v.w - 20 - text_w(f_bold, 14, n, -1), v.y + 33, C_TEXT, n); y = v.y + 58; }
    if (bat >= 0) { battery(s, v.x + 17, y, C_TEXT, C_PANEL | 0xff000000); if (bstate == B_IDLE && blimit < 100) snprintf(n, 120, T("%d%%, plugged in, charges up to %d%%"), bat, blimit); else snprintf(n, 120, T(bstate == B_IN ? "%d%%, charging" : bstate == B_OUT ? "%d%%, on battery" : bstate == B_FULL ? "%d%%, full" : "%d%%, plugged in"), bat); surf q = surf_clip(*s, (rect){v.x, v.y, v.w - 14, v.h}); text(&q, f_sans, 14, v.x + 54, y + 15, C_TEXT, n); } unveil(s, P_BAT); }
static void speaker(surf *s, int x, int y, u32 c) {                   // 20 x 20: no waves when quiet, crossed out when muted
    fill(s, (rect){x + 1, y + 7, 4, 6}, c); for (int i = 0; i < 5; i++) fill(s, (rect){x + 5 + i, y + 6 - i, 1, 8 + i * 2}, c);
    if (vmute || !vol) { line(s, x + 13, y + 7, x + 19, y + 13, 1.6f, C_RED); line(s, x + 19, y + 7, x + 13, y + 13, 1.6f, C_RED); return; } line(s, x + 12, y + 7, x + 13.5f, y + 10, 1.5f, c); line(s, x + 13.5f, y + 10, x + 12, y + 13, 1.5f, c); if (vol > 45) { line(s, x + 15, y + 4, x + 18, y + 10, 1.5f, c); line(s, x + 18, y + 10, x + 15, y + 16, 1.5f, c); }
}
static void vol_look(void) { char *t = read_file("/dev/volume", 0); int o = vol, m = vmute; vol = -1; if (t && !strncmp(t, "volume ", 7)) { vol = strtol(t + 7, 0, 10); char *p = strstr(t, "muted "); vmute = p && p[6] == '1'; } free(t); if (o != vol || m != vmute) { damage(panel()); if (vopen) damage(pad(volp())); } }
static void vol_set(int v, bool m) { if (vol < 0) return; char b[24]; v = CLAMP(v, 0, 100); for (int k = 0; k < 2; k++) { int f = open("/dev/volume", O_WRONLY, 0); if (f < 0) return; snprintf(b, 24, k ? "muted %d" : "volume %d", k ? m : v); write(f, b, strlen(b)); close(f); } vol_look(); snprintf(b, 24, "%d", vol); conf_set("volume", b); }
static void bat_open(bool);
static void vol_open(bool on) { if (on == vopen) return; if (on) bat_open(false); damage(pad(volp())); vopen = on; if (on) pop_up(P_VOL); vdrag = false; damage(pad(volp())); damage(panel()); }

// Alt+Tab as in Windows: the windows in the order they were used last, so a short press goes back and forth between two. Held longer, it shows them with a picture each.
static struct { bool on, shown, eaten; int n, sel, tw; u64 at, next; cl *w[32]; surf pic[32]; } sw; static void raise(cl *); static void close_menus(void);
static rect swr(int i) { int th = sw.tw * 9 / 16 + 34, k = MIN(MAX((W - 80) / sw.tw, 1), sw.n), h = (sw.n + k - 1) / k; rect p = {(W - k * sw.tw) / 2 - 12, (H - h * th) / 2 - 12, k * sw.tw + 24, h * th + 24}; return i < 0 ? p : (rect){p.x + 12 + i % k * sw.tw, p.y + 12 + i / k * th, sw.tw, th}; }      // tile i, or all of it
static rect tabs_(void) { return swr(-1); }
static int sw_at(int x, int y) { if (sw.shown) for (int i = 0; i < sw.n; i++) if (rect_has(swr(i), x, y)) return i; return -1; }
static void sw_pick(int i) { if (i == sw.sel) return; if (sw.shown) { damage(swr(sw.sel)); damage(swr(i)); } sw.sel = i; }
static void sw_end(bool go) { if (!sw.on) return; cl *c = go && sw.n ? sw.w[sw.sel] : 0; if (sw.shown) damage(pad(swr(-1))); for (int i = 0; i < sw.n; i++) { free(sw.pic[i].px); sw.pic[i].px = 0; } sw.on = sw.shown = false; if (c) raise(c); }
static void sw_step(int d, bool again) {                             // again: the key repeats; that is slower than typing and stops at the end
    u64 t = now_ns(); if (again && (!sw.on || t < sw.next)) return; sw.next = t + (again ? 110000000 : 600000000);
    if (!sw.on) { cl *a = active(); sw.n = 0; for (int k = 0; k < 2; k++) for (cl *c = top; c; c = c->below) if (c->mapped && c->min == k && sw.n < 32) sw.w[sw.n++] = c; if (!sw.n) return; close_menus(); sopen_set(false); sw.on = true; sw.shown = false; sw.at = t + 130000000; sw.sel = sw.w[0] == a ? 0 : d > 0 ? -1 : 0; }
    int i = sw.sel + d; if (again && (i < 0 || i >= sw.n)) return; sw_pick((i + sw.n) % sw.n);
}
static void sw_show(void) {                                          // still held after a moment: now the pictures are worth making
    sw.shown = true; pop_up(P_TABS); for (sw.tw = 280; sw.tw > 100 && swr(-1).h > H - 40;) sw.tw -= 12;
    for (int i = 0; i < sw.n; i++) { surf *s = &sw.w[i]->s; if (!s->px || !s->w || !s->h) continue; int w = sw.tw - 20, h = sw.tw * 9 / 16 - 12, x = MIN(w, s->w), y = (s64)x * s->h / s->w; if (y > h) { y = h; x = (s64)y * s->w / s->h; } sw.pic[i] = surf_new(MAX(x, 1), MAX(y, 1)); surf_scale(&sw.pic[i], s); } damage(pad(swr(-1)));
}
static void sw_gone(cl *c) { for (int i = 0; i < sw.n && sw.on; i++) if (sw.w[i] == c) { if (sw.shown) damage(pad(swr(-1))); free(sw.pic[i].px); sw.n--; for (int k = i; k < sw.n; k++) { sw.w[k] = sw.w[k + 1]; sw.pic[k] = sw.pic[k + 1]; } sw.pic[sw.n].px = 0; if (sw.sel > i || sw.sel == sw.n) sw.sel = MAX(sw.sel - 1, 0); if (!sw.n) sw.on = sw.shown = false; } }
static int sw_wait(int ms) { u64 t = now_ns(); return !sw.on || sw.shown ? ms : MIN(ms, sw.at > t ? (int)((sw.at - t) / 1000000) + 1 : 0); }
static void sw_draw(surf *s) {
    rect p = swr(-1); shadow(s, p, SH, 180); glassy(s, p, 14, POP(0xdc));
    for (int i = 0; i < sw.n; i++) { rect r = swr(i); if (!rect_and(r, s->clip).w) continue; rect b = {r.x + 3, r.y + 3, r.w - 6, r.h - 6}; if (i == sw.sel) { u32 k = look.light ? C_ACC : 0xffffffff; round_rect(s, b, 10, HI(0x24)); round_frame(s, b, 10, k); round_frame(s, (rect){b.x + 1, b.y + 1, b.w - 2, b.h - 2}, 9, k); }
        icon_draw(s, r.x + 11, r.y + 9, 20, sw.w[i]->icon[0] ? sw.w[i]->icon : "file"); surf t = surf_clip(*s, (rect){r.x, r.y, r.w - 12, r.h}); text(&t, f_sans, 13, r.x + 38, r.y + 24, C_TEXT, sw.w[i]->title); surf *m = &sw.pic[i]; if (m->px) blit(s, r.x + (r.w - m->w) / 2, r.y + 34 + (r.h - 42 - m->h) / 2, m, (rect){0, 0, m->w, m->h}); }
}
static struct { int k, step; u64 t; bool shown; } bye; static void bye_draw(surf *); static rect byer(void);
static void send(cl *, msg); static void vol_open(bool);
// --- the overview. hat: when another tile was marked; pane: the glass, made of what is behind it, again when that has changed (stale)
static rect ovp(void) { int w = MIN(1240, W * 4 / 5), h = MIN(780, (H - PANEL_H) * 5 / 6); return (rect){(W - w) / 2, (H - PANEL_H - h) / 2, w, h}; }      // the sheet
static bool within(rect r, rect o) { return r.x >= o.x && r.y >= o.y && r.x + r.w <= o.x + o.w && r.y + r.h <= o.y + o.h; } static bool ov_hides(rect d) { rect p = ovp(); return ov.on && ov.fade >= 1 && within(d, (rect){p.x + 16, p.y + 16, p.w - 32, p.h - 32}); }
static rect ov_field(void) { rect p = ovp(); int w = MIN(560, p.w - 60); return (rect){p.x + (p.w - w) / 2, p.y + 20, w, 44}; }
static int ov_apps(void) { return MIN(napps, (ovp().w - 40) / 104); } static rect ov_app(int i) { rect p = ovp(); return (rect){p.x + (p.w - ov_apps() * 104) / 2 + i * 104, p.y + p.h - 106, 104, 100}; }
static rect ov_x(struct tile *t) { return (rect){t->cur.x + t->cur.w - 16, t->cur.y - 14, 30, 30}; } static const char *ov_name(struct tile *t) { return t->asks ? T("It wants an answer. Click to see it.") : t->c->title; }
static rect ov_label(struct tile *t) { rect r = t->cur; int most = MAX(r.w, 170), w = MIN(text_w(f_bold, 13, ov_name(t), -1) + 46, most); return (rect){r.x + (r.w - w) / 2, r.y + r.h + 9, w, 28}; }
static void ov_all(void) { damage(pad(ovp())); }
static void ov_layout(void) {                                        // the columns that leave the most room for each window
    int n = 0; for (int i = 0; i < ov.n; i++) { struct tile *t = &ov.t[i]; bool was = t->on; t->on = !*q; for (int k = 0; k < nrs && !t->on; k++) t->on = rs[k].kind == R_WIN && rs[k].idx == t->c->fd; if (t->on) n++; if (t->on && !was) t->cur.w = 0; }
    rect p = ovp(), a = {p.x + 20, p.y + 74, p.w - 40, *q ? MIN(p.h / 3, 210) : p.h - 74 - 108}; int best = 1, cw = 0, ch = 0, i = 0; float most = 0; for (int k = 1; k <= n; k++) { int r = (n + k - 1) / k, w = a.w / k, h = a.h / r; float z = MIN((w - 40) / 16.f, (h - 66) / 10.f); if (z > most) { most = z; best = k; cw = w; ch = h; } } ch = MIN(ch, 460); cw = MIN(cw, (ch - 66) * 9 / 5 + 40);
    int rows = n ? (n + best - 1) / best : 0, y0 = a.y + (a.h - rows * ch) / 2; for (int k = 0; k < ov.n; k++) { struct tile *t = &ov.t[k]; if (!t->on) continue; int row = i / best, in = MIN(best, n - row * best), x = a.x + (a.w - in * cw) / 2 + i % best * cw, y = y0 + row * ch, w = MAX(t->c->s.w, 1), h = MAX(t->c->s.h, 1); float z = MIN(MIN((float)(cw - 40) / w, (float)(ch - 66) / h), 1.f); w = MAX((int)(w * z), 24); h = MAX((int)(h * z), 24);
        t->to = (rect){x + (cw - w) / 2, y + 16 + (ch - 58 - h) / 2, w, h}; t->from = t->cur.w ? t->cur : small(t->to, .85f); i++; }
    int y = n ? a.y + a.h + 4 : a.y, w = MIN(760, p.w - 40); ov.list = *q ? (rect){p.x + (p.w - w) / 2, y, w, p.y + p.h - y - 10} : (rect){W / 2, H, 0, 0}; if (ov.sel >= ov.n) ov.sel = ov.n - 1; ov.at = now_ns(); ov.rest = false; ov_all();
}
static void ov_open(void) {
    if (ov.on || fx.on || bye.step || drag || sw.on) return; for (cl *c = top; c; c = c->below) if (c->startfull) return; close_menus(); sopen_set(false); bat_open(false); vol_open(false); memset(&ov, 0, sizeof ov); ov.hot = ov.sel = -1; ov.on = true; ov.fat = now_ns();
    for (int k = 0; k < 2; k++) for (cl *c = top; c; c = c->below) if (c->mapped && c->min == k && ov.n < 32) ov.t[ov.n++].c = c; if (ov.n) ov.sel = 0; sopen_set(true);
}
static void ov_end(void) { if (ov.leave) return; ov.leave = true; ov.f0 = ov.fade; ov.fat = now_ns(); ov_all(); }
static void ov_gone(cl *c) { for (int i = 0; i < ov.n && ov.on; i++) if (ov.t[i].c == c) { free(ov.t[i].pic.px); memmove(&ov.t[i], &ov.t[i + 1], (--ov.n - i) * sizeof *ov.t); if (ov.sel > i) ov.sel--; ov.hot = -1; ov.redo = true; break; } }
static void ov_go(cl *c) { sopen_set(false); raise(c); }
static void ov_mark(int h) { if (h >= 200) damage(ov_app(h - 200)); else if (h >= 0) damage(pad(rect_or(ov.t[h % 100].cur, ov_label(&ov.t[h % 100])))); }
static void ov_pick(int i) { if (i == ov.sel) return; ov_mark(ov.sel); ov.sel = i; ov.hat = now_ns(); ov_mark(i); }
static void ov_close(struct tile *t) { send(t->c, (msg){.type = M_CLOSE}); t->closing = now_ns(); t->asks = false; ov_all(); }
static bool still, unseen; static void compose(rect);                 // still: a picture for a screenshot or for the glass, without the pointer and not shown; unseen: without the overview
static void ov_glass(void) {                                         // the wallpaper with a hint of the windows on it, made small, blurred, with stronger colors, then large again under a thin tint and some light from above
    rect p = ovp(); int w = p.w / 8, h = p.h / 8; if (!ov.pane.px) ov.pane = surf_new(p.w, p.h); ov.stale = false; if (!sheer) { fill(&ov.pane, (rect){0, 0, p.w, p.h}, look.light ? look.panel : look.bg); return; }
    still = unseen = true; compose(p); still = unseen = false; surf a = surf_new(w, h), b = surf_new(w, h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { u32 rb = 0, g = 0; for (int j = 0; j < 4; j++) { s64 o = (s64)(p.y + y * 8 + j * 2) * W + p.x + x * 8; const u32 *q = back.px + o, *u = wall.px + o; for (int i = 0; i < 8; i += 2) rb += (q[i] & 0xff00ff) + (u[i] & 0xff00ff) * 4, g += (q[i] >> 8 & 255) + (u[i] >> 8 & 255) * 4; } int R = (rb >> 16) / 80, G = g / 80, B = (rb & 0xffff) / 80, l = (R * 77 + G * 150 + B * 29) >> 8; R = CLAMP(l + (R - l) * 3 / 2, 0, 255); G = CLAMP(l + (G - l) * 3 / 2, 0, 255); B = CLAMP(l + (B - l) * 3 / 2, 0, 255); a.px[y * w + x] = 0xff000000 | R << 16 | G << 8 | B; }
    surf_blur(&b, &a, 1); zoom(&ov.pane, &b, (rect){0, 0, p.w, p.h}, 256); free(a.px); free(b.px); fill(&ov.pane, (rect){0, 0, p.w, p.h}, look.light ? 0x24ffffff : SEE(look.bg, 0x34)); for (int y = 0; y < 90; y++) fill(&ov.pane, (rect){0, y, p.w, 1}, SEE(0xffffff, (look.light ? 0x50 : 0x1c) * (90 - y) / 90));
}
static void ov_free(void) { for (int i = 0; i < ov.n; i++) free(ov.t[i].pic.px); free(ov.pane.px); ov.pane.px = 0; ov.on = ov.leave = false; ov.n = 0; pop[P_OVER].al = 256; ov_all(); }
static bool ov_step(u64 now) {                                       // true while something moves
    if (!ov.on) return false; if (ov.redo) { ov.redo = false; ov.stale = true; if (!ov.leave) search_run(); } if (!ov.pane.px || (ov.stale && ov.rest && !ov.leave && now - ov.made > 700000000)) { ov_glass(); ov.made = now; ov_all(); }
    float k = moves ? CLAMP((s64)(now - ov.at) / 2.2e8f, 0.f, 1.f) : 1, f = moves ? CLAMP((s64)(now - ov.fat) / 1.6e8f, 0.f, 1.f) : 1, z = 1 - k; for (int i = 0; i < ov.n; i++) { struct tile *t = &ov.t[i]; if (t->on) t->cur = between(t->from, t->to, 1 - z * z * z); if (t->closing && now - t->closing > 2000000000ull) { t->closing = 0; t->asks = true; ov_all(); } }
    ov.fade = ov.f0 + ((ov.leave ? 0 : 1) - ov.f0) * f; pop[P_OVER].al = (int)(ov.fade * 256); if (!ov.rest) ov_all(); if (ov.leave && f >= 1) { ov_free(); return false; } if (k < 1 || f < 1) { ov.rest = false; return true; } ov.rest = true;
    static bool lit; bool l = moves && now - ov.hat < 140000000; if (l || lit) ov_mark(ov.sel); lit = l; if (l) return true;
    for (int i = 0; i < ov.n; i++) { struct tile *t = &ov.t[i]; bool fits = t->pic.w == t->to.w && t->pic.h == t->to.h; if (!t->on || !t->c->s.px || (fits && (!t->old || now - ov.made < 500000000))) continue; t->old = false; ov.made = now; free(t->pic.px); t->pic = surf_new(t->to.w, t->to.h); surf_scale(&t->pic, &t->c->s); damage(t->to); return true; } return false;      // one at a time, so that nothing waits
}
static int ov_wait(int ms) { if (ov.on && ov.stale) ms = MIN(ms, 200); for (int i = 0; i < ov.n && ov.on; i++) if (ov.t[i].closing || ov.t[i].old) return MIN(ms, 200); return ms; }
static int ov_at(int x, int y) {                                     // 100 + i: the x of tile i, 200 + i: an app
    for (int i = 0; i < ov.n; i++) if (ov.t[i].on && rect_has(ov_x(&ov.t[i]), x, y)) return 100 + i; for (int i = 0; i < ov.n; i++) { rect r = ov.t[i].cur; r.h += 38; if (ov.t[i].on && rect_has(r, x, y)) return i; } if (!*q) for (int i = 0; i < ov_apps(); i++) if (rect_has(ov_app(i), x, y)) return 200 + i; return -1; }
static void ov_motion(void) { static bool in; bool now = *q && rect_has(ov.list, mx, my); if (now || in) damage(ov.list); in = now; int h = now ? -1 : ov_at(mx, my); if (h == ov.hot) return; ov_mark(ov.hot); ov.hot = h; ov_mark(h); if (h >= 0 && h < 200) ov_pick(h % 100); }
static bool ov_press(int b) {                                        // false: the list of results takes it, or the taskbar
    if (ov.leave || (*q && rect_has(ov.list, mx, my))) return false; if (!rect_has(ovp(), mx, my)) { sopen_set(false); return !rect_has(panel(), mx, my); }
    int h = ov_at(mx, my); if (h >= 200) { char **a = apps[h - 200].argv; sopen_set(false); launch(a); } else if (h >= 100 || (h >= 0 && b == 2)) ov_close(&ov.t[h % 100]); else if (h >= 0 && !b) ov_go(ov.t[h].c); return true; }
static bool ov_key(int code, int ch) {                               // nothing is typed yet: the keys choose a window
    if (!ov.n) return ch == 10; int s = CLAMP(ov.sel, 0, ov.n - 1), to = s; if (ch == 10) { ov_go(ov.t[s].c); return true; } if (code == K_DEL) { ov_close(&ov.t[s]); return true; } int dx = (code == K_RIGHT) - (code == K_LEFT), dy = (code == K_DOWN) - (code == K_UP); if (code == K_TAB) to = (s + (mods & MOD_SHIFT ? ov.n - 1 : 1)) % ov.n; else if (!dx && !dy) return false;
    else if (dx) to = CLAMP(s + dx, 0, ov.n - 1); else { rect a = ov.t[s].to; int best = 1 << 30; for (int i = 0; i < ov.n; i++) { rect r = ov.t[i].to; int v = (r.y + r.h / 2 - a.y - a.h / 2) * dy, u = r.x + r.w / 2 - a.x - a.w / 2; if (u < 0) u = -u; if (v > 40 && v * 3 + u < best) { best = v * 3 + u; to = i; } } } ov_pick(to); return true; }
static void ov_tile(surf *s, struct tile *t, int i) {
    rect r = t->cur, l = ov_label(t); if (!rect_and(pad(rect_or(r, l)), s->clip).w) return; bool me = i == ov.sel && !*q; float k = moves ? CLAMP((s64)(now_ns() - ov.hat) / 1.3e8f, 0.f, 1.f) : 1; int a = (int)(255 * k), rad = MIN(RAD, MIN(r.w, r.h) / 2);
    card(s, t->pic.w == r.w && t->pic.h == r.h ? &t->pic : &t->c->s, r, 256, me); if (t->closing) round_rect(s, r, rad, SEE(look.bg, 0xa0)); if (me) halo(s, r, rad, 2, 3, 16, SEE(C_ACC, a));
    round_rect(s, l, 14, SEE(look.light ? 0xffffff : 0, 0x80)); if (me) round_rect(s, l, 14, SEE(C_ACC, a)); u32 c = me && a > 128 ? 0xffffffff : t->asks ? C_ACC : t->c->min ? SEE(C_TEXT, 0xa8) : C_TEXT; icon_draw(s, l.x + 9, l.y + 4, 20, t->c->icon[0] ? t->c->icon : "file"); surf z = surf_clip(*s, (rect){l.x + 35, l.y, l.w - 45, l.h}); text(&z, f_bold, 13, l.x + 35, l.y + 19, c, ov_name(t));
    rect b = ov_x(t); bool h = ov.hot == 100 + i; int cx = b.x + 15, cy = b.y + 15; u32 x = h ? 0xffffffff : C_TEXT; round_rect(s, (rect){b.x + 2, b.y + 2, 26, 26}, 13, h ? C_RED : C_CARD); round_frame(s, (rect){b.x + 2, b.y + 2, 26, 26}, 13, HI(0x40)); line(s, cx - 4, cy - 4, cx + 4, cy + 4, 1.6f, x); line(s, cx + 4, cy - 4, cx - 4, cy + 4, 1.6f, x);
}
static void ov_draw(surf *s, rect d) {
    rect p = ovp(), all = pad(p); if (!rect_and(all, d).w) return; veil(s, all, P_OVER); shadow(s, p, SH, 190); static u32 cs[4 * 16 * 16]; round_corners(s, p, 16, cs, false); blit(s, p.x, p.y, &ov.pane, (rect){0, 0, p.w, p.h}); round_corners(s, p, 16, cs, true); round_frame(s, p, 16, look.light ? 0xb0ffffff : 0x48ffffff); round_frame(s, (rect){p.x - 1, p.y - 1, p.w + 2, p.h + 2}, 17, 0x38000000);
    for (int i = 0; i < ov.n; i++) if (ov.t[i].on && i != ov.sel) ov_tile(s, &ov.t[i], i); if (ov.sel >= 0 && ov.sel < ov.n && ov.t[ov.sel].on) ov_tile(s, &ov.t[ov.sel], ov.sel);
    rect b = ov_field(); if (rect_and(b, d).w) { round_rect(s, b, 22, SEE(C_FIELD, sheer ? 0xd0 : 0xff)); round_frame(s, b, 22, *q ? C_ACC : HI(0x30)); icon_draw(s, b.x + 12, b.y + 9, 26, "search"); surf z = surf_clip(*s, (rect){b.x + 46, b.y, b.w - 64, b.h}); int tw = text_w(f_sans, 15, q, -1), off = MAX(tw - (b.w - 70), 0);
        if (*q) text(&z, f_sans, 15, b.x + 48 - off, b.y + 27, C_TEXT, q); else text(&z, f_sans, 15, b.x + 55, b.y + 27, C_DIM, T("Search windows, apps, files and settings")); fill(&z, (rect){b.x + 48 + tw - off + 1, b.y + 12, 1, 20}, C_TEXT); }
    if (*q) { if (!ov.leave) draw_search(s); unveil(s, P_OVER); return; } if (!ov.n) { const char *t = T("No open windows"); text(s, f_sans, 16, p.x + (p.w - text_w(f_sans, 16, t, -1)) / 2, p.y + p.h / 2 - 10, C_DIM, t); }
    { rect o = ov_app(0); round_rect(s, (rect){o.x - 8, o.y - 6, ov_apps() * 104 + 16, 102}, 16, SEE(look.light ? 0xffffff : 0, 0x68)); } for (int i = 0; i < ov_apps(); i++) { rect r = ov_app(i); if (!rect_and(r, d).w) continue; { rect o = {r.x + 4, r.y, r.w - 8, r.h - 8}; int a = ov.leave ? 0 : heat(o); if (a) { round_rect(s, o, 12, SEE(C_ACC, 0x40 * a >> 8)); gleam(s, o, 12, CLAMP(mx, o.x, o.x + o.w), CLAMP(my, o.y, o.y + o.h), 70, 0xffffff, a / 2); round_frame(s, o, 12, SEE(C_ACC, 0xa0 * a >> 8)); } } icon_any(s, r.x + 29, r.y + 12, 46, apps[i].icon); const char *t = T(apps[i].name); int tw = MIN(text_w(f_sans, 12, t, -1), r.w - 12); surf z = surf_clip(*s, (rect){r.x + 6, r.y, r.w - 12, r.h}); text(&z, f_sans, 12, r.x + (r.w - tw) / 2, r.y + 78, C_TEXT, t); } unveil(s, P_OVER);
}
// Pictures are put together shortly before the beam has left the screen and copied right behind it: nothing is torn, and what changes twice between two pictures is drawn once.
static rect out[120]; static int nout, fbfd = -1; static u64 cost = 2000000;
static void show(rect d) { for (int y = d.y; y < d.y + d.h; y++) { u32 *o = fb.px + (s64)y * fb.stride + d.x, *i = back.px + (s64)y * back.stride + d.x; if (bgr) memcpy(o, i, d.w * 4); else for (int x = 0; x < d.w; x++) o[x] = (i[x] & 0xff00ff00) | (i[x] >> 16 & 255) | (i[x] & 255) << 16; } }
static u64 beat(void) { u64 v[2]; return fx.on || ioctl(fbfd, 0x46f0, v) < 0 ? 0 : v[0]; }           // 0: no known screen, draw at once
static void compose(rect d) {
    surf s = surf_clip(back, d); bool so = sopen && !ov.on; if (!unseen && ov_hides(d)) goto above; cl *ord[64]; int n = 0; cl *act = active();
    for (cl *c = top; c && n < 64; c = c->below) if (c->mapped && (!c->min || c->an)) { ord[n++] = c; if (c->an) continue; rect i = rect_and(d, (rect){c->r.x, c->r.y, MIN(c->r.w, c->s.w), MIN(c->r.h, c->s.h)}); if (i.w == d.w && i.h == d.h && (c->smax || c->sfull || (d.y >= c->r.y + (c->bare ? RAD : 0) && d.y + d.h <= c->r.y + c->r.h - RAD) || (d.x >= c->r.x + RAD && d.x + d.w <= c->r.x + c->r.w - RAD))) goto covered; }   // nothing below is visible
    blit(&s, d.x, d.y, &wall, d);
    if (base) blit(&s, d.x, d.y, &base->s, rect_and(d, (rect){0, 0, base->s.w, base->s.h}));
covered:
    while (n--) if (ord[n]->an) anim_draw(&s, ord[n]->an, ord[n] == act); else draw_win(&s, ord[n], ord[n] == act, false); for (int i = 0; i < NELEM(ghosts); i++) if (ghosts[i]) anim_draw(&s, ghosts[i], true);
    rect p = panel();
    if (rect_and(p, d).w) {
        if (look.bar == 2) for (int i = 0; i < 2; i++) { glassy(&s, dock(i), 14, look.tray); } else { glassy(&s, p, 0, look.tray); if (look.bar == 3) for (int i = 0; i < 18; i++) fill(&s, (rect){0, p.y + 1 + i, W, 1}, SEE(0xffffff, 60 - i * 3)); fill(&s, (rect){0, p.y, W, 1}, look.bar == 3 ? 0x90ffffff : look.light && look.bar ? 0x18000000 : 0x24ffffff); }
        rect b = logo(); int a = heat(b); if (look.bar == 3) { rect o = {b.x, b.y - 2, 40, 40}; halo(&s, o, 20, 0, 0, 12, SEE(0x8cd8ff, menu ? 255 : 60 + a * 3 / 4)); round_rect(&s, o, 20, 0xff12406e); gleam(&s, o, 16, o.x + 20, o.y + 40, 34, 0x4cc4ff, 200 + a / 5); round_rect(&s, (rect){o.x + 5, o.y + 2, 30, 18}, 9, SEE(0xffffff, 0x38 + a / 5)); round_frame(&s, o, 20, 0xb0ffffff); } else { if (menu) round_rect(&s, b, 9, BHI(0x44)); else if (!look.bar) round_rect(&s, b, 9, BHI(0x1c)); lamp(&s, b, 9, a); } round_rect(&s, (rect){b.x + 10, b.y + 8, 20, 20}, 6, C_ACC); round_rect(&s, (rect){b.x + 15, b.y + 13, 10, 10}, 4, 0xffffffff); fill(&s, (rect){b.x + 21, b.y + 15, 9, 6}, C_ACC);
        b = sbox(); round_rect(&s, b, 18, so ? C_FIELD : BHI(0x1c)); if (!so) lamp(&s, b, 16, heat(b)); if (so) round_frame(&s, b, 18, C_ACC); { u32 k = look.dim; if (!so) look.dim = look.bdim; icon_draw(&s, b.x + 10, b.y + 6, 24, "search"); look.dim = k; } surf qs = surf_clip(s, (rect){b.x + 38, b.y, b.w - 50, b.h}); int tw = text_w(f_sans, 14, q, -1), off = MAX(tw - (b.w - 56), 0);
        if (so && *q) text(&qs, f_sans, 14, b.x + 40 - off, b.y + 23, C_TEXT, q); else text(&qs, f_sans, 14, b.x + 40, b.y + 23, so ? C_DIM : look.bdim, T(look.bar ? "Search" : "Search anything")); if (so) fill(&s, (rect){b.x + 40 + tw - off + 1, b.y + 9, 1, 18}, C_TEXT);
        cl *t[32]; int k = tasks(t); for (int i = 0; i < k; i++) { rect r; task_layout(i, &r); surf z = surf_clip(s, r); bool on = t[i] == act; if (look.bar == 3) { rect o = {r.x, r.y - 3, r.w, r.h + 6}; r = o; z = surf_clip(s, r); round_rect(&z, r, 4, SEE(0xffffff, on ? 0x58 : 0x1c)); round_rect(&z, (rect){r.x + 1, r.y + 1, r.w - 2, r.h / 2 - 2}, 3, SEE(0xffffff, on ? 0x40 : 0x18)); lamp(&z, r, 4, heat(r)); round_frame(&z, r, 4, on ? 0xb0ffffff : 0x50ffffff); round_frame(&z, (rect){r.x - 1, r.y - 1, r.w + 2, r.h + 2}, 5, 0x50000000); } else { if (on) round_rect(&z, r, 9, BHI(0x2c)); lamp(&z, r, 9, heat(r)); } if (look.bar != 3) round_rect(&z, (rect){r.x + r.w / 2 - (on ? 14 : 4), r.y + r.h - 3, on ? 28 : 8, 3}, 1, on ? C_ACC : look.bdim); { int iz = look.bar == 3 ? 30 : look.bar ? 24 : 22; icon_draw(&z, look.bar ? r.x + (r.w - iz) / 2 : r.x + 8, look.bar == 3 ? r.y + (r.h - iz) / 2 : look.bar ? r.y + 5 : r.y + 7, iz, t[i]->icon[0] ? t[i]->icon : "file"); } if (look.bar) continue; z = surf_clip(z, (rect){r.x, r.y, r.w - 8, r.h}); text(&z, f_sans, 13, r.x + 37, r.y + 23, t[i]->min ? look.bdim : look.btext, t[i]->title); }
        u64 now = wall_s() + tz(), dn = now / 86400 + 719468; u32 e = dn / 146097, y = dn - e * 146097, yy = (y - y / 1460 + y / 36524 - y / 146096) / 365, doy = y - (365 * yy + yy / 4 - yy / 100), mp = (5 * doy + 2) / 153, dd = doy - (153 * mp + 2) / 5 + 1, mm = mp < 10 ? mp + 3 : mp - 9; char tm[32]; snprintf(tm, sizeof tm, "%02lu:%02lu", now / 3600 % 24, now / 60 % 60); text(&s, f_bold, 14, W - 16 - text_w(f_bold, 14, tm, -1), p.y + 21, look.btext, tm); snprintf(tm, sizeof tm, "%02u/%02u/%u", dd, mm, yy + e * 400 + (mm <= 2)); text(&s, f_sans, 12, W - 16 - text_w(f_sans, 12, tm, -1), p.y + 38, look.bdim, tm);
        if (lamps()) { rect r = batr(); if (bopen) round_rect(&s, r, 7, BHI(0x20)); lamp(&s, r, 7, heat(r)); if (bat >= 0) battery(&s, r.x + 6, r.y + 7, look.btext, look.tray | 0xff000000); else sun(&s, r.x + 7, r.y + 7, look.btext); }
        if (vol >= 0) { rect r = volr(); if (vopen) round_rect(&s, r, 7, BHI(0x20)); lamp(&s, r, 7, heat(r)); speaker(&s, r.x + 7, r.y + 7, look.btext); }
        if (wlan >= 0) { rect r = wifir(); lamp(&s, r, 7, heat(r)); for (int i = 0; i < 4; i++) round_rect(&s, (rect){r.x + 6 + i * 6, r.y + 20 - i * 4, 4, 6 + i * 4}, 1, i < wlan && wlan < 5 ? look.btext : SEE(look.bdim, 0x70)); if (!wlan) line(&s, r.x + 6, r.y + 8, r.x + 28, r.y + 27, 2, C_RED); }
        rect v = langr(); bool viet = vi && !(act && act->plain); round_rect(&s, v, 7, viet ? C_ACC : BHI(0x20)); lamp(&s, v, 7, heat(v)); text(&s, f_bold, 12, v.x + 9, v.y + 18, viet ? 0xffffffff : look.btext, viet ? "VI" : "EN");
    }
    if (bopen && rect_and(pad(batp()), d).w) bat_draw(&s);
    if (vopen && rect_and(pad(volp()), d).w) { rect v = volp(), t = volt(); veil(&s, pad(v), P_VOL); shadow(&s, v, SH, 130); glassy(&s, v, 10, POP(0xe6)); speaker(&s, v.x + 18, v.y + 20, C_TEXT); int at = t.w * vol / 100; round_rect(&s, (rect){t.x, t.y + 18, t.w, 4}, 2, HI(0x40)); if (at) round_rect(&s, (rect){t.x, t.y + 18, at, 4}, 2, vmute ? C_DIM : C_ACC); round_rect(&s, (rect){t.x + at - 8, t.y + 12, 16, 16}, 8, vmute ? C_DIM : look.light ? C_ACC : 0xffffffff); char n[8]; snprintf(n, 8, "%d", vol); text(&s, f_bold, 14, v.x + v.w - 20 - text_w(f_bold, 14, n, -1), v.y + 35, C_TEXT, n); unveil(&s, P_VOL); }
    if (so && rect_and(pad(sr()), d).w) { veil(&s, pad(sr()), P_FIND); draw_search(&s); unveil(&s, P_FIND); }
    if (menu) { rect m = menur(); if (rect_and(pad(m), d).w) { veil(&s, pad(m), P_MENU); draw_rows(&s, m, napps + 3, 40, mname, micon); unveil(&s, P_MENU); } }
    if (ctx) { rect m = ctxr(); if (rect_and(pad(m), d).w) { veil(&s, pad(m), P_CTX); draw_rows(&s, m, nctx, 32, cname, 0); unveil(&s, P_CTX); } }
above:
    if (ov.on && !unseen) ov_draw(&s, d); if (sw.shown && rect_and(pad(swr(-1)), d).w) { veil(&s, pad(swr(-1)), P_TABS); sw_draw(&s); unveil(&s, P_TABS); } for (int i = 0; i < nnotes; i++) note_draw(&s, i);
    if (warn.pid && rect_and(pad(wr()), d).w) draw_warn(&s); if (bye.shown && rect_and(pad(byer()), d).w) bye_draw(&s);
    if (fx.on) return;                                               // the effect puts it on the screen
    if (still) return; draw_cursor(&s);
    if (nout < NELEM(out)) out[nout++] = d; else out[0] = rect_or(out[0], d);
}
// All glass, from the lowest to the topmost. Where a part of a piece has changed, the whole piece is drawn after everything else: blurred from a part alone it would not fit the rest.
static int glasses(rect *o) {
    cl *ord[64]; int n = 0, m = 0; for (cl *c = top; c && n < 64; c = c->below) if (c->mapped && !c->min) ord[n++] = c; while (n-- && m < 60) { cl *c = ord[n]; if (c->an || (c == active() ? look.title : look.title2) >> 24 == 255) continue; rect p[4]; int k = panes(c, p); for (int i = 0; i < k; i++) { bool hid = false; for (int j = 0; j < n && !hid; j++) hid = !ord[j]->an && within(p[i], ord[j]->r); if (!hid) o[m++] = p[i]; } }
    if (!covered() && look.tray >> 24 < 255) { if (look.bar == 2) { o[m++] = dock(0); o[m++] = dock(1); } else o[m++] = panel(); } if (!sheer) return m; if (vopen) o[m++] = volp(); if (bopen) o[m++] = batp(); if (sopen && !ov.on) o[m++] = sr(); if (menu) o[m++] = menur(); if (ctx) o[m++] = ctxr(); if (sw.shown) o[m++] = swr(-1); for (int i = 0; i < nnotes; i++) o[m++] = noter(i); if (warn.pid) o[m++] = wr(); if (bye.shown) o[m++] = byer(); return m;
}
// --- the plain middle of a window that the graphics chip can read goes from there to the screen by itself. The processor draws only what is left: the rim, and where something lies above. `back` is old
// there then; whoever wants to have it whole composes it anew. A chip that is late (a page may keep it busy) is not waited for: the processor draws meanwhile, and everything once more when the late picture
// has come. A chip that fails, or is late five times in a minute, is left alone until the next start.
static struct chip_rect gq[24]; static int ngq; static cl *gwin; static u64 gjob; static bool gbad, glate;
static void chip_fail(const char *why) { gbad = true; glate = false; ngq = 0; damage(screen()); dprintf(2, "desk: the graphics chip %s, goes on without it\n", why); }
static void chip_look(u64 ns) {                                      // is the last copy there?
    static u64 at[5]; static int n; if (!gjob) return; if (chip_wait(gjob, ns)) { gjob = 0; if (glate) damage(screen()); glate = false; return; } if (glate || gbad) return; glate = true; u64 t = now_ns(), first = at[n % 5]; at[n++ % 5] = t; if (first && t - first < 60000000000) chip_fail("is late too often"); }
static int cut(rect a, rect b, rect *o) { int n = 0; b = rect_and(a, b); if (!b.w || !b.h) { o[0] = a; return 1; } if (b.y > a.y) o[n++] = (rect){a.x, a.y, a.w, b.y - a.y}; if (b.y + b.h < a.y + a.h) o[n++] = (rect){a.x, b.y + b.h, a.w, a.y + a.h - b.y - b.h}; if (b.x > a.x) o[n++] = (rect){a.x, b.y, b.x - a.x, b.h}; if (b.x + b.w < a.x + a.w) o[n++] = (rect){b.x + b.w, b.y, a.x + a.w - b.x - b.w, b.h}; return n; }      // what of a lies outside b
static int above(cl *c, rect *o) {                                    // everything that may lie over this window
    int n = 0; o[n++] = curs(); for (cl *w = top; w && w != c && n < 40; w = w->below) if (w->mapped && (!w->min || w->an)) o[n++] = w->an ? rect_or(outer(w), reach(w->an)) : outer(w); for (int i = 0; i < NELEM(ghosts); i++) if (ghosts[i]) o[n++] = reach(ghosts[i]); if (!covered()) o[n++] = panel();
    if (vopen) o[n++] = pad(volp()); if (bopen) o[n++] = pad(batp()); if (sopen) o[n++] = pad(sr()); if (menu) o[n++] = pad(menur()); if (ctx) o[n++] = pad(ctxr()); if (sw.shown) o[n++] = pad(swr(-1)); for (int i = 0; i < nnotes; i++) o[n++] = pad(noter(i)); if (warn.pid) o[n++] = pad(wr()); if (bye.shown) o[n++] = pad(byer()); return n; }
static void part(rect d) {
    cl *c = top; if (gbad || glate || !bgr || still || fx.on || ov.on || sw.on || bye.step || ngq) goto all; while (c && !(c->mapped && !c->min && rect_and(c->r, d).w && c->gem)) c = c->below; if (!c || c == base || c->an) goto all;
    { int e = c->smax || c->sfull ? 0 : 16; rect in = rect_and(d, (rect){c->r.x + e, c->r.y + e, MIN(c->r.w, c->s.w) - 2 * e, MIN(c->r.h, c->s.h) - 2 * e}); if (in.w <= 0 || in.h <= 0 || in.w * in.h < 100000) goto all;
        rect mine[24] = {in}, rest[64], o[64]; int nm = 1, nr = 0, no = above(c, o); if (!within(d, in)) nr = cut(d, in, rest); for (int k = 0; k < no; k++) for (int i = 0; i < nm; i++) { rect a = mine[i], x = rect_and(a, o[k]), t[4]; if (!x.w || !x.h) continue; if (nr == NELEM(rest) || nm > NELEM(mine) - 4) goto all; rest[nr++] = x; int n = cut(a, x, t); mine[i--] = mine[--nm]; memcpy(mine + nm, t, n * sizeof *t); nm += n; if (n) { /* the new pieces are looked at again, they no longer touch o[k] */ } }
        int area = 0, lines = 0; for (int i = 0; i < nm; i++) { area += mine[i].w * mine[i].h; lines += mine[i].h; } if (area < 100000 || lines > 2000) goto all; /* the chip copies line by line */ for (int i = 0; i < nm; i++) gq[ngq++] = (struct chip_rect){mine[i].x - c->r.x, mine[i].y - c->r.y, mine[i].x, mine[i].y, mine[i].w, mine[i].h}; gwin = c; for (int i = 0; i < nr; i++) compose(rest[i]); return; }
all: compose(d); }
static void refit(void) {
    static rect all[100], g[90]; int n = ndmg, k = glasses(g); memcpy(all, dmg, sizeof dmg); for (int i = 0; i < k; i++) { rect r = rect_and(g[i], screen()); bool hit = false, whole = true; if (!r.w || ov_hides(r)) continue; for (int j = 0; j < n; j++) if (rect_and(all[j], r).w) { hit = true; whole &= within(r, all[j]); } if (hit && !whole && n < NELEM(all)) all[n++] = r; } for (int i = 0; i < n; i++) part(all[i]); ndmg = 0; }
static u64 paint(void) {                                             // returns how long to wait before it is time, 0 when done
    if (!ndmg) return 0; u64 t = now_ns(), at = beat(); if (at) { u64 lead = MIN(cost + cost / 4 + 500000, 12000000); if (at > t + lead) return at - t - lead; }
    refit(); u64 e = now_ns(); cost = MAX(e - t, cost - cost / 16); if (at > e) { u64 w[2] = {0, at - e}; SC(35, w, 0, 0, 0, 0, 0); } chip_look(glate ? 0 : 50000000); if (gjob && ngq) { ngq = 0; damage(screen()); } if (ngq) { gjob = chip_copy(gwin->gem, gwin->s.stride * 4, 0, 0, 0, fbfd, gq, ngq); ngq = 0; if (!gjob) { char why[40]; snprintf(why, 40, "does not copy (error %ld)", (long)-chip_err); chip_fail(why); } }      // its last picture comes first, so that two hands do not draw in the same place
    for (int i = 0; i < nout; i++) show(out[i]); nout = 0; return 0;
}
static void sends(cl *c, const msg *m, int n) { if (c) { struct iovec v = {(void *)m, n * sizeof *m}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } h = {0, 0, &v, 1, 0, 0, 0}; SC(46, c->fd, &h, 0x4040, 0, 0, 0); } } static void send(cl *c, msg m) { sends(c, &m, 1); }   // several at once arrive at once: nobody sees a word half changed. Never block on a stuck client, never die with one that is gone
static void importance(cl *c, int nice) { if (!c) return; u32 cr[3] = {0}, l = 12; SC(55, c->fd, 1, 17, cr, &l, 0); if (cr[0] > 1) SC(141, 0, cr[0], nice, 0, 0, 0); }   // the window in front gets the processor before the others
static void to_desk(void) { cl *o = active(); if (!base || ondesk) return; ondesk = true; if (o && o != base) { send(o, (msg){.type = M_FOCUS}); importance(o, 0); damage(outer(o)); } send(base, (msg){.type = M_FOCUS, .a = 1}); damage(panel()); }
static void raise(cl *c) {
    cl *o = active(); if (o == c && !c->min) return; if (ov.on) sopen_set(false); ondesk = false; bool hid = c->min;
    for (cl **p = &top; *p; p = &(*p)->below) if (*p == c) { *p = c->below; break; }
    c->below = top; top = c; c->min = false; if (hid) { c->an = anim_new(c, c->born ? A_UNMIN : A_OPEN, true); c->born = true; } if (o) { send(o, (msg){.type = M_FOCUS}); importance(o, 0); if (o != base) damage(outer(o)); } importance(c, -5); send(c, (msg){.type = M_FOCUS, .a = 1}); damage(outer(c)); damage(panel());
}
// A new size waits until the program has drawn it: frame and content change in the same picture, and a slow program is asked for the next size when it is done with the last one.
static void apply(cl *c, rect r) {
    bool f = c->sfull != c->full, go = !f && !drag && !c->edge && !c->min && c->mapped && (c->smax != c->max || r.w - c->r.w > 60 || c->r.w - r.w > 60 || r.h - c->r.h > 60 || c->r.h - r.h > 60); rect was = frame(c); damage(outer(c)); c->r = r; c->smax = c->max; c->sfull = c->full; damage(outer(c));
    if (go) { struct anim *a = anim_new(c, A_SIZE, c == active()); if (a) { if (a->from.w == a->to.w && a->from.h == a->to.h) a->from = a->cur = was; c->an = a; } } else if (c->an && c->an->kind == A_SIZE) { damage(reach(c->an)); anim_free(c->an); c->an = 0; } if (f) damage(screen()); }
static void ask(cl *c) { if (c->asked) return; c->asked = true; c->askat = now_ns(); c->askw = c->want.w; c->askh = c->want.h; send(c, (msg){.type = M_RESIZE, .a = c->want.w, .b = c->want.h, .c = c->max}); }
static void pull(cl *c, rect r, int edge) {                          // edge: which sides move, as for the pointer
    c->edge = edge; if (!c->wait && ((r.w == c->r.w && r.h == c->r.h) || (r.w == c->s.w && r.h == c->s.h))) { bool m = c->smax != c->max; apply(c, r); if (m) send(c, (msg){.type = M_RESIZE, .a = r.w, .b = r.h, .c = c->max}); return; } c->want = r; c->wait = true; ask(c);
}
static void place(cl *c, rect r) { pull(c, r, 0); }
static void settle(cl *c) {                                          // the program has drawn a picture of another size
    int w = c->s.w, h = c->s.h; if (!c->wait) { if (!c->max && !c->full && (w != c->r.w || h != c->r.h)) apply(c, (rect){c->r.x, c->r.y, w, h}); return; } c->asked = false;
    rect r = c->want; if (w == r.w && h == r.h) { c->wait = false; apply(c, r); return; } bool more = r.w != c->askw || r.h != c->askh; if (!more) c->wait = false;      // otherwise this is as near as the program goes
    if (c->edge) { if (c->edge & 1) r.x += r.w - w; if (c->edge & 4) r.y += r.h - h; } if (!c->max && !c->full) r.w = w, r.h = h; if (c->edge || !more) apply(c, r); if (more) ask(c);
}
static int late(int ms) { u64 t = now_ns(); for (cl *c = top; c; c = c->below) if (c->asked) { if (t - c->askat > 500000000) { c->wait = c->asked = false; apply(c, c->want); if (c->want.w != c->askw || c->want.h != c->askh) send(c, (msg){.type = M_RESIZE, .a = c->want.w, .b = c->want.h, .c = c->max}); } else ms = MIN(ms, 100); } return ms; }      // a program that does not answer does not hold its window
static void fullscreen(cl *c, bool on) { if (c->full == on) return; if (on) c->before = c->r; c->full = on; place(c, on ? (rect){0, 0, W, H} : c->before); }
static void maximize(cl *c) { if (c->full) return; if (c->max) { c->max = false; place(c, c->old); } else { c->old = c->r; c->max = true; place(c, (rect){0, th(c), W, H - PANEL_H - th(c)}); } }
static void minimize(cl *c) { damage(outer(c)); damage(panel()); struct anim *a = anim_new(c, A_MIN, true); c->min = true; c->an = a; cl *n = active(); send(c, (msg){.type = M_FOCUS}); importance(c, 0); if (n) { importance(n, -5); send(n, (msg){.type = M_FOCUS, .a = 1}); if (n != base) damage(outer(n)); } }
static void chip_rest(void) { for (cl *c = top; c; c = c->below) if (c->gem || c->ngem) return; if (chip_fd >= 0) { close(chip_fd); chip_fd = -1; } gjob = 0; }      // nobody needs the chip: it may rest
static void drop(cl *c) { if (glide.c == c) glide.c = 0; if (glide.last == c) glide.last = 0; sw_gone(c); ov_gone(c); if (c->mapped && !c->min && c != base) ghost(anim_new(c, A_CLOSE, c == active())); else if (c->an) { damage(reach(c->an)); anim_free(c->an); } if (c == base) { base = 0; ondesk = false; baseat = now_ns() + 500000000; damage(screen()); } if (ctxc == c) { ctxc = 0; ctx = false; } damage(outer(c)); damage(panel()); for (cl **p = &top; *p; p = &(*p)->below) if (*p == c) { *p = c->below; break; } if (c->map) munmap(c->map, c->maplen); if (c->nmap) munmap(c->nmap, c->nlen); if (gwin == c) ngq = 0; chip_drop(c->gem); chip_drop(c->ngem); chip_rest(); close(c->fd); if (drag == c) drag = 0; if (grab == c) grab = 0; free(c); cl *n = active(); if (n) { importance(n, -5); send(n, (msg){.type = M_FOCUS, .a = 1}); if (n != base) damage(outer(n)); } }
static void set_glass(void) { surf a = surf_new(W / 6, H / 6), b = surf_new(W / 6, H / 6); surf_scale(&a, &wall); surf_blur(&b, &a, 5); surf_scale(&glass, &b); free(a.px); free(b.px); damage(screen()); }
static void set_wall(const char *p) {
    surf i; if (*p && *p != ':' && image_load(p, &i)) { surf_scale(&wall, &i); free(i.px); set_glass(); return; }
    static const u32 g[4][3] = {{0x16233f, 0x3b5fa8, 0xd98a6a}, {0x0f2a2a, 0x2a7f72, 0xc9d98a}, {0x20143a, 0x6b3fa0, 0xf08fb0}, {0x14161b, 0x2a2f3a, 0x4a5262}}; int k = *p == ':' ? (p[1] - '0') & 3 : 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {       // soft diagonal gradient with ordered dither, so no banding
        float t = (float)x / W * .45f + (float)y / H * .55f, a = t < .6f ? t / .6f : 1, b = t < .6f ? 0 : (t - .6f) / .4f; u32 c = 0xff; int dz = ((x ^ y) * 0x55 & 15) - 8 + ((x & 1) * 8 ^ (y & 1) * 4); float n = dz / 24.f;
        for (int q = 16; q >= 0; q -= 8) { float v0 = g[k][0] >> q & 255, v1 = g[k][1] >> q & 255, v2 = g[k][2] >> q & 255, v = v0 + (v1 - v0) * a; v += (v2 - v) * b * b; c = c << 8 | (u32)CLAMP(v + n + .5f, 0, 255); } wall.px[(s64)y * W + x] = c;
    }
    set_glass();
}
// A screenshot: the picture as it is now, menus included, goes to `shot`, which covers the screen with it.
static void close_menus(void); static void capture(void) {
    static u64 last; if (fx.on || bye.step || now_ns() - last < 700000000) return; for (cl *c = top; c; c = c->below) if (c->startfull) return; if (ov.leave) ov_free(); last = now_ns(); u64 n = (u64)W * H * 4; int f = open("/run/shot", O_RDWR | O_CREAT | O_TRUNC, 0600); if (f < 0) return; if (ftruncate(f, n) >= 0) { still = true; compose(screen()); still = false; damage(screen());
        u32 *p = mmap(0, n, 3, 1, f, 0); if ((s64)p > 0 || (s64)p < -4096) { memcpy(p, back.px, n); munmap(p, n); static char w[12], h[12]; snprintf(w, 12, "%d", W); snprintf(h, 12, "%d", H); char *a[] = {"shot", "/run/shot", w, h, 0}; launch(a); } } close(f); close_menus(); sopen_set(false); bat_open(false); vol_open(false); sw_end(false);
}
// Switching off or restarting: windows are asked to close, which lets them save; what does not close is shown to the user. Then the curtain falls, every program gets a
// second to finish, and the kernel saves the files and stops the drive, Wi-Fi and sound before the power goes.
static rect byer(void) { return (rect){(W - 460) / 2, H / 2 - 110, 460, 190}; } static rect byeb(int i) { rect r = byer(); return (rect){r.x + 20 + i * 214, r.y + r.h - 54, 206, 36}; }
static void power(int k) {
    sw_end(false); sopen_set(false); if (k == 0) { fill(&fb, (rect){0, 0, W, H}, 0xff000000); SC(169, 0xfee1dead, 672274793, 0xd000fce2, 0, 0, 0); struct input e[64]; while (read(inp, e, sizeof e) > 0) {} mods = btn = 0; damage(screen()); return; }
    if (bye.step) return; bye.k = k; bye.step = 1; bye.shown = false; bye.t = now_ns(); for (cl *c = top; c; c = c->below) if (c->mapped) send(c, (msg){.type = M_CLOSE});
}
static void bye_press(void) { for (int i = 0; i < 2; i++) if (rect_has(byeb(i), mx, my)) { damage(screen()); bye.shown = false; bye.step = i ? 0 : 2; } }
static void bye_draw(surf *s) { rect r = byer(); shadow(s, r, SH, 190); glassy(s, r, 14, POP(0xe4)); text(s, f_bold, 16, r.x + 24, r.y + 36, C_TEXT, T("Some programs are still open")); char m[300] = ""; int n = 0; for (cl *c = top; c; c = c->below) if (c->mapped && n++ < 3) { if (*m) strlcat(m, ",  ", sizeof m); strlcat(m, c->title, sizeof m); } if (n > 3) strlcat(m, "...", sizeof m); surf t = surf_clip(*s, (rect){r.x, r.y, r.w - 24, r.h}); text(&t, f_sans, 14, r.x + 24, r.y + 66, C_TEXT, m); text(s, f_sans, 13, r.x + 24, r.y + 92, C_DIM, T("They may be waiting for you to save something.")); for (int i = 0; i < 2; i++) { rect b = byeb(i); bool h = rect_has(b, mx, my); round_rect(s, b, 8, i ? HI(h ? 0x40 : 0x24) : h ? 0xffef6a62 : C_RED); const char *l = T(i ? "Go back" : bye.k == 1 ? "Restart anyway" : "Shut down anyway"); text(s, f_bold, 14, b.x + (b.w - text_w(f_bold, 14, l, -1)) / 2, b.y + 23, i ? C_TEXT : 0xffffffff, l); } }
static int curtain(void) {                                           // one frame of the yin and yang; returns how long to wait for the next one, -1 when nothing moves
    static u64 t0, last; u64 now = now_ns(); if (!fx.on) return -1; static bool turns; if (!last) { if (!fx_ang) fx_table(W, H); u32 a = 0; turns = fx.on == 1 && !ioctl(fbfd, 0x46f1, &a); if (turns) fx.spin = a / 10430.378f; t0 = last = now = now_ns(); } if (now - last < 15000000) return 15 - (now - last) / 1000000; float t = (now - t0) / 1e9f, dt = MIN((now - last) / 1e9f, .1f); last = now;
    if (fx.on == 1) { fx.mask = ease((t - .75f) / .75f); fx.disc = (turns ? 1 : ease(t / .35f)) * (1 + .4f * ease((t - .8f) / .5f)) * (1 - ease((t - .95f) / .4f)); fx.spin += dt * (3 + 7 * ease(t)); if (t > 1.5f) { fx.on = 0; last = 0; damage(screen()); return 0; } }
    if (fx.on == 2) { fx.mask = 1 - ease(t / .8f); fx.disc = ease((t - .2f) / .5f); fx.spin += dt * (9 - 4 * ease(t / 1.2f)); } if (fx.on == 3) { static u64 e; if (!e) e = now; float q = (now - e) / 1e9f; fx.disc = 1 - ease(q / .4f); fx.spin += dt * 12; if (q > .45f) fx.on = 4; }
    fx_frame(&fb, &back, !bgr); if (fx.on == 2 && t > .7f && fx.say) { surf f = fb; text(&f, f_sans, 15, (W - text_w(f_sans, 15, fx.say, -1)) / 2, H / 2 + (int)(MIN(W, H) * .24f), 0xffb8bfcc, fx.say); } return 1;
}
static void close_menus(void);
static void bye_step(void) {
    u64 now = now_ns(); bool any = false; for (cl *c = top; c; c = c->below) any |= c->mapped; if (bye.step == 1) { if (!any) bye.step = 2; else if (!bye.shown && now - bye.t > 2500000000) { bye.shown = true; damage(screen()); } }
    if (bye.step == 2) { bye.step = 3; bye.t = now; close_menus(); damage(screen()); fx.on = 2; fx.say = T(bye.k == 1 ? "Restarting" : "Shutting down"); } if (bye.step == 3 && now - bye.t > 900000000) { bye.step = 4; bye.t = now; baseat = ~0ull; kill(-1, SIGTERM); }
    if (bye.step == 4 && (now - bye.t > 1500000000 || (now - bye.t > 100000000 && kill(-1, 0) < 0))) { bye.step = 5; SC(162, 0, 0, 0, 0, 0, 0); fx.on = 3; } if (bye.step == 5 && fx.on == 4) { fill(&fb, (rect){0, 0, W, H}, 0xff000000); SC(169, 0xfee1dead, 672274793, bye.k == 1 ? 0x1234567 : 0x4321fedc, 0, 0, 0); }
}
static void look_changed(void) { look_load(); damage(screen()); for (cl *c = top; c; c = c->below) send(c, (msg){.type = M_LOOK}); }
static void close_menus(void) { if (menu) { rect m = menur(); damage(pad(m)); } if (ctx) { rect m = ctxr(); damage(pad(m)); } menu = ctx = false; damage(panel()); }
static void open_menu(void) { load_apps(); bool o = menu; close_menus(); menu = !o; if (menu) pop_up(P_MENU); rect m = menur(); damage(pad(m)); }
static int edges(cl *c, int x, int y) { if (c->max || c->full) return 0; rect f = frame(c), g = {f.x - 7, f.y - 7, f.w + 14, f.h + 14}; if (!rect_has(g, x, y) || (rect_has((rect){f.x + 3, f.y + 3, f.w - 6, f.h - 6}, x, y))) return 0; bool side = x < f.x + 3 || x >= f.x + f.w - 3, ends = y < f.y + 3 || y >= f.y + f.h - 3; return (x < f.x + (ends ? 16 : 3) ? 1 : 0) | (x >= f.x + f.w - (ends ? 16 : 3) ? 2 : 0) | (y < f.y + (side ? 16 : 3) ? 4 : 0) | (y >= f.y + f.h - (side ? 16 : 3) ? 8 : 0); }
static cl *at(int, int, int *); static void look_edge(void) {                                        // the pointer shows what it would pull
    int e = 0; if (drag) e = dragmode; else if (!btn && !sw.on && !ov.on && !bye.shown && !(warn.pid && rect_has(wr(), mx, my)) && !(sopen && rect_has(sr(), mx, my)) && !(menu && rect_has(menur(), mx, my)) && !(ctx && rect_has(ctxr(), mx, my)) && !(bopen && rect_has(batp(), mx, my)) && !(vopen && rect_has(volp(), mx, my)) && !rect_has(panel(), mx, my)) { cl *c = at(mx, my, &e); if (c && !e && my >= c->r.y) e = c->look; } else if (grab) e = grab->look; if (e != shape) { shape = e; damage(curs()); }
}
static cl *at(int x, int y, int *e) { *e = 0; for (cl *c = top; c; c = c->below) { if (!c->mapped || c->min) continue; if ((*e = edges(c, x, y)) || rect_has(frame(c), x, y)) return c; } return 0; }
static void ctx_open(cl *c) { close_menus(); ctxc = c; nctx = 3; ctxi[0] = !c ? "Task Manager" : c->min || c->max ? "Restore" : "Maximize"; ctxi[1] = c ? "Minimize" : "Settings"; ctxi[2] = c ? "Close" : "Terminal"; ctx = true; ctxx = mx; ctxy = my; pop_up(P_CTX); damage(pad(ctxr())); }
static bool alone; static int tapped; static u64 tapat, downat;      // alone: a modifier is down and nothing else was pressed
static void tap(int m) {                                             // pressed for itself: Win opens the overview, or Alt twice; either closes it
    u64 t = now_ns(); if (!alone || (m == MOD_ALT && t - downat > 400000000)) { tapped = 0; return; } if (ov.on && !ov.leave) { sopen_set(false); tapped = 0; return; }
    if (m == MOD_SUPER || (tapped && t - tapat < 400000000)) { tapped = 0; if (ov.on) ov_free(); ov_open(); return; } tapped = m; tapat = t; }
static bool pair;                                                    // Ctrl and Shift are down and nothing else was pressed: letting go switches Telex
static void viet_set(bool on) { vi = on; telex_break(false); damage(panel()); conf_set("telex", on ? "1" : "0"); }      // remembered for the next start
static void press(int b) {
    if (bye.shown) { bye_press(); return; } if (bye.step > 1) return;
    if (sw.on) { int i = sw_at(mx, my); if (i >= 0) sw_pick(i); sw_end(i >= 0); return; }
    bool dbl = now_ns() - lastclick < 400000000 && lx - mx < 5 && mx - lx < 5 && ly - my < 5 && my - ly < 5; lastclick = dbl ? 0 : now_ns(); lx = mx; ly = my;
    if (warn.pid && rect_has(wr(), mx, my)) { if (warn.closed) warn.pid = 0; else for (int i = 0; i < 2; i++) if (rect_has(wb(i), mx, my)) { kill(warn.pid, i ? SIGCONT : SIGKILL); warn.pid = 0; break; } damage(screen()); return; }
    for (int i = 0; i < nnotes; i++) if (rect_has(noter(i), mx, my)) { notes[i].gone = now_ns(); return; }
    if (ov.on && ov_press(b)) return;
    if (menu) { rect m = menur(); if (rect_has(m, mx, my)) { int i = (my - m.y - 4) / 40; close_menus(); if (i >= napps) { if (i < napps + 3) power(i - napps); } else if (i >= 0) launch(apps[i].argv); return; } }
    if (ctx) { rect m = ctxr(); if (rect_has(m, mx, my)) { int i = (my - m.y - 4) / 32; cl *c = ctxc; close_menus(); if (c) { if (i == 0) { if (c->min) raise(c); else { raise(c); maximize(c); } } if (i == 1 && !c->min) minimize(c); if (i == 2) send(c, (msg){.type = M_CLOSE}); } else if (i < 3) { char *a[] = {(char *[]){"tasks", "settings", "term"}[i], 0}; launch(a); } return; } }
    if (sopen) { rect m = sr(); if (rect_has(m, mx, my)) { int x = m.x + 14; if (my < m.y + 46) for (int i = 0; i < NELEM(chips); i++) { int w = text_w(f_sans, 13, T(chips[i]), -1) + 26; if (mx >= x && mx < x + w) { chip = i; search_run(); damage(pad(m)); } x += w + 8; } else if (my >= m.y + 50) sgo(stop_ + (my - m.y - 50) / 54, b == 1); return; } if (!rect_has(sbox(), mx, my)) { sopen_set(false); if (!rect_has(panel(), mx, my)) return; } }
    if (bopen) { rect t = batt(); if (rect_has(batp(), mx, my)) { if (light >= 0 && my < t.y + t.h) { bdrag = true; light_set(5 + (mx - t.x) * 95 / t.w); } else { bat_open(false); char *a[] = {"settings", "power", 0}; launch(a); } return; } bat_open(false); if (rect_has(batr(), mx, my)) return; }
    if (vopen) { rect t = volt(); if (rect_has(volp(), mx, my)) { vshow = 0; if (mx < t.x - 10) vol_set(vol, !vmute); else { vdrag = true; vol_set((mx - t.x) * 100 / t.w, false); } return; } vol_open(false); if (rect_has(volr(), mx, my)) return; }
    rect p = panel(); bool was = menu;
    if (rect_has(p, mx, my)) {
        if (b == 1) { cl *t[32], *w = 0; int k = tasks(t); for (int i = 0; i < k; i++) { rect r; task_layout(i, &r); if (rect_has(r, mx, my)) w = t[i]; } sopen_set(false); ctx_open(w); return; }
        if (rect_has(logo(), mx, my)) { sopen_set(false); open_menu(); return; } if (was) close_menus(); if (rect_has(sbox(), mx, my)) { sopen_set(!sopen); return; }
        if (lamps() && rect_has(batr(), mx, my)) { bat_look(); bat_open(true); return; }
        if (vol >= 0 && rect_has(volr(), mx, my)) { vshow = 0; vol_look(); vol_open(true); return; }
        if (wlan >= 0 && rect_has(wifir(), mx, my)) { char *a[] = {"settings", "wi-fi", 0}; launch(a); return; }
        if (rect_has(langr(), mx, my)) { viet_set(!vi); return; }
        cl *t[32]; int k = tasks(t); for (int i = 0; i < k; i++) { rect r; task_layout(i, &r); if (rect_has(r, mx, my)) { if (t[i] == active()) minimize(t[i]); else raise(t[i]); } } return;
    }
    if (menu || ctx) close_menus();
    int e; cl *c = at(mx, my, &e);
    if (!c) { if (base) { to_desk(); grab = base; } return; }
    raise(c);
    if (e && b == 0) { drag = c; dragmode = e; ox = mx; oy = my; dr0 = c->r; return; }
    if (my < c->r.y) { if (b == 1) ctx_open(c); if (b) return; int k = 3; for (int i = 0; i < 3; i++) if (rect_has(wbtn(c, i), mx, my)) k = i; if (k == 0) { send(c, (msg){.type = M_CLOSE}); return; } if (k == 1) { maximize(c); return; } if (k == 2) { minimize(c); return; } if (dbl) { maximize(c); return; } drag = c; dragmode = 0; ox = mx - c->r.x; oy = my - c->r.y; return; }
    grab = c;
}
static void motion(void) {
    if (bdrag && btn & 1) { rect t = batt(); light_set(5 + (mx - t.x) * 95 / t.w); return; } bdrag = false; if (vdrag && btn & 1) { rect t = volt(); vol_set((mx - t.x) * 100 / t.w, false); return; } vdrag = false;
    if (drag) {
        cl *c = drag; if (!dragmode) { if (c->max) { c->max = false; rect r = c->old; r.x = mx - r.w / 2; r.y = my + (c->bare ? -16 : 16); ox = mx - r.x; oy = my - r.y; place(c, r); } rect n = c->wait ? c->want : c->r; n.x = mx - ox; n.y = CLAMP(my - oy, th(c), H - PANEL_H - (c->bare ? 30 : 0)); place(c, n); }
        else { rect r = dr0; int dx = mx - ox, dy = my - oy, lw = MAX(c->minw, 200), lh = MAX(c->minh, 100); if (dragmode & 1) { dx = MIN(dx, r.w - lw); r.x += dx; r.w -= dx; } if (dragmode & 2) r.w = MAX(r.w + dx, lw); if (dragmode & 4) { dy = MIN(MAX(dy, th(c) - r.y), r.h - lh); r.y += dy; r.h -= dy; } if (dragmode & 8) r.h = MAX(r.h + dy, lh); pull(c, r, dragmode); } return;
    }
    if (sw.shown) { int i = sw_at(mx, my); if (i >= 0) sw_pick(i); return; } bool over = ov.on && !ov.leave; if (over) ov_motion();
    int e = 0; cl *c = grab ? grab : over || (sopen && rect_has(sr(), mx, my)) || rect_has(panel(), mx, my) ? 0 : at(mx, my, &e); if (c && (grab || (!e && my >= c->r.y))) send(c, (msg){.type = M_MOUSE, .s = {mods}, .a = mx - c->r.x, .b = my - c->r.y, .c = btn});
    pointed = c && c != base && !(menu && rect_has(menur(), mx, my)) && !(ctx && rect_has(ctxr(), mx, my)) && !(bopen && rect_has(batp(), mx, my)) && !(vopen && rect_has(volp(), mx, my)) ? c : 0;
    static bool onb; bool nb = (!c || c == base) && base && !over && !rect_has(panel(), mx, my) && !(sopen && rect_has(sr(), mx, my)) && !(menu && rect_has(menur(), mx, my)) && !(ctx && rect_has(ctxr(), mx, my)); if (grab == base) onb = base; else { if (nb || onb) send(base, (msg){.type = M_MOUSE, .s = {mods}, .a = nb ? mx : -1, .b = nb ? my : -1, .c = nb ? btn : 0}); onb = nb; }
    static rect hov; rect h = {0, 0, 0, 0}; if (menu && rect_has(menur(), mx, my)) h = menur(); else if (ctx && rect_has(ctxr(), mx, my)) h = ctxr(); else if (warn.pid && rect_has(wr(), mx, my)) h = wr(); else if (sopen && rect_has(sr(), mx, my)) h = sr(); else if (rect_has(panel(), mx, my)) h = panel(); else if (c && my < c->r.y) { rect f = frame(c); h = (rect){f.x, f.y, f.w, TITLE_H}; } damage(hov); damage(h); hov = h;
}
static void release(int b) { if (drag && !dragmode && !b) { cl *c = drag; int hw = W / 2, hh = H - PANEL_H - TITLE_H; if (my <= 2) maximize(c); else if (mx <= 2 || mx >= W - 3) { c->old = c->r; int e = rim(c); place(c, (rect){mx <= 2 ? e : hw + e, th(c), hw - 2 * e, hh + TITLE_H - th(c) - e + 1}); } } if (!b) drag = 0; }
static cl *wordin; static bool wordq;                                // where the current word is typed: the window, or the search
static void deliver(cl *a, msg k) { if (sopen) { if (k.d) skey(k.a, k.b, k.c); } else if (a) send(a, k); }
static bool num = true;                                              // Num Lock
static void lights(void) { struct input e = {.type = 17, .code = 0, .val = (num ? 1 : 0) | (caps ? 2 : 0)}; write(inp, &e, sizeof e); }
static void key(int code, int val) {
    static const char lo[] = "\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ", up[] = "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    int m = code == 42 || code == 54 ? MOD_SHIFT : code == 29 || code == 97 ? MOD_CTRL : code == 56 || code == 100 ? MOD_ALT : code == 125 || code == 126 ? MOD_SUPER : 0;
    if (m) { if (val == 1) { alone = !mods; downat = now_ns(); } else if (!val && (m == MOD_ALT || m == MOD_SUPER)) tap(m); if (val == 1) pair = (mods | m) == (MOD_CTRL | MOD_SHIFT); else if (!val) { if (pair) viet_set(!vi); pair = false; } if (val) mods |= m; else mods &= ~m; if (m == MOD_ALT && !val) sw_end(true); return; }
    if (val) pair = alone = false; if (val) tapped = 0; if (code == 224 || code == 225) { if (val) light_set(light + (code == 225 ? 5 : -5)); return; } if (code >= 113 && code <= 115) { if (val && vol >= 0) { vol_look(); if (code == 113) { if (val == 1) vol_set(vol, !vmute); } else vol_set(vol + (code == 115 ? 4 : -4), false); vshow = now_ns() + 1500000000; vol_open(true); } return; }
    if (val && mods & MOD_SUPER) { cl *a = active(); if (a == base || ov.on) a = 0; if (code == K_SPACE) viet_set(!vi); if (code == K_ENTER) launch(apps[1].argv); if (code == 18) launch(apps[0].argv); if (code == 31 && mods & MOD_SHIFT) { if (val == 1) capture(); } else if (code == 31) { close_menus(); sopen_set(!sopen); } if (a && code == K_UP && !a->max) maximize(a); if (a && code == K_DOWN) { if (a->max && !a->full) maximize(a); else minimize(a); } if (a && !a->full && (code == K_LEFT || code == K_RIGHT)) { a->max = false; int e = rim(a); place(a, (rect){code == K_LEFT ? e : W / 2 + e, th(a), W / 2 - 2 * e, H - PANEL_H - th(a) - e + 1}); } return; }
    if (code == 99) { if (val == 1) capture(); return; }            // Print Screen
    if (code == 58 || code == 69) { if (val == 1) { if (code == 58) caps = !caps; else num = !num; lights(); } return; }
    if (val == 1 && (mods & 3) == 3 && code == K_ESC) { char *a[] = {"tasks", 0}; launch(a); return; }   // Ctrl+Shift+Esc
    if (code == K_TAB && !val && sw.eaten) { sw.eaten = false; return; } if (val && mods & MOD_ALT && code == K_TAB) { sw.eaten = true; telex_break(false); if (!bye.step) sw_step(mods & MOD_SHIFT ? -1 : 1, val == 2); return; }
    if (sw.on) { if (val && (code == K_LEFT || code == K_RIGHT || code == K_UP || code == K_DOWN)) sw_step(code == K_LEFT || code == K_UP ? -1 : 1, val == 2); if (val == 1 && (code == K_ESC || code == K_ENTER)) sw_end(code == K_ENTER); return; }
    if (val && mods & MOD_ALT && code == K_F4) { if (ov.on) return; send(active(), (msg){.type = M_CLOSE}); return; }
    if (val && (menu || ctx) && code == K_ESC) { close_menus(); return; }
    int c = 0; if (code < (int)sizeof lo) { bool sh = mods & MOD_SHIFT; c = lo[code]; if (c >= 'a' && c <= 'z' ? sh != caps : sh) c = up[code]; } else if (code == 98) c = '/'; else if (code == K_KPENTER) c = '\n';
    if (code >= 71 && code <= 83 && code != 74 && code != 78) { static const u8 kp[] = {K_HOME, K_UP, K_PGUP, 0, K_LEFT, 0, K_RIGHT, 0, K_END, K_DOWN, K_PGDN, K_INS, K_DEL}; static const u8 dg[] = {8, 9, 10, 0, 5, 6, 7, 0, 2, 3, 4, 11, 52}; int i = code - 71; code = num ? dg[i] : kp[i]; c = num ? "789-456+1230."[i] : 0; } else if (code == 74) c = '-'; else if (code == 78) c = '+';
    if (menu && val && c > 32 && !(mods & (MOD_CTRL | MOD_ALT))) { close_menus(); sopen_set(true); }   // typing in the menu starts a search
    cl *a = active(); if (!a && !sopen) return;
    msg k = {.type = M_KEY, .a = code, .b = mods, .c = c, .d = val};
    if (!val) { deliver(a, k); return; }
    if (sopen) { if (!*q) { *typed = 0; typed_ok = true; } int l = strlen(typed); if (code == K_BS) typed_ok = false; else if (c >= 32 && c < 127 && l < 198 && !(mods & (MOD_CTRL | MOD_ALT))) { typed[l] = c; typed[l + 1] = 0; } }
    bool letter = (c | 32) >= 'a' && (c | 32) <= 'z' && !(mods & (MOD_CTRL | MOD_ALT));
    cl *top_ = active(); bool viet = vi && !(top_ && top_->plain && !sopen); if (wordin != a || wordq != sopen) { telex_break(false); wordin = a; wordq = sopen; }
    if (viet && letter) {
        u32 o[64]; int del, n = telex_key(c, &del, o), k = 0; if (!del && n == 1 && o[0] == (u32)c) { deliver(a, (msg){.type = M_KEY, .a = code, .b = mods, .c = c, .d = 1, .e = 1}); return; }
        msg m[140]; bool sel = del && a && a->runs && !sopen; if (sel) m[k++] = (msg){.type = M_KEY, .a = code, .b = mods, .c = c, .d = 1, .e = 1};      // a browser may have completed the word and selected the rest: the key itself replaces that, then it is taken back too
        for (int i = 0; i < del + sel; i++) m[k++] = (msg){.type = M_KEY, .a = K_BS, .c = 8, .d = 1, .e = 1}; for (int i = 0; i < n; i++) m[k++] = (msg){.type = M_KEY, .a = code, .b = mods, .c = o[i], .d = 1, .e = 1};
        if (sopen) for (int i = 0; i < k; i++) skey(m[i].a, m[i].b, m[i].c); else if (a) sends(a, m, k); return;
    }
    if (viet && code == K_BS && !(mods & (MOD_CTRL | MOD_ALT))) telex_back(); else telex_break(c >= 32 && !(mods & (MOD_CTRL | MOD_ALT)));
    deliver(a, k);
}
// Scrolling. A step of a wheel is 120; windows of programs get every small move of the fingers, and what the fingers were doing runs on for a moment when they are lifted.
static bool own_wheel(int v) {                                       // over things that the desktop draws itself
    if (light >= 0 && (rect_has(batr(), mx, my) || (bopen && rect_has(batp(), mx, my)))) { if (v) light_set(light + v * 5); return true; }
    if (vol >= 0 && (rect_has(volr(), mx, my) || (vopen && rect_has(volp(), mx, my)))) { if (v) vol_set(vol + v * 4, false); return true; }
    if (sopen && rect_has(sr(), mx, my)) { if (v) { stop_ = CLAMP(stop_ - v * 2, 0, MAX(nrs - srows(), 0)); damage(pad(sr())); } return true; } return ov.on; }
static void wheel(int v) { glide.c = 0; pair = alone = false; if (own_wheel(v)) return; int ed; cl *c = at(mx, my, &ed); if (c && my >= c->r.y) send(c, (msg){.type = M_MOUSE, .s = {mods}, .a = mx - c->r.x, .b = my - c->r.y, .c = btn, .d = v}); }
static void fingers(int right, int up) {
    static int rest; u64 now = now_ns(); pair = alone = false; if (own_wheel(0)) { rest += up; int n = rest / 120; rest -= n * 120; if (n) own_wheel(n); return; }
    int ed; cl *c = at(mx, my, &ed); if (!c || my < c->r.y) return; float dt = MAX(now - glide.at, 2000000) / 1e6f; if (c != glide.last || dt > 60) glide.v = 0; else glide.v += (up / dt - glide.v) * MIN(dt / 30, 1.f); glide.c = 0; glide.last = c; glide.at = now;
    send(c, (msg){.type = M_SCROLL, .s = {mods}, .a = mx - c->r.x, .b = my - c->r.y, .c = right, .d = up}); }
static void let_go(void) { cl *c = glide.last; if (!c) return; if (c->runs) send(c, (msg){.type = M_SCROLL, .s = {mods}, .a = mx - c->r.x, .b = my - c->r.y, .e = 1}); else if (now_ns() - glide.at < 50000000 && (glide.v > .6f || glide.v < -.6f)) { glide.c = c; glide.at = now_ns(); glide.rest = 0; } }
static void input(void) {
    struct input e[64]; s64 n = read(inp, e, sizeof e); rect old = curs(); bool moved = false, lifted = false; int up = 0, right = 0;
    for (int i = 0; i < n / (s64)sizeof *e; i++) {
        if (e[i].type == 2 && e[i].code < 2) { int v = e[i].val, a = v < 0 ? -v : v; if (a > 6) v += v / 2; if (e[i].code) my = CLAMP(my + v, 0, H - 1); else mx = CLAMP(mx + v, 0, W - 1); moved = true; }
        else if (e[i].type == 3 && e[i].code < 2) { if (e[i].code) my = CLAMP(e[i].val * H >> 15, 0, H - 1); else mx = CLAMP(e[i].val * W >> 15, 0, W - 1); moved = true; }
        else if (e[i].type == 2 && e[i].code == 8) wheel(e[i].val); else if (e[i].type == 2 && e[i].code == 11) up += e[i].val; else if (e[i].type == 2 && e[i].code == 12) right += e[i].val; else if (e[i].type == 2 && e[i].code == 13) lifted = true;
        else if (e[i].type == 1 && e[i].code >= 0x110 && e[i].code < 0x113) {
            if (moved) { motion(); moved = false; } pair = alone = false; int b = e[i].code - 0x110; if (e[i].val) btn |= 1 << b; else btn &= ~(1 << b); telex_break(false);
            glide.c = 0; if (e[i].val) { quick(); press(b); } cl *c = grab; if (c) send(c, (msg){.type = M_MOUSE, .s = {mods}, .a = mx - c->r.x, .b = my - c->r.y, .c = btn, .e = 1 << b}); if (!e[i].val) release(b); if (!btn) grab = 0;
        } else if (e[i].type == 1) { if (e[i].val == 1) { glide.c = 0; if (e[i].code == K_ENTER || e[i].code == K_KPENTER) quick(); } key(e[i].code, e[i].val); }
    }
    if (moved) motion(); look_edge(); if (up || right) fingers(right, up); if (lifted) let_go();
    rect c = curs(); if (c.x != old.x || c.y != old.y) { damage(old); damage(c); }
}
int powerask;
static bool client(cl *c) {
    msg m; char ctl[24]; struct iovec v = {(char *)&m + c->off, sizeof m - c->off}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } h = {0, 0, &v, 1, ctl, 24, 0}; memcpy(&m, c->part, c->off);
    s64 n = SC(47, c->fd, &h, 0x40000040, 0, 0, 0); if (n == -EAGAIN) return true; if (n <= 0) return false;
    int fd = h.cl >= 20 ? *(int *)(ctl + 16) : -1; if (n + c->off < (s64)sizeof m) { c->off += n; memcpy(c->part, &m, c->off); return true; } c->off = 0;
    if (m.type == M_WIN && fd >= 0) {
        struct stat s; u64 l = ((u64)MAX(m.a, 0) * MAX(m.b, 0) * 4 + 4095) & ~4095ull; if (m.a < 1 || m.b < 1 || m.a > 8192 || m.b > 8192 || fstat(fd, &s) < 0 || (u64)s.size < l) { close(fd); return false; }
        u32 *p = mmap(0, l, 1, 1, fd, 0), gem = m.d & 16 && m.c != 1 && !gbad ? chip_take(fd) : 0; close(fd); if ((s64)p < 0 && (s64)p > -4096) return false; surf ns = surf_wrap(p, m.a, m.b, m.a);
        if (m.c == 1 && (!base || base == c)) { if (c->map) munmap(c->map, c->maplen); c->map = p; c->maplen = l; c->s = ns; base = c; c->r = (rect){0, 0, W, H - PANEL_H}; importance(c, -5); if (active() == base) send(c, (msg){.type = M_FOCUS, .a = 1}); return true; }
        if (c->nmap) munmap(c->nmap, c->nlen); c->nmap = p; c->nlen = l; c->ns = ns; chip_drop(c->ngem); c->ngem = gem; c->minw = m.e & 0xffff; c->minh = (u32)m.e >> 16; if (!c->mapped) { quick(); c->bare = m.d & 1; c->runs = m.d & 8; c->startmax = m.d & 2; c->startfull = m.d & 4; m.s[63] = 0; strlcpy(c->title, m.s, 64); m.s[95] = 0; strlcpy(c->icon, m.s + 64, 32); }
    } else if (fd >= 0) close(fd);
    if (m.type == M_DAMAGE && c->nmap) {                             // drawn: now it is shown
        if (c->map) munmap(c->map, c->maplen); c->map = c->nmap; c->maplen = c->nlen; c->s = c->ns; c->nmap = 0; if (gwin == c) ngq = 0; chip_drop(c->gem); c->gem = c->ngem; c->ngem = 0; m.a = m.b = 0; m.c = c->s.w; m.d = c->s.h;
        if (c->mapped) settle(c); else { static int cas; cas = (cas + 1) % 8; c->mapped = true; int w = MIN(c->s.w, W - 4), hh = MIN(c->s.h, H - PANEL_H - TITLE_H - 4); c->r = (rect){MAX((W - w) / 2 - 80 + cas * 26, 2), MAX((H - PANEL_H - hh) / 2 - 40 + cas * 26, TITLE_H + 2), w, hh}; cl *o = top; c->min = true; (void)o; if (c->startfull) { c->before = c->r; c->r = screen(); c->full = c->sfull = true; } raise(c); if (c->startfull) damage(screen()); else if (c->startmax) maximize(c); else if (w != c->s.w || hh != c->s.h) { c->want = c->r; c->wait = true; ask(c); } }
    }
    if (m.type == M_DAMAGE && ov.on) for (int i = 0; i < ov.n; i++) if (ov.t[i].c == c) ov.t[i].old = true;
    if (m.type == M_DAMAGE && ((c->mapped && !c->min) || c == base)) { rect r = rect_and((rect){c->r.x + m.a, c->r.y + m.b, m.c, m.d}, c->r); if (!ov_hides(r)) damage(r); if (ov.on && rect_and(r, ovp()).w) ov.stale = true; }
    if (m.type == M_TITLE) { m.s[63] = 0; strlcpy(c->title, m.s, 64); damage((rect){c->r.x, c->r.y - TITLE_H, c->r.w, TITLE_H}); damage(panel()); }
    if (m.type == M_RAISE) { m.s[63] = 0; for (cl *w = top; w; w = w->below) if (w->mapped && *m.s && strstr(w->title, m.s)) { raise(w); break; } }
    if (m.type == M_DROP) { int x = c->r.x + m.a, y = c->r.y + m.b, ed; cl *t = rect_has(panel(), x, y) ? 0 : at(x, y, &ed); if (!t && y < H - PANEL_H) t = base; if (t) { send(t, (msg){.type = M_DROP, .a = x - t->r.x, .b = y - t->r.y, .c = t == c}); if (t != c) { if (t == base) to_desk(); else raise(t); } } }      // files let go: over which window?
    if (m.type == M_FULL && c->mapped && c != base) fullscreen(c, m.a);
    if (m.type == M_LOOK) look_changed(); if (m.type == M_NOTE) { m.s[63] = m.s[199] = m.s[231] = 0; note_add(m.s, m.s + 64, m.s + 200); }
    if (m.type == M_SHOT) capture(); if (m.type == M_SHAPE) { c->look = CLAMP(m.a, 0, 16); look_edge(); }
    if (m.type == M_MAX && c->mapped && c != base && c->max != !!m.a) maximize(c); if (m.type == M_MIN && c->mapped && c != base && !c->min) minimize(c);
    if (m.type == M_MOVE && c->mapped && grab == c && btn & 1 && !c->full) { drag = c; grab = 0; dragmode = m.a; ox = mx; oy = my; if (!m.a) { ox -= c->r.x; oy -= c->r.y; } dr0 = c->r; look_edge(); }      // its own title was pulled
    if (m.type == M_PLAIN) { c->plain = m.a; telex_break(false); damage(panel()); }
    if (m.type == M_POWER) { extern int powerask; powerask = m.a + 1; }
    if (m.type == M_WALLPAPER) { m.s[231] = 0; conf_set("wallpaper", m.s); set_wall(m.s); send(base, (msg){.type = M_FOCUS, .a = active() == base}); }
    return true;
}
static surf shared_wall(void) {                                       // the icon layer paints on the same picture, without a copy of its own
    u64 n = (u64)W * H * 4; int f = open("/run/wallpaper", O_RDWR | O_CREAT | O_TRUNC, 0600); if (f >= 0 && ftruncate(f, n) >= 0) { u32 *p = mmap(0, n, 3, 1, f, 0); close(f); if ((s64)p > 0 || (s64)p < -4096) return surf_wrap(p, W, H, W); } return surf_new(W, H);
}
int main(void) {
    u32 in[4]; int f = open("/dev/fb0", O_RDWR | O_CLOEXEC, 0); if (f < 0 || ioctl(f, 0x4600, in) < 0) { dprintf(2, "desk: no display\n"); sleep_ms(5000); return 1; }
    W = in[0]; H = in[1]; bgr = in[3]; u32 *p = mmap(0, (u64)in[2] * H * 4, 3, 1, f, 0); fb = surf_wrap(p, W, H, in[2]); fbfd = f; look_load(); back = surf_new(W, H); wall = shared_wall(); glass = surf_new(W, H); fonts_init(); mx = W / 2; my = H / 2;
    inp = open("/dev/input/event0", O_RDWR | O_NONBLOCK | O_CLOEXEC, 0); lights(); int nfd = open("/dev/notice", O_RDONLY | O_CLOEXEC, 0); unlink("/run/desk"); lsock = SC(41, 1, 1 | O_CLOEXEC | O_NONBLOCK, 0, 0, 0, 0); struct { u16 f; char p[32]; } a = {1, "/run/desk"}; SC(49, lsock, &a, 14, 0, 0, 0); SC(50, lsock, 8, 0, 0, 0, 0);
    mkdir("/root/Desktop", 0755); chdir("/root"); char wp[232]; conf_get("wallpaper", wp, sizeof wp); set_wall(wp); { char on[8]; conf_get("telex", on, 8); vi = *on == 0x31; conf_get("boost", on, 8); int pw = open("/dev/power", O_WRONLY | O_CLOEXEC, 0); if (pw >= 0) { write(pw, *on == '1' ? "boost 1" : "boost 0", 7); close(pw); } } { char *t = read_file("/root/.config/recent", 0); for (char *l = t; l && *l && nrecent < 16;) { char *e = strchr(l, '\n'); if (e) *e = 0; strlcpy(recent[nrecent++], l, 300); if (!e) break; l = e + 1; } free(t); } u64 min = 0, frames = now_ns();
    fx.on = 1; for (;;) {
        if (sw.on && !sw.shown && now_ns() >= sw.at) sw_show(); late(0); bool live = motion_step();
        bool had = ndmg; u64 hold = paint();
        if (had && !hold && frames) { dprintf(2, "desk: %dx%d, first frame after %lu ms\n", W, H, now_ns() / 1000000); frames = 0; }
        if (glate) chip_look(0); int fw = curtain(); if (bye.step) bye_step(); if (!base && now_ns() >= baseat) { baseat = now_ns() + 3000000000; char *a[] = {"files", "--desktop", 0}; launch(a); }
        struct pollfd pf[68] = {{inp, POLLIN, 0}, {lsock, POLLIN, 0}, {cpipe, POLLIN, 0}, {nfd, POLLIN, 0}}; cl *who[68]; int n = 4; for (cl *c = top; c && n < 68; c = c->below) { who[n] = c; pf[n++] = (struct pollfd){c->fd, POLLIN, 0}; }
        static u64 sat; static int tries; if (vol < 0 && tries < 10 && now_ns() >= sat) { sat = now_ns() + 1000000000; tries++; vol_look(); if (vol >= 0) { char b[8]; conf_get("volume", b, 8); if (*b) vol_set(strtol(b, 0, 10), false); } } if (vopen && vshow && now_ns() > vshow) vol_open(false);
        static u64 bat_at; if (now_ns() >= bat_at) { bat_look(); bat_first(); bat_at = now_ns() + (bat < 0 && now_ns() < 20000000000 ? 1000000000 : bopen ? 1500000000 : 4000000000); }
        static u64 wat; static struct wifi wn; if (wlan != -2 && now_ns() >= wat) { wifi_look(&wn); int o = wlan; wlan = !wn.there ? -2 : !strcmp(wn.state, "connected") ? 1 : !strcmp(wn.state, "connecting") ? 5 : 0; if (wlan == 1) for (int i = 0; i < wn.n; i++) if (!strcmp(wn.net[i].name, wn.name)) wlan = wifi_bars(wn.net[i].dbm); if (o != wlan) damage(panel()); bool in = wlan > 0 && wlan < 5; static bool was; static char net[33]; if (in && !was) { char b[100]; snprintf(b, 100, T("Connected to %s"), wn.name); note_add("Wi-Fi", b, "wifi"); strlcpy(net, wn.name, 33); } if (!in && was && wlan != 5) { char b[100]; snprintf(b, 100, T("The connection to %s is gone"), net); note_add("Wi-Fi", b, "wifi"); } if (wlan != 5) was = in; wat = now_ns() + (wlan > 0 && wlan < 5 ? 5000000000 : 1500000000); }
        u64 s = wall_s(), nn = now_ns(); int most = ndmg && !hold ? 0 : glate ? 20 : fw >= 0 ? fw : live ? beat() ? 0 : 12 : nnotes ? 250 : bye.step ? 50 : !base ? 500 : vopen && vshow ? 200 : vol < 0 && tries < 10 ? 1000 : wlan >= 0 ? 1500 : lamps() ? 4000 : 60050; if (hold && fw < 0) { u64 ts[2] = {0, hold}; SC(271, pf, n, ts, 0, 8, 0); } else poll(pf, n, quick_wait(ov_wait(late(sw_wait(fw >= 0 || live || nnotes || ndmg || bye.step ? most : warn.until ? 500 : cat_ ? cat_ > nn ? (cat_ - nn) / 1000000 + 1 : 0 : MIN((int)(60 - s % 60) * 1000 + 50, most)))))); if (cat_ && now_ns() >= cat_) content_start(); if (pf[2].revents && cpipe == pf[2].fd && cpipe >= 0) content_read(); while (waitpid(-1, 0, 1) > 0) {}
        if (wall_s() / 60 != min) { min = wall_s() / 60; damage(panel()); }
        if (pf[0].revents) input();
        if (pf[1].revents) { int c = SC(288, lsock, 0, 0, O_CLOEXEC | O_NONBLOCK, 0, 0); if (c >= 0) { cl *k = calloc(1, sizeof *k), **q = &top; k->fd = c; while (*q) q = &(*q)->below; *q = k; } }
        if (pf[3].revents) warn_read(nfd); if (warn.until && now_ns() > warn.until) { warn.until = 0; if (warn.closed) { warn.pid = 0; damage(screen()); } }
        for (int i = 4; i < n; i++) if (pf[i].revents) { bool ok = true; for (int k = 0; k < 8 && ok; k++) { ok = client(who[i]); struct pollfd z = {who[i]->fd, POLLIN, 0}; if (!ok || poll(&z, 1, 0) <= 0) break; } if (!ok) drop(who[i]); }
        if (powerask) { int k = powerask - 1; powerask = 0; power(k); }
    }
}
