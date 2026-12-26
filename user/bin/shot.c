// Screenshots: the screen stands still, an area is chosen, drawn on, and copied or saved. Print Screen or Win+Shift+S; the desktop leaves its picture in /run/shot.
#include "../lib/gui.h"
enum { PEN, LINE, ARROW, FRAME, SOLID, OVAL, MARK, TEXT, NUMBER, HIDE, NTOOL, COLOR = 20, UNDO = 40, REDO, COPY, SAVE, QUIT };
static const struct { int id; const char *name; } bar[] = {{PEN, "Pencil  P"}, {LINE, "Line  L"}, {ARROW, "Arrow  A"}, {FRAME, "Box  R"}, {SOLID, "Filled box  F"}, {OVAL, "Circle  C"}, {MARK, "Marker  M"}, {TEXT, "Text  T"}, {NUMBER, "Number  N"}, {HIDE, "Hide with mosaic  B"}, {-1, 0},
    {COLOR, "Color"}, {COLOR + 1, "Color"}, {COLOR + 2, "Color"}, {COLOR + 3, "Color"}, {COLOR + 4, "Color"}, {COLOR + 5, "Color"}, {COLOR + 6, "Color"}, {-1, 0}, {UNDO, "Undo  Ctrl+Z"}, {REDO, "Redo  Ctrl+Y"}, {-1, 0}, {COPY, "Copy  Enter"}, {SAVE, "Save to the desktop  Ctrl+S"}, {QUIT, "Cancel  Esc"}};
static const u32 colors[] = {0xffff3b30, 0xffff9500, 0xffffd60a, 0xff34c759, 0xff2f8cff, 0xffffffff, 0xff101216};
struct pt { float x, y; }; struct obj { int tool, size, n, cap, num; u32 col; struct pt *p; char s[300]; rect box; };
static struct obj objs[400]; static int no, all, tool = -1, size = 4, hot = -1, W, H, mx, my, shape = -1; static u32 col = 0xffff3b30; static bool typing, ready;
static surf pic, ink, dim; static u8 *mask; static rect sel, dirt, sel0; static enum { NONE, NEW, MOVE, EDGE, DRAW } drag; static int dx, dy, edge; static u64 sizeat;
static rect grown(rect r, int k) { return (rect){r.x - k, r.y - k, r.w + 2 * k, r.h + 2 * k}; }
static void touch(rect r) { dirt = rect_or(dirt, rect_and(r, (rect){0, 0, W, H})); }
static float root(float x) { __asm__("sqrtss %0, %0" : "+x"(x)); return x; } static float mag(float x) { return x < 0 ? -x : x; }
// --- drawing. A shape is first collected in a mask, so that joints and crossings are not painted twice.
static void seg(rect c, struct pt a, struct pt b, float r) {
    float ex = b.x - a.x, ey = b.y - a.y, l2 = ex * ex + ey * ey, m = r + 1.5f; int y0 = MAX((int)(MIN(a.y, b.y) - m), c.y), y1 = MIN((int)(MAX(a.y, b.y) + m) + 1, c.y + c.h); float wide = mag(ey) > .01f ? m * root(l2) / mag(ey) : 1e6f;
    for (int y = y0; y < y1; y++) { float lo = MIN(a.x, b.x) - m, hi = MAX(a.x, b.x) + m; if (wide < 1e5f) { float at = a.x + (y + .5f - a.y) * ex / ey; lo = MAX(lo, at - wide - 1); hi = MIN(hi, at + wide + 1); }
        for (int x = MAX((int)lo, c.x), e = MIN((int)hi + 1, c.x + c.w); x < e; x++) { float px = x + .5f - a.x, py = y + .5f - a.y, t = l2 > 0 ? CLAMP((px * ex + py * ey) / l2, 0, 1) : 0, qx = px - t * ex, qy = py - t * ey, v = CLAMP(r + .5f - root(qx * qx + qy * qy), 0, 1) * 255; u8 *o = mask + (s64)y * W + x; if (v > *o) *o = v; } }
}
static void ink_in(surf *s, rect r, u32 k, int alpha) {               // the mask becomes paint and is empty again
    r = rect_and(r, s->clip); for (int y = r.y; y < r.y + r.h; y++) { u8 *m = mask + (s64)y * W; u32 *p = s->px + (s64)y * s->stride; for (int x = r.x; x < r.x + r.w; x++) if (m[x]) { u32 a = m[x] * alpha / 255, i = 255 - a, d = p[x], q = 0xff; m[x] = 0; for (int b = 16; b >= 0; b -= 8) q = q << 8 | ((k >> b & 255) * a + (d >> b & 255) * i + 127) / 255; p[x] = q; } } }
