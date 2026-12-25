// The desktop: compositor, window manager, panel, launcher menu and desktop icons.
#include "../lib/gui.h"
#define TITLE_H 32
#define PANEL_H 42
int telex_word(const char *raw, int n, u32 *out);
typedef struct cl { int fd; u32 *map; u64 maplen; surf s; rect r; char title[64]; bool mapped, min, max; rect old; struct cl *below; int off; char part[sizeof(msg)]; } cl;   // r is the content area
static cl *top; static surf fb, back, wall; static int W, H, mx, my, btn, mods; static bool bgr, vi, menu, ctx, caps; static rect dmg[16]; static int ndmg; static int lsock, inp; static cl *drag, *grab; static int dragmode, ox, oy; static rect dr0; static int ctxx, ctxy; static u64 lastclick; static int lx, ly;
static struct { const char *name, *icon; char *argv[3]; } apps[] = {{"Files", "folder", {"files", 0}}, {"Terminal", "term", {"term", 0}}, {"Text Editor", "edit", {"edit", 0}}, {"Browser", "globe", {"browser", 0}}, {"Settings", "gear", {"settings", 0}}};
static struct { char name[128]; const char *icon; } ic[64]; static int nic, icsel = -1;
static rect screen(void) { return (rect){0, 0, W, H}; }
static void damage(rect r) {
    r = rect_and(r, screen()); if (!r.w) return;
    for (int i = 0; i < ndmg; i++) { rect u = rect_or(dmg[i], r); if ((s64)u.w * u.h <= (s64)dmg[i].w * dmg[i].h + (s64)r.w * r.h + 4096) { dmg[i] = u; return; } }
    if (ndmg == 16) { for (int i = 1; i < 16; i++) dmg[0] = rect_or(dmg[0], dmg[i]); ndmg = 1; }
    dmg[ndmg++] = r;
}
static rect frame(cl *c) { return (rect){c->r.x - 1, c->r.y - TITLE_H, c->r.w + 2, c->r.h + TITLE_H + 1}; }
static rect outer(cl *c) { rect f = frame(c); return (rect){f.x - 14, f.y - 14, f.w + 28, f.h + 28}; }
static rect curs(void) { return (rect){mx - 1, my - 1, 15, 22}; }
static rect panel(void) { return (rect){0, H - PANEL_H, W, PANEL_H}; }
static rect menur(void) { return (rect){8, H - PANEL_H - 8 - (NELEM(apps) + 3) * 40 - 8, 250, (NELEM(apps) + 3) * 40 + 8}; }
static const char *ctxi[] = {"Open Terminal", "New Folder", "Change Wallpaper", "Settings"};
static rect ctxr(void) { return (rect){MIN(ctxx, W - 200), MIN(ctxy, H - PANEL_H - 140), 196, 8 + 4 * 32}; }
static void task_layout(int i, rect *r) { int n = 0; for (cl *c = top; c; c = c->below) n += c->mapped; int w = n ? MIN(190, (W - 330) / n) : 0; *r = (rect){104 + i * w, H - PANEL_H + 5, w - 6, PANEL_H - 10}; }
static int by_fd(const void *a, const void *b) { return (*(cl **)a)->fd - (*(cl **)b)->fd; }
static int tasks(cl **o) { int n = 0; for (cl *c = top; c; c = c->below) if (c->mapped && n < 32) o[n++] = c; sort(o, n, 8, by_fd); return n; }
static rect icr(int i) { int per = MAX((H - PANEL_H - 20) / 100, 1); return (rect){14 + i / per * 104, 14 + i % per * 100, 96, 92}; }
static cl *active(void) { for (cl *c = top; c; c = c->below) if (c->mapped && !c->min) return c; return 0; }
static void draw_cursor(surf *s) {
    static const char *m[] = {"X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X", "X.........X", "X......XXXXX", "X...X..X", "X..XX..X", "X.X  X..X", "XX   X..X", "X     X..X", "      X..X", "       XX"};
    for (int y = 0; y < NELEM(m); y++) for (int x = 0; m[y][x]; x++) if (m[y][x] != ' ') fill(s, (rect){mx + x, my + y, 1, 1}, m[y][x] == 'X' ? 0xff101216 : 0xffffffff);
}
static void draw_win(surf *s, cl *c, bool act) {
    rect f = frame(c); if (!rect_and(outer(c), s->clip).w) return;
    if (!c->max) shadow(s, f, 14, act ? 120 : 70);
    fill(s, (rect){f.x, f.y, f.w, TITLE_H}, act ? 0xff2b303a : 0xff22262e); round_frame(s, f, 0, act ? 0xff4a5366 : C_LINE);
    text_n(&(surf){s->px, s->w, s->h, s->stride, rect_and(s->clip, (rect){f.x, f.y, f.w - 120, TITLE_H})}, f_bold, 14, f.x + 12, f.y + 21, act ? C_TEXT : C_DIM, c->title, strlen(c->title));
    for (int i = 0; i < 3; i++) { rect b = {f.x + f.w - 38 * (i + 1), f.y + 1, 38, TITLE_H - 1}; bool h = !drag && rect_has(b, mx, my); if (h) fill(s, b, i ? C_HOVER : C_RED); int cx = b.x + 19, cy = b.y + 15; u32 k = act || h ? C_TEXT : C_DIM; if (i == 0) { line(s, cx - 4, cy - 4, cx + 5, cy + 5, 1.4f, k); line(s, cx + 5, cy - 4, cx - 4, cy + 5, 1.4f, k); } else if (i == 1) round_frame(s, (rect){cx - 5, cy - 5, 10, 10}, 1, k); else fill(s, (rect){cx - 5, cy + 1, 10, 1}, k); }
    blit(s, c->r.x, c->r.y, &c->s, (rect){0, 0, c->r.w, c->r.h});
    if (c->s.w < c->r.w) fill(s, (rect){c->r.x + c->s.w, c->r.y, c->r.w - c->s.w, c->r.h}, C_BG);
    if (c->s.h < c->r.h) fill(s, (rect){c->r.x, c->r.y + c->s.h, c->r.w, c->r.h - c->s.h}, C_BG);
}
static void draw_rows(surf *s, rect m, int n, int rh, const char *(*name)(int), const char *(*icon)(int)) { shadow(s, m, 14, 130); round_rect(s, m, 10, C_PANEL); round_frame(s, m, 10, C_LINE); for (int i = 0; i < n; i++) { rect r = {m.x + 6, m.y + 4 + i * rh, m.w - 12, rh}; if (rect_has(r, mx, my)) round_rect(s, r, 6, C_HOVER); const char *ic = icon ? icon(i) : 0; if (ic) icon_draw(s, r.x + 8, r.y + (rh - 24) / 2, 24, ic); text(s, f_sans, 14, r.x + (ic ? 44 : 12), r.y + rh / 2 + 5, C_TEXT, name(i)); } }
static const char *mname(int i) { return i < NELEM(apps) ? apps[i].name : (const char *[]){"Sleep", "Restart", "Shut Down"}[i - NELEM(apps)]; }
static const char *micon(int i) { return i < NELEM(apps) ? apps[i].icon : "power"; } static const char *cname(int i) { return ctxi[i]; }
static void compose(rect d) {
    surf s = surf_clip(back, d); cl *ord[64]; int n = 0; cl *act = active();
    for (cl *c = top; c && n < 64; c = c->below) if (c->mapped && !c->min) { ord[n++] = c; rect i = rect_and(d, (rect){c->r.x, c->r.y, MIN(c->r.w, c->s.w), MIN(c->r.h, c->s.h)}); if (i.w == d.w && i.h == d.h) goto covered; }   // nothing below is visible
    blit(&s, d.x, d.y, &wall, d);
    for (int i = 0; i < nic; i++) { rect r = icr(i); if (!rect_and(r, d).w) continue; if (i == icsel) round_rect(&s, r, 8, 0x604c8dff); icon_draw(&s, r.x + 24, r.y + 8, 48, ic[i].icon); int l = strlen(ic[i].name); while (l && text_w(f_sans, 13, ic[i].name, l) > r.w) do l--; while (l && (ic[i].name[l] & 0xc0) == 0x80); int w = text_w(f_sans, 13, ic[i].name, l); text_n(&s, f_sans, 13, r.x + (r.w - w) / 2 + 1, r.y + 77, 0xa0000000, ic[i].name, l); text_n(&s, f_sans, 13, r.x + (r.w - w) / 2, r.y + 76, 0xffffffff, ic[i].name, l); }
covered:
    while (n--) draw_win(&s, ord[n], ord[n] == act);
    rect p = panel();
    if (rect_and(p, d).w) {
        fill(&s, p, 0xff1a1d23); fill(&s, (rect){0, p.y, W, 1}, C_LINE);
        rect b = {8, p.y + 5, 88, PANEL_H - 10}; round_rect(&s, b, 7, menu ? C_ACC : rect_has(b, mx, my) ? C_HOVER : C_CARD); text(&s, f_bold, 14, b.x + 16, b.y + 21, 0xffffffff, "CongOS");
        cl *t[32]; int k = tasks(t); for (int i = 0; i < k; i++) { rect r; task_layout(i, &r); surf q = surf_clip(s, r); round_rect(&q, r, 7, t[i] == act ? C_HOVER : rect_has(r, mx, my) ? C_CARD : 0xff20242b); if (t[i] == act) fill(&q, (rect){r.x + 10, r.y + r.h - 2, r.w - 20, 2}, C_ACC); q = surf_clip(q, (rect){r.x, r.y, r.w - 10, r.h}); text(&q, f_sans, 13, r.x + 12, r.y + 20, t[i]->min ? C_DIM : C_TEXT, t[i]->title); }
        u64 z = wall_s() + 7 * 3600; char tm[32]; snprintf(tm, sizeof tm, "%02lu:%02lu", z / 3600 % 24, z / 60 % 60); text(&s, f_bold, 15, W - 58, p.y + 26, C_TEXT, tm);
        rect v = {W - 106, p.y + 9, 36, PANEL_H - 18}; round_rect(&s, v, 5, vi ? C_ACC : C_CARD); text(&s, f_bold, 13, v.x + 9, v.y + 17, 0xffffffff, vi ? "VI" : "EN");
    }
    if (menu) { rect m = menur(); if (rect_and((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}, d).w) draw_rows(&s, m, NELEM(apps) + 3, 40, mname, micon); }
    if (ctx) { rect m = ctxr(); if (rect_and((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}, d).w) draw_rows(&s, m, 4, 32, cname, 0); }
    draw_cursor(&s);
    for (int y = d.y; y < d.y + d.h; y++) { u32 *o = fb.px + (s64)y * fb.stride + d.x, *i = back.px + (s64)y * back.stride + d.x; if (bgr) memcpy(o, i, d.w * 4); else for (int x = 0; x < d.w; x++) o[x] = (i[x] & 0xff00ff00) | (i[x] >> 16 & 255) | (i[x] & 255) << 16; }
}
static void send(cl *c, msg m) { if (c) { struct iovec v = {&m, sizeof m}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } h = {0, 0, &v, 1, 0, 0, 0}; SC(46, c->fd, &h, 0x40, 0, 0, 0); } }   // never block on a stuck client
static void raise(cl *c) {
    cl *o = active(); if (o == c && !c->min) return;
    for (cl **p = &top; *p; p = &(*p)->below) if (*p == c) { *p = c->below; break; }
    c->below = top; top = c; c->min = false; if (o) { send(o, (msg){.type = M_FOCUS}); damage(outer(o)); } send(c, (msg){.type = M_FOCUS, .a = 1}); damage(outer(c)); damage(panel());
}
static void place(cl *c, rect r) { damage(outer(c)); bool rs = r.w != c->r.w || r.h != c->r.h; c->r = r; damage(outer(c)); if (rs) send(c, (msg){.type = M_RESIZE, .a = r.w, .b = r.h}); }
static void maximize(cl *c) { if (c->max) { c->max = false; place(c, c->old); } else { c->old = c->r; damage(outer(c)); c->max = true; place(c, (rect){0, TITLE_H, W, H - PANEL_H - TITLE_H}); } }
static void minimize(cl *c) { damage(outer(c)); damage(panel()); c->min = true; cl *n = active(); send(c, (msg){.type = M_FOCUS}); if (n) { send(n, (msg){.type = M_FOCUS, .a = 1}); damage(outer(n)); } }
static void drop(cl *c) { damage(outer(c)); damage(panel()); for (cl **p = &top; *p; p = &(*p)->below) if (*p == c) { *p = c->below; break; } if (c->map) munmap(c->map, c->maplen); close(c->fd); if (drag == c) drag = 0; if (grab == c) grab = 0; free(c); cl *n = active(); if (n) { send(n, (msg){.type = M_FOCUS, .a = 1}); damage(outer(n)); } }
static void set_wall(const char *p) {
    surf i; if (*p && *p != ':' && image_load(p, &i)) { surf_scale(&wall, &i); free(i.px); damage(screen()); return; }
    static const u32 g[4][3] = {{0x16233f, 0x3b5fa8, 0xd98a6a}, {0x0f2a2a, 0x2a7f72, 0xc9d98a}, {0x20143a, 0x6b3fa0, 0xf08fb0}, {0x14161b, 0x2a2f3a, 0x4a5262}}; int k = *p == ':' ? (p[1] - '0') & 3 : 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {       // soft diagonal gradient with ordered dither, so no banding
        float t = (float)x / W * .45f + (float)y / H * .55f, a = t < .6f ? t / .6f : 1, b = t < .6f ? 0 : (t - .6f) / .4f; u32 c = 0xff; int dz = ((x ^ y) * 0x55 & 15) - 8 + ((x & 1) * 8 ^ (y & 1) * 4); float n = dz / 24.f;
        for (int q = 16; q >= 0; q -= 8) { float v0 = g[k][0] >> q & 255, v1 = g[k][1] >> q & 255, v2 = g[k][2] >> q & 255, v = v0 + (v1 - v0) * a; v += (v2 - v) * b * b; c = c << 8 | (u32)CLAMP(v + n + .5f, 0, 255); } wall.px[(s64)y * W + x] = c;
    }
    damage(screen());
}
static void scan_icons(void) {
    nic = 0; strlcpy(ic[nic].name, "Home", 128); ic[nic++].icon = "home"; int f = open("/root/Desktop", O_RDONLY | O_DIRECTORY, 0); char b[4096]; s64 n;
    if (f >= 0) { while ((n = getdents(f, b, sizeof b)) > 0) for (s64 o = 0; o < n;) { struct dirent *e = (void *)(b + o); o += e->reclen; if (e->name[0] == '.' || nic == 64) continue; char p[300]; snprintf(p, sizeof p, "/root/Desktop/%s", e->name); struct stat s; if (stat(p, &s) < 0) continue; strlcpy(ic[nic].name, e->name, 128); ic[nic++].icon = file_icon(e->name, s.mode); } close(f); }
}
static void power(int k) { SC(162, 0, 0, 0, 0, 0, 0); SC(169, 0xfee1dead, 672274793, k == 0 ? 0xd000fce2 : k == 1 ? 0x1234567 : 0x4321fedc, 0, 0, 0); }
static void open_icon(int i) { if (!i) { char *a[] = {"files", "/root", 0}; launch(a); return; } char p[300]; snprintf(p, sizeof p, "/root/Desktop/%s", ic[i].name); open_path(p); }
static void close_menus(void) { if (menu) { rect m = menur(); damage((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}); } if (ctx) { rect m = ctxr(); damage((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}); } menu = ctx = false; damage(panel()); }
static void open_menu(void) { bool o = menu; close_menus(); menu = !o; rect m = menur(); damage((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}); }
static int edges(cl *c, int x, int y) { if (c->max) return 0; rect f = frame(c), g = {f.x - 5, f.y - 5, f.w + 10, f.h + 10}; if (!rect_has(g, x, y) || (rect_has((rect){f.x + 3, f.y + 3, f.w - 6, f.h - 6}, x, y))) return 0; return (x < f.x + 12 ? 1 : 0) | (x >= f.x + f.w - 12 ? 2 : 0) | (y < f.y + 4 ? 4 : 0) | (y >= f.y + f.h - 12 ? 8 : 0); }
static cl *at(int x, int y, int *e) { for (cl *c = top; c; c = c->below) { if (!c->mapped || c->min) continue; if ((*e = edges(c, x, y)) || rect_has(frame(c), x, y)) return c; } return 0; }
static void press(int b) {
    bool dbl = now_ns() - lastclick < 400000000 && lx - mx < 5 && mx - lx < 5 && ly - my < 5 && my - ly < 5; lastclick = dbl ? 0 : now_ns(); lx = mx; ly = my;
    if (menu) { rect m = menur(); if (rect_has(m, mx, my)) { int i = (my - m.y - 4) / 40; close_menus(); if (i >= NELEM(apps)) { if (i < NELEM(apps) + 3) power(i - NELEM(apps)); } else if (i >= 0) launch(apps[i].argv); return; } }
    if (ctx) { rect m = ctxr(); if (rect_has(m, mx, my)) { int i = (my - m.y - 4) / 32; close_menus(); if (i == 0) launch(apps[1].argv); if (i == 1) { char p[80]; mkdir("/root/Desktop", 0755); int k = 1; do snprintf(p, sizeof p, k > 1 ? "/root/Desktop/New Folder %d" : "/root/Desktop/New Folder", k); while (mkdir(p, 0755) == -EEXIST && k++ < 99); scan_icons(); damage(screen()); } if (i == 2 || i == 3) { char *a[] = {"settings", i == 2 ? "wallpaper" : 0, 0}; launch(a); } return; } }
    rect p = panel(); bool was = menu; 
    if (rect_has(p, mx, my)) {
        if (mx < 104) { open_menu(); return; } if (was) close_menus();
        if (rect_has((rect){W - 106, p.y, 36, PANEL_H}, mx, my)) { vi = !vi; damage(p); return; }
        cl *t[32]; int k = tasks(t); for (int i = 0; i < k; i++) { rect r; task_layout(i, &r); if (rect_has(r, mx, my)) { if (t[i] == active()) minimize(t[i]); else raise(t[i]); } } return;
    }
    if (menu || ctx) close_menus();
    int e; cl *c = at(mx, my, &e);
    if (!c) { int o = icsel; icsel = -1; for (int i = 0; i < nic; i++) if (rect_has(icr(i), mx, my)) icsel = i; if (o >= 0) damage(icr(o)); if (icsel >= 0) { damage(icr(icsel)); if (dbl && b == 0) open_icon(icsel); } else if (b == 1) { ctx = true; ctxx = mx; ctxy = my; rect m = ctxr(); damage((rect){m.x - 14, m.y - 14, m.w + 28, m.h + 28}); } return; }
    raise(c); rect f = frame(c);
    if (e && b == 0) { drag = c; dragmode = e; ox = mx; oy = my; dr0 = c->r; return; }
    if (my < c->r.y) { if (b) return; int k = (f.x + f.w - 1 - mx) / 38; if (k == 0) { send(c, (msg){.type = M_CLOSE}); return; } if (k == 1) { maximize(c); return; } if (k == 2) { minimize(c); return; } if (dbl) { maximize(c); return; } drag = c; dragmode = 0; ox = mx - c->r.x; oy = my - c->r.y; return; }
    grab = c;
}
static void motion(void) {
    if (drag) {
        cl *c = drag; if (!dragmode) { if (c->max) { c->max = false; rect r = c->old; r.x = mx - r.w / 2; r.y = my + 16; ox = mx - r.x; oy = my - r.y; place(c, r); } place(c, (rect){mx - ox, CLAMP(my - oy, TITLE_H, H - PANEL_H), c->r.w, c->r.h}); }
        else { rect r = dr0; int dx = mx - ox, dy = my - oy; if (dragmode & 1) { dx = MIN(dx, r.w - 200); r.x += dx; r.w -= dx; } if (dragmode & 2) r.w = MAX(r.w + dx, 200); if (dragmode & 4) { dy = MIN(dy, r.h - 100); r.y += dy; r.h -= dy; } if (dragmode & 8) r.h = MAX(r.h + dy, 100); place(c, r); } return;
    }
    int e = 0; cl *c = grab ? grab : at(mx, my, &e); if (c && (grab || (!e && my >= c->r.y))) send(c, (msg){.type = M_MOUSE, .a = mx - c->r.x, .b = my - c->r.y, .c = btn});
    static rect hov; rect h = {0, 0, 0, 0}; if (menu && rect_has(menur(), mx, my)) h = menur(); else if (ctx && rect_has(ctxr(), mx, my)) h = ctxr(); else if (rect_has(panel(), mx, my)) h = panel(); else if (c && my < c->r.y) { rect f = frame(c); h = (rect){f.x + f.w - 116, f.y, 116, TITLE_H}; } damage(hov); damage(h); hov = h;
}
static void release(int b) { if (drag && !dragmode && !b) { cl *c = drag; int hw = W / 2, hh = H - PANEL_H - TITLE_H; if (my <= 2) maximize(c); else if (mx <= 2 || mx >= W - 3) { c->old = c->r; place(c, (rect){mx <= 2 ? 1 : hw + 1, TITLE_H, hw - 2, hh}); } } if (!b) drag = 0; }
static char raw[40]; static int nraw; static u32 shown[40]; static int nshown;
static void key(int code, int val) {
    static const char lo[] = "\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ", up[] = "\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 "; static bool super_used;
    int m = code == 42 || code == 54 ? MOD_SHIFT : code == 29 || code == 97 ? MOD_CTRL : code == 56 || code == 100 ? MOD_ALT : code == 125 || code == 126 ? MOD_SUPER : 0;
    if (m) { if (val) mods |= m; else mods &= ~m; if (m == MOD_SUPER) { if (val == 1) super_used = false; else if (!val && !super_used) open_menu(); } return; }
    if (val && mods & MOD_SUPER) { super_used = true; cl *a = active(); if (code == K_SPACE) { vi = !vi; nraw = nshown = 0; damage(panel()); } if (code == K_ENTER) launch(apps[1].argv); if (code == 18) launch(apps[0].argv); if (a && code == K_UP && !a->max) maximize(a); if (a && code == K_DOWN) { if (a->max) maximize(a); else minimize(a); } if (a && (code == K_LEFT || code == K_RIGHT)) { if (a->max) { a->max = false; a->r = a->old; } place(a, (rect){code == K_LEFT ? 1 : W / 2 + 1, TITLE_H, W / 2 - 2, H - PANEL_H - TITLE_H}); damage(screen()); } return; }
    if (code == 58) { if (val == 1) caps = !caps; return; }
    if (val && mods & MOD_ALT && code == K_TAB) { cl *l = 0; for (cl *c = top; c; c = c->below) if (c->mapped) l = c; if (l && l != active()) raise(l); return; }
    if (val && mods & MOD_ALT && code == K_F4) { send(active(), (msg){.type = M_CLOSE}); return; }
    if (val && (menu || ctx) && code == K_ESC) { close_menus(); return; }
    int c = 0; if (code < (int)sizeof lo) { bool sh = mods & MOD_SHIFT; c = lo[code]; if (c >= 'a' && c <= 'z' ? sh != caps : sh) c = up[code]; } else if (code == 98) c = '/'; else if (code == K_KPENTER) c = '\n';
    if (code >= 71 && code <= 83 && code != 74 && code != 78) { static const u8 kp[] = {K_HOME, K_UP, K_PGUP, 0, K_LEFT, 0, K_RIGHT, 0, K_END, K_DOWN, K_PGDN, K_INS, K_DEL}; code = kp[code - 71]; c = 0; } else if (code == 74) c = '-'; else if (code == 78) c = '+';
    cl *a = active(); if (!a) return;
    msg k = {.type = M_KEY, .a = code, .b = mods, .c = c, .d = val};
    if (!val) { send(a, k); return; }
    bool letter = (c | 32) >= 'a' && (c | 32) <= 'z' && !(mods & (MOD_CTRL | MOD_ALT));
    if (vi && letter) {
        if (nraw > 30) nraw = nshown = 0;
        raw[nraw++] = c; u32 o[40]; int n = telex_word(raw, nraw, o), same = 0; while (same < n && same < nshown && o[same] == shown[same]) same++;
        for (int i = same; i < nshown; i++) send(a, (msg){.type = M_KEY, .a = K_BS, .c = '\b', .d = 1});
        for (int i = same; i < n; i++) send(a, (msg){.type = M_KEY, .a = code, .b = mods, .c = o[i], .d = 1});
        memcpy(shown, o, n * 4); nshown = n; return;
    }
    if (vi && code == K_BS && nshown) { nshown--; nraw = 0; for (int i = 0; i < nshown; i++) if (shown[i] < 128) raw[nraw++] = shown[i]; else { nraw = nshown = 0; break; } if (nraw != nshown) nraw = nshown = 0; } else nraw = nshown = 0;
    send(a, k);
}
static void input(void) {
    struct input e[64]; s64 n = read(inp, e, sizeof e); rect old = curs(); bool moved = false;
    for (int i = 0; i < n / (s64)sizeof *e; i++) {
        if (e[i].type == 2 && e[i].code < 2) { int v = e[i].val, a = v < 0 ? -v : v; if (a > 6) v += v / 2; if (e[i].code) my = CLAMP(my + v, 0, H - 1); else mx = CLAMP(mx + v, 0, W - 1); moved = true; }
        else if (e[i].type == 3 && e[i].code < 2) { if (e[i].code) my = CLAMP(e[i].val * H >> 15, 0, H - 1); else mx = CLAMP(e[i].val * W >> 15, 0, W - 1); moved = true; }
        else if (e[i].type == 2 && e[i].code == 8) { int ed; cl *c = at(mx, my, &ed); if (c && my >= c->r.y) send(c, (msg){.type = M_MOUSE, .a = mx - c->r.x, .b = my - c->r.y, .c = btn, .d = e[i].val}); }
        else if (e[i].type == 1 && e[i].code >= 0x110 && e[i].code < 0x113) {
            if (moved) { motion(); moved = false; } int b = e[i].code - 0x110; if (e[i].val) btn |= 1 << b; else btn &= ~(1 << b); nraw = nshown = 0;
            if (e[i].val) press(b); cl *c = grab; if (c) send(c, (msg){.type = M_MOUSE, .a = mx - c->r.x, .b = my - c->r.y, .c = btn, .e = 1 << b}); if (!e[i].val) release(b); if (!btn) grab = 0;
        } else if (e[i].type == 1) key(e[i].code, e[i].val);
    }
    if (moved) motion();
    rect c = curs(); if (c.x != old.x || c.y != old.y) { damage(old); damage(c); }
}
static bool client(cl *c) {
    msg m; char ctl[24]; struct iovec v = {(char *)&m + c->off, sizeof m - c->off}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } h = {0, 0, &v, 1, ctl, 24, 0}; memcpy(&m, c->part, c->off);
    s64 n = SC(47, c->fd, &h, 0x40000040, 0, 0, 0); if (n == -EAGAIN) return true; if (n <= 0) return false;
    int fd = h.cl >= 20 ? *(int *)(ctl + 16) : -1; if (n + c->off < (s64)sizeof m) { c->off += n; memcpy(c->part, &m, c->off); return true; } c->off = 0;
    if (m.type == M_WIN && fd >= 0) {
        struct stat s; u64 l = ((u64)MAX(m.a, 0) * MAX(m.b, 0) * 4 + 4095) & ~4095ull; if (m.a < 1 || m.b < 1 || m.a > 8192 || m.b > 8192 || fstat(fd, &s) < 0 || (u64)s.size < l) { close(fd); return false; }
        u32 *p = mmap(0, l, 1, 1, fd, 0); close(fd); if ((s64)p < 0 && (s64)p > -4096) return false; if (c->map) munmap(c->map, c->maplen); c->map = p; c->maplen = l; c->s = surf_wrap(p, m.a, m.b, m.a);
        if (!c->mapped) { static int cas; cas = (cas + 1) % 8; c->mapped = true; int w = MIN(m.a, W - 4), hh = MIN(m.b, H - PANEL_H - TITLE_H - 4); m.s[63] = 0; strlcpy(c->title, m.s, 64); c->r = (rect){MAX((W - w) / 2 - 80 + cas * 26, 2), MAX((H - PANEL_H - hh) / 2 - 40 + cas * 26, TITLE_H + 2), w, hh}; cl *o = top; c->min = true; (void)o; raise(c); if (w != m.a || hh != m.b) send(c, (msg){.type = M_RESIZE, .a = w, .b = hh}); }
    } else if (fd >= 0) close(fd);
    if (m.type == M_DAMAGE && c->mapped && !c->min) damage(rect_and((rect){c->r.x + m.a, c->r.y + m.b, m.c, m.d}, c->r));
    if (m.type == M_TITLE) { m.s[63] = 0; strlcpy(c->title, m.s, 64); damage((rect){c->r.x, c->r.y - TITLE_H, c->r.w, TITLE_H}); damage(panel()); }
    if (m.type == M_WALLPAPER) { m.s[231] = 0; conf_set("wallpaper", m.s); set_wall(m.s); }
    return true;
}
int main(void) {
    u32 in[4]; int f = open("/dev/fb0", O_RDWR | O_CLOEXEC, 0); if (f < 0 || ioctl(f, 0x4600, in) < 0) { dprintf(2, "desk: no display\n"); sleep_ms(5000); return 1; }
    W = in[0]; H = in[1]; bgr = in[3]; u32 *p = mmap(0, (u64)in[2] * H * 4, 3, 1, f, 0); fb = surf_wrap(p, W, H, in[2]); back = surf_new(W, H); wall = surf_new(W, H); fonts_init(); mx = W / 2; my = H / 2;
    inp = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0); unlink("/run/desk"); lsock = SC(41, 1, 1 | O_CLOEXEC | O_NONBLOCK, 0, 0, 0, 0); struct { u16 f; char p[32]; } a = {1, "/run/desk"}; SC(49, lsock, &a, 14, 0, 0, 0); SC(50, lsock, 8, 0, 0, 0, 0);
    mkdir("/root/Desktop", 0755); chdir("/root"); char wp[232]; conf_get("wallpaper", wp, sizeof wp); set_wall(wp); scan_icons(); u64 min = 0, frames = now_ns();
    for (;;) {
        for (int i = 0; i < ndmg; i++) compose(dmg[i]);
        if (ndmg && frames) { dprintf(2, "desk: %dx%d, first frame after %lu ms\n", W, H, now_ns() / 1000000); frames = 0; } ndmg = 0;
        struct pollfd pf[66] = {{inp, POLLIN, 0}, {lsock, POLLIN, 0}}; cl *who[66]; int n = 2; for (cl *c = top; c && n < 66; c = c->below) { who[n] = c; pf[n++] = (struct pollfd){c->fd, POLLIN, 0}; }
        u64 s = wall_s(); poll(pf, n, (60 - s % 60) * 1000 + 50); while (waitpid(-1, 0, 1) > 0) {}
        if (wall_s() / 60 != min) { min = wall_s() / 60; damage(panel()); }
        if (pf[0].revents) input();
        if (pf[1].revents) { int c = SC(288, lsock, 0, 0, O_CLOEXEC | O_NONBLOCK, 0, 0); if (c >= 0) { cl *k = calloc(1, sizeof *k), **q = &top; k->fd = c; while (*q) q = &(*q)->below; *q = k; } }
        for (int i = 2; i < n; i++) if (pf[i].revents) { bool ok = true; for (int k = 0; k < 8 && ok; k++) { ok = client(who[i]); struct pollfd z = {who[i]->fd, POLLIN, 0}; if (!ok || poll(&z, 1, 0) <= 0) break; } if (!ok) drop(who[i]); }
        static u64 dt; struct stat ds; if (!stat("/root/Desktop", &ds) && (u64)ds.mtime * 1000000000 + ds.mtn != dt) { bool first = !dt; dt = ds.mtime * 1000000000 + ds.mtn; if (!first) { scan_icons(); damage((rect){0, 0, W, H - PANEL_H}); } }
    }
}