static rect span(struct obj *o) { struct pt a = o->p[0], b = o->p[o->n - 1]; int x = MIN(a.x, b.x), y = MIN(a.y, b.y); return (rect){x, y, (int)MAX(a.x, b.x) - x, (int)MAX(a.y, b.y) - y}; }
static int letter(struct obj *o) { return 12 + o->size * 3; }
static void draw_obj(surf *s, struct obj *o) {
    rect c = rect_and(o->box, s->clip); if (!c.w) return; float r = o->size / 2.f; struct pt a = o->p[0], b = o->p[o->n - 1]; int alpha = 255;
    switch (o->tool) {
    case MARK: r = o->size * 1.5f + 5; alpha = 110;
    case PEN: seg(c, a, a, r); for (int i = 1; i < o->n; i++) seg(c, o->p[i - 1], o->p[i], r); break;
    case LINE: seg(c, a, b, r); break;
    case ARROW: { float ex = b.x - a.x, ey = b.y - a.y, l = root(ex * ex + ey * ey); if (l < 1) { seg(c, a, a, r); break; } ex /= l; ey /= l; float h = MIN(o->size * 3.5f + 8, l), w = h * .42f; seg(c, a, (struct pt){b.x - ex * h * .8f, b.y - ey * h * .8f}, r);
        float k = root(h * h + w * w); for (int y = c.y; y < c.y + c.h; y++) for (int x = c.x; x < c.x + c.w; x++) { float qx = b.x - x - .5f, qy = b.y - y - .5f, u = qx * ex + qy * ey, v = mag(qx * ey - qy * ex), d = MIN((u * w - v * h) / k, h - u); if (d <= -.5f) continue; d = CLAMP(d + .5f, 0, 1) * 255; u8 *m = mask + (s64)y * W + x; if (d > *m) *m = d; } break; }
    case FRAME: { struct pt q = {b.x, a.y}, z = {a.x, b.y}; seg(c, a, q, r); seg(c, q, b, r); seg(c, b, z, r); seg(c, z, a, r); break; }
    case SOLID: fill(s, span(o), o->col); return;
    case OVAL: { float cx = (a.x + b.x) / 2, cy = (a.y + b.y) / 2, u = 1, v = 0; struct pt q = {cx + (b.x - a.x) / 2, cy}; for (int i = 0; i < 120; i++) { float t = u * .99862953f - v * .05233596f; v = u * .05233596f + v * .99862953f; u = t; struct pt z = {cx + (b.x - a.x) / 2 * u, cy + (b.y - a.y) / 2 * v}; seg(c, q, z, r); q = z; } break; }      // 120 steps of 3 degrees
    case TEXT: { surf t = surf_clip(*s, c); int z = letter(o), y = a.y + font_ascent(f_bold, z), h = font_height(f_bold, z); bool live = typing && o == &objs[no - 1]; for (char *l = o->s;;) { char *e = strchr(l, '\n'); int n = e ? e - l : (int)strlen(l), x = text_n(&t, f_bold, z, a.x, y, o->col, l, n); if (!e) { if (live) fill(&t, (rect){x + 1, y - font_ascent(f_bold, z), 2, h}, o->col); break; } l = e + 1; y += h; } return; }
    case NUMBER: { int k = 11 + o->size; char n[12]; snprintf(n, 12, "%d", o->num); u32 q = o->col, light = (q >> 16 & 255) * 3 + (q >> 8 & 255) * 6 + (q & 255); round_rect(s, (rect){a.x - k, a.y - k, 2 * k, 2 * k}, k, q); int z = k * 5 / 4; text(s, f_bold, z, a.x - text_w(f_bold, z, n, -1) / 2.f, a.y + z * .36f, light > 1500 ? 0xff101216 : 0xffffffff, n); return; }
    case HIDE: { rect q = rect_and(span(o), (rect){0, 0, W, H}); int z = 14 + o->size; for (int y = q.y; y < q.y + q.h; y += z) for (int x = q.x; x < q.x + q.w; x += z) { rect k = rect_and((rect){x, y, z, z}, q); if (rect_and(k, s->clip).w) {
        rect a = rect_and((rect){x, y, z, z}, (rect){0, 0, W, H}); u32 R = 0, G = 0, B = 0, n = a.w * a.h;      // always a whole tile: a thin one at the edge would still show what is there
        for (int j = 0; j < a.h; j++) for (int i = 0; i < a.w; i++) { u32 p = pic.px[(s64)(y + j) * pic.stride + x + i]; R += p >> 16 & 255; G += p >> 8 & 255; B += p & 255; }
        fill(s, k, 0xff000000 | R / n << 16 | G / n << 8 | B / n); } } return; }
    } ink_in(s, c, o->col, alpha);
}
static void render(rect d) { d = rect_and(d, (rect){0, 0, W, H}); if (!d.w) return; surf c = surf_clip(ink, d); blit(&c, d.x, d.y, &pic, d); for (int i = 0; i < no; i++) draw_obj(&c, &objs[i]); touch(d); }
static void bound(struct obj *o) {                                   // what it may cover
    float x0 = 1e6, y0 = 1e6, x1 = -1e6, y1 = -1e6; for (int i = 0; i < o->n; i++) { x0 = MIN(x0, o->p[i].x); y0 = MIN(y0, o->p[i].y); x1 = MAX(x1, o->p[i].x); y1 = MAX(y1, o->p[i].y); }
    if (o->tool == TEXT) { int z = letter(o), w = 0, h = font_height(f_bold, z), n = 0; for (char *l = o->s;; n++) { char *e = strchr(l, '\n'); w = MAX(w, text_w(f_bold, z, l, e ? e - l : -1)); if (!e) break; l = e + 1; } o->box = (rect){x0 - 4, y0 - 4, w + 12, (n + 1) * h + 8}; return; }
    o->box = grown((rect){x0, y0, x1 - x0, y1 - y0}, o->tool == HIDE || o->tool == SOLID ? 1 : o->tool == NUMBER ? 14 + o->size : o->size * 2 + 14); }
static void add_pt(struct obj *o, float x, float y) { if (o->n == o->cap) o->p = realloc(o->p, (o->cap = o->cap * 2 + 8) * sizeof *o->p); o->p[o->n++] = (struct pt){x, y}; }
static struct obj *fresh(float x, float y) { if (no == NELEM(objs)) return 0; for (int i = no; i < all; i++) free(objs[i].p); struct obj *o = &objs[no++]; all = no; *o = (struct obj){.tool = tool, .size = size, .col = col}; add_pt(o, x, y); if (tool == NUMBER) { o->num = 1; for (int i = 0; i < no - 1; i++) o->num += objs[i].tool == NUMBER; } bound(o); return o; }
// --- the bar below the area
static int width(int i) { return bar[i].id < 0 ? 13 : bar[i].id >= COLOR && bar[i].id < UNDO ? 26 : 36; }
static rect barr(void) { int w = 12; for (int i = 0; i < NELEM(bar); i++) w += width(i); int y = sel.y + sel.h + 14; if (y + 48 > H - 4) y = sel.y - 14 - 48; if (y < 34) y = MIN(sel.y + sel.h, H) - 60; return (rect){CLAMP(sel.x + sel.w - w, 4, MAX(W - w - 4, 4)), y, w, 48}; }
static rect item_r(int i) { rect b = barr(); int x = b.x + 6; for (int k = 0; k < i; k++) x += width(k); return (rect){x, b.y + 6, width(i), 36}; }
static int bar_at(int x, int y) { if (ready && !drag && rect_has(barr(), x, y)) for (int i = 0; i < NELEM(bar); i++) if (bar[i].id >= 0 && rect_has(item_r(i), x, y)) return i; return -1; }
static rect ui(void) { rect r = grown(sel, 10); r = rect_or(r, (rect){sel.x - 4, sel.y - 34, 200, 34}); if (sel.y < 34) r = rect_or(r, (rect){sel.x, sel.y, 200, 40}); if (ready) r = rect_or(r, grown(barr(), 40)); return r; }
static void label(surf *g, int x, int y, const char *t) { int w = text_w(f_sans, 13, t, -1) + 18; round_rect(g, (rect){x, y, w, 26}, 7, 0xf01b1f27); round_frame(g, (rect){x, y, w, 26}, 7, 0x30ffffff); text(g, f_sans, 13, x + 9, y + 18, C_TEXT, t); }
static void sign(surf *g, int id, rect r, u32 c) {                   // the small pictures
    float x = r.x + 9, y = r.y + 9, w = 1.7f;
#define L(a, b, d, e) line(g, x + (a), y + (b), x + (d), y + (e), w, c)
    switch (id) {
    case PEN: L(3, 15, 13, 5); L(6, 18, 16, 8); L(13, 5, 16, 8); L(3, 15, 1, 19); L(6, 18, 1, 19); break; case LINE: L(2, 16, 16, 2); break; case ARROW: L(2, 16, 16, 2); L(16, 2, 8, 3); L(16, 2, 15, 10); break;
    case FRAME: round_frame(g, (rect){x + 1, y + 3, 16, 13}, 1, c); round_frame(g, (rect){x + 2, y + 4, 14, 11}, 1, c); break; case SOLID: round_rect(g, (rect){x + 1, y + 3, 16, 13}, 2, c); break; case OVAL: round_frame(g, (rect){x + 1, y + 1, 17, 17}, 8, c); round_frame(g, (rect){x + 2, y + 2, 15, 15}, 7, c); break;
    case MARK: line(g, x + 4, y + 12, x + 14, y + 4, 6, c); L(1, 18, 17, 18); break; case TEXT: L(3, 3, 15, 3); L(9, 3, 9, 16); break; case NUMBER: round_rect(g, (rect){x, y, 18, 18}, 9, c); text(g, f_bold, 13, x + 6, y + 14, 0xff1b1f27, "1"); break;
    case HIDE: for (int i = 0; i < 9; i++) fill(g, (rect){x + 1 + i % 3 * 6, y + 1 + i / 3 * 6, 5, 5}, i & 1 ? (c & 0xffffff) | 0x60000000 : c); break;
    case UNDO: case REDO: { bool m = id == REDO; static const s8 q[][2] = {{3, 6}, {11, 6}, {15, 8}, {16, 11}, {15, 14}, {11, 16}, {6, 16}}; for (int i = 0; i < 6; i++) L(m ? 18 - q[i][0] : q[i][0], q[i][1], m ? 18 - q[i + 1][0] : q[i + 1][0], q[i + 1][1]); L(m ? 15 : 3, 6, m ? 11 : 7, 2); L(m ? 15 : 3, 6, m ? 11 : 7, 10); break; }
    case COPY: round_frame(g, (rect){x + 1, y + 1, 11, 12}, 2, c); round_rect(g, (rect){x + 6, y + 5, 11, 13}, 2, c); break; case SAVE: L(9, 1, 9, 12); L(9, 12, 4, 7); L(9, 12, 14, 7); L(2, 13, 2, 17); L(2, 17, 16, 17); L(16, 17, 16, 13); break; case QUIT: L(3, 3, 15, 15); L(15, 3, 3, 15); break;
    }
}
static void handles(rect o[8]) { for (int i = 0, k = 0; i < 9; i++) if (i != 4) o[k++] = (rect){sel.x + sel.w * (i % 3) / 2 - 4, sel.y + sel.h * (i / 3) / 2 - 4, 9, 9}; }
static void paint(rect d) {
    surf g = surf_clip(win.s, d); blit(&g, d.x, d.y, &dim, d);
    if (!sel.w) { const char *t = T("Drag to choose an area.  Enter takes the whole screen, Esc leaves."); label(&g, (W - text_w(f_sans, 13, t, -1)) / 2 - 9, H / 2 - 13, t); return; }
    rect in = rect_and(sel, d); if (in.w) blit(&g, in.x, in.y, &ink, in); round_frame(&g, grown(sel, 1), 0, C_ACC);
    char t[60]; snprintf(t, 60, "%d x %d", sel.w, sel.h); label(&g, MAX(sel.x, 0), sel.y < 34 ? sel.y + 6 : sel.y - 32, t); if (!ready) return;
    rect h[8]; handles(h); for (int i = 0; i < 8; i++) { round_rect(&g, h[i], 4, 0xffffffff); round_rect(&g, grown(h[i], -2), 2, C_ACC); }
    if (drag) return; rect b = barr(); shadow(&g, b, 20, 150); round_rect(&g, b, 11, 0xff1f242d); round_frame(&g, b, 11, 0x38ffffff);
    for (int i = 0; i < NELEM(bar); i++) { rect r = item_r(i); int id = bar[i].id; if (id < 0) { fill(&g, (rect){r.x + 6, r.y + 6, 1, 24}, 0x30ffffff); continue; } bool off = (id == UNDO && !no) || (id == REDO && no == all);
        if (id >= COLOR && id < UNDO) { u32 k = colors[id - COLOR]; if (k == col) round_rect(&g, (rect){r.x + 1, r.y + 6, 24, 24}, 12, 0xffffffff); round_rect(&g, (rect){r.x + 3, r.y + 8, 20, 20}, 10, 0xff1f242d); round_rect(&g, (rect){r.x + 5, r.y + 10, 16, 16}, 8, k); round_frame(&g, (rect){r.x + 5, r.y + 10, 16, 16}, 8, 0x50ffffff); continue; }
        if (id == tool || (i == hot && !off)) round_rect(&g, grown(r, -1), 7, id == tool ? C_ACC : 0x28ffffff); sign(&g, id, r, off ? 0xff566072 : id == tool ? 0xffffffff : C_TEXT); }
    const char *n = 0; if (sizeat) { snprintf(t, 60, T("Thickness %d"), size); n = t; } else if (hot >= 0) n = bar[hot].id >= COLOR && bar[hot].id < UNDO ? 0 : T(bar[hot].name);
    if (n) { rect r = item_r(hot >= 0 ? hot : 0); int w = text_w(f_sans, 13, n, -1) + 18; label(&g, CLAMP(r.x + r.w / 2 - w / 2, 4, W - w - 4), b.y + b.h + 32 < H ? b.y + b.h + 5 : b.y - 31, n); }
}
// --- the result
static void finish(bool save) {
    surf r = surf_wrap(ink.px + (s64)sel.y * ink.stride + sel.x, sel.w, sel.h, ink.stride); u64 n; close(win.fd); u8 *p = png_make(&r, &n);      // the desktop is free again before the picture is packed
    if (!save) { clip_png_set(p, n); notify(T("Screenshot copied"), T("Ctrl+V to paste, Ctrl+Shift+V in a terminal"), "shot"); exit(0); }
    u64 now = wall_s() + tz(), dn = now / 86400 + 719468; u32 e = dn / 146097, y = dn - e * 146097, yy = (y - y / 1460 + y / 36524 - y / 146096) / 365, doy = y - (365 * yy + yy / 4 - yy / 100), mp = (5 * doy + 2) / 153, dd = doy - (153 * mp + 2) / 5 + 1, mm = mp < 10 ? mp + 3 : mp - 9;
    char f[120], q[130]; mkdir("/root/Desktop", 0755); snprintf(f, 120, "/root/Desktop/Screenshot %u-%02u-%02u %02lu.%02lu.%02lu.png", yy + e * 400 + (mm <= 2), mm, dd, now / 3600 % 24, now / 60 % 60, now % 60); snprintf(q, 130, "/root/Desktop/.shot.%d", getpid());
    int o = open(q, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (o < 0) exit(1); u64 at = 0; while (at < n) { s64 k = write(o, p + at, n - at); if (k <= 0) break; at += k; } close(o); if (at < n) { unlink(q); clip_png_set(p, n); exit(1); } rename(q, f); notify(T("Screenshot saved"), strrchr(f, '/') + 1, "shot"); exit(0);
}
static void done_typing(void) { if (!typing) return; typing = false; win_plain(true); struct obj *o = &objs[no - 1]; rect b = o->box; if (!*o->s) { all = --no; free(o->p); } render(b); }
static void act(int id) {
    done_typing(); if (id < NTOOL) tool = tool == id ? -1 : id; else if (id >= COLOR && id < UNDO) col = colors[id - COLOR]; else if (id == UNDO && no) { no--; render(objs[no].box); } else if (id == REDO && no < all) { no++; render(objs[no - 1].box); } else if (id == COPY) finish(false); else if (id == SAVE) finish(true); else if (id == QUIT) exit(0); touch(ui()); }
static bool inside(int x, int y) { return ready && rect_has(sel, x, y) && (sel.w < W || sel.h < H); }      // to be moved; the whole screen cannot be, there a new area begins
static void select_(rect r) { touch(ui()); sel = r; touch(ui()); }
static int edge_at(int x, int y) { if (!ready) return 0; if (tool >= 0) { rect h[8]; handles(h); for (int i = 0; i < 8; i++) if (rect_has(grown(h[i], 2), x, y)) { static const u8 e[] = {5, 4, 6, 1, 2, 9, 8, 10}; return e[i]; } return 0; } if (!rect_has(grown(sel, 7), x, y)) return 0; rect in = grown(sel, -4); return (x < in.x ? 1 : x >= in.x + in.w ? 2 : 0) | (y < in.y ? 4 : y >= in.y + in.h ? 8 : 0); }
static void pointer(void) { int e = drag == EDGE ? edge : drag == MOVE ? 15 : drag ? 16 : bar_at(mx, my) >= 0 || (ready && rect_has(barr(), mx, my)) ? 0 : (e = edge_at(mx, my)) ? e : tool < 0 && inside(mx, my) ? 15 : 16; if (e != shape) { shape = e; msg m = {.type = M_SHAPE, .a = e}; desk_send(win.fd, &m, -1); } }
static void drawn(int x, int y) {                                    // the shape follows the mouse
    struct obj *o = &objs[no - 1]; rect was = o->box; float X = x + .5f, Y = y + .5f; struct pt a = o->p[0];
    if (o->tool == PEN || o->tool == MARK) { struct pt l = o->p[o->n - 1]; if (l.x == X && l.y == Y) return; add_pt(o, X, Y); bound(o); int k = o->size * 2 + 14; render(grown((rect){MIN(l.x, X), MIN(l.y, Y), mag(l.x - X) + 1, mag(l.y - Y) + 1}, k)); return; }
    if (win.mods & MOD_SHIFT) { float u = X - a.x, v = Y - a.y, m = MAX(mag(u), mag(v)); if (o->tool == LINE || o->tool == ARROW) { if (mag(u) * 2.4f < mag(v)) X = a.x; else if (mag(v) * 2.4f < mag(u)) Y = a.y; else { X = a.x + (u < 0 ? -m : m); Y = a.y + (v < 0 ? -m : m); } } else { X = a.x + (u < 0 ? -m : m); Y = a.y + (v < 0 ? -m : m); } }
    if (o->tool == NUMBER) { o->n = 0; add_pt(o, X, Y); } else { o->n = 1; add_pt(o, X, Y); } bound(o); render(rect_or(was, o->box));
}
static void mouse(int x, int y, int b, int chg, int wh) {
    mx = x; my = y; if (wh) { size = CLAMP(size + wh, 1, 30); sizeat = now_ns() + 900000000; if (typing) { struct obj *o = &objs[no - 1]; rect was = o->box; o->size = size; bound(o); render(rect_or(was, o->box)); } touch(ui()); return; }
    int h = bar_at(x, y); if (h != hot) { hot = h; if (ready) touch(grown(barr(), 40)); }
    if (chg == 1 && b & 1) {
        if (h >= 0) { act(bar[h].id); return; } if (ready && rect_has(barr(), x, y)) return; bool was = typing; done_typing(); int e = edge_at(x, y); dx = x; dy = y; sel0 = sel;
        if (e) { drag = EDGE; edge = e; } else if (tool >= 0 && ready) { if (!rect_has(sel, x, y) || (was && tool == TEXT)) return; struct obj *o = fresh(tool == TEXT ? x : x + .5f, tool == TEXT ? y - (12 + size * 3) / 2 : y + .5f); if (!o) return; if (tool == TEXT) { typing = true; win_plain(false); bound(o); } else drag = DRAW; render(o->box); } else if (inside(x, y)) drag = MOVE; else drag = NEW;
        touch(ui()); return;
    }
    if (chg == 1 && drag) { touch(ui()); if (drag == NEW && ready && (x - dx < 4 && dx - x < 4 && y - dy < 4 && dy - y < 4)) sel = sel0; drag = NONE; ready = sel.w > 0; touch(ui()); return; }
    if (chg == 2 && b & 2) { done_typing(); tool = -1; if (ready) touch(ui()); return; }
    if (!drag || !(b & 1)) return; int ex = x - dx, ey = y - dy;
    if (drag == DRAW) drawn(x, y); else if (drag == NEW) { if (ex > 3 || ex < -3 || ey > 3 || ey < -3) select_((rect){MIN(x, dx), MIN(y, dy), MAX(x, dx) - MIN(x, dx) + 1, MAX(y, dy) - MIN(y, dy) + 1}); if (!sel0.w) touch((rect){0, H / 2 - 20, W, 40}); } else if (drag == MOVE) select_((rect){CLAMP(sel0.x + ex, 0, W - sel.w), CLAMP(sel0.y + ey, 0, H - sel.h), sel.w, sel.h});
    else { int x0 = sel0.x, y0 = sel0.y, x1 = x0 + sel0.w, y1 = y0 + sel0.h; if (edge & 1) x0 = CLAMP(x0 + ex, 0, x1 - 8); if (edge & 2) x1 = CLAMP(x1 + ex, x0 + 8, W); if (edge & 4) y0 = CLAMP(y0 + ey, 0, y1 - 8); if (edge & 8) y1 = CLAMP(y1 + ey, y0 + 8, H); select_((rect){x0, y0, x1 - x0, y1 - y0}); }
}
static void key(int c, int m, int ch) {
    if (typing && !(m & (MOD_CTRL | MOD_ALT))) { struct obj *o = &objs[no - 1]; int l = strlen(o->s); rect was = o->box; if (c == K_ESC) { done_typing(); touch(ui()); return; } if (c == K_BS) { if (l) do l--; while (l && (o->s[l] & 0xc0) == 0x80); o->s[l] = 0; } else if ((ch >= 32 || ch == '\n') && l < 290) { l += utf8_put(o->s + l, ch); o->s[l] = 0; } bound(o); render(rect_or(was, o->box)); return; }
    if (c == K_ESC) exit(0); if (drag) return; if (ch == '\n') { if (!ready) sel = (rect){0, 0, W, H}; act(COPY); }
    int k = ch | 32; if (m & MOD_CTRL) { if (k == 'a') { select_((rect){0, 0, W, H}); ready = true; touch(dirt = (rect){0, 0, W, H}); } if (!ready) return; if (k == 'c') act(COPY); if (k == 's') act(SAVE); if (k == 'z') act(m & MOD_SHIFT ? REDO : UNDO); if (k == 'y') act(REDO); return; } if (!ready) return;
    int ex = (c == K_RIGHT) - (c == K_LEFT), ey = (c == K_DOWN) - (c == K_UP); if (ex || ey) { if (m & MOD_SHIFT) select_((rect){sel.x, sel.y, CLAMP(sel.w + ex, 8, W - sel.x), CLAMP(sel.h + ey, 8, H - sel.y)}); else select_((rect){CLAMP(sel.x + ex, 0, W - sel.w), CLAMP(sel.y + ey, 0, H - sel.h), sel.w, sel.h}); return; }
    static const char keys[] = "plarfcmtnb"; char *q = ch > 32 ? strchr(keys, k) : 0; if (q && *q) act(q - keys);
}
int main(int n, char **v) {
    if (n < 4) { int f = desk_connect(); if (f < 0) { dprintf(2, "shot: no desktop\n"); return 1; } msg m = {.type = M_SHOT}; return desk_send(f, &m, -1) < 0; }      // the desktop takes the picture and starts this again
    W = strtol(v[2], 0, 10); H = strtol(v[3], 0, 10); int f = open(v[1], O_RDONLY, 0); struct stat s; if (f < 0 || W < 1 || H < 1 || fstat(f, &s) < 0 || (u64)s.size < (u64)W * H * 4) return 1; u32 *p = mmap(0, (u64)W * H * 4, 1, 1, f, 0); close(f); unlink(v[1]); if ((s64)p < 0 && (s64)p > -4096) return 1;
    pic = surf_wrap(p, W, H, W); ink = surf_new(W, H); dim = surf_new(W, H); mask = calloc(W, H); u64 k = (u64)W * H; for (u64 i = 0; i < k; i++) { u32 q = p[i]; ink.px[i] = q | 0xff000000; dim.px[i] = 0xff000000 | (q >> 1 & 0x7f7f7f); }
    win.icon = "shot"; win.flags = 5; if (!win_open("Screenshot", W, H)) return 1; look_dark(); win_plain(true); win.mouse = mouse; win.key = key; mx = W / 2; my = H / 2; touch((rect){0, 0, W, H});
    for (;;) { if (sizeat && now_ns() > sizeat) { sizeat = 0; if (ready) touch(ui()); } if (dirt.w) { paint(dirt); win_damage(dirt); dirt = (rect){0, 0, 0, 0}; } win_flush(); pointer(); struct pollfd q = {win.fd, POLLIN, 0}; poll(&q, 1, sizeat ? 200 : -1); if (!win_dispatch()) return 0; }
}
