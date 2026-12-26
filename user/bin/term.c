// Terminal emulator: xterm-compatible subset with 24-bit colour, alternate screen, mouse reporting and scrollback.
#include "../lib/gui.h"
#define FS 15
#define SB 4000
typedef struct { u32 ch, fg, bg; u8 at; } cell;                     // at: 1 bold 2 dim 4 underline 8 reverse 16 italic(shown plain) 32 wide-left 64 wide-right 128 (last column) the line goes on below
#define DFG 0xffd8dee9
#define DBG 0xff14171d
static cell *scr, *alt, *sb; static int sbn, sbh, view, cols, rows, cx, cy, sx, sy, top, bot, cw, ch, base, pid, mt; static cell pen = {' ', DFG, DBG, 0}, spen; static bool *dirty; static bool inalt, wrapn, cur = true, appcur, paste, mouse, mdrag, sgrm, autow = true, g0line, insert; static int curstyle;
static int selx0, sely0, selx1, sely1; static bool sel, selecting;
static u32 pal(int i) { static const u32 b[16] = {0xff2a2f3a, 0xffe5655e, 0xff7fc46b, 0xffe2b659, 0xff5b9bf5, 0xffc07be0, 0xff4fbfc4, 0xffcfd6e2, 0xff6a7488, 0xffff8078, 0xff9be085, 0xffffd479, 0xff82b6ff, 0xffdb9cf7, 0xff74dfe3, 0xffffffff}; if (i < 16) return b[i]; if (i < 232) { i -= 16; int r = i / 36, g = i / 6 % 6, l = i % 6; return 0xff000000 | (r ? 55 + r * 40 : 0) << 16 | (g ? 55 + g * 40 : 0) << 8 | (l ? 55 + l * 40 : 0); } return 0xff000000 | (8 + (i - 232) * 10) * 0x10101; }
static cell *at(int y) { return scr + y * cols; }
static void blank(int y, int a, int b) { cell c = {' ', pen.fg, pen.bg, 0}; for (int x = a; x < b; x++) at(y)[x] = c; dirty[y] = true; }
static void scroll(int a, int b, int n) {                           // n > 0 moves text up
    if (sel || selecting) { if (n > 0 && !inalt && a == 0 && b == rows - 1) { sely0 -= n; sely1 -= n; if (MIN(sely0, sely1) < -SB) sel = selecting = false; } else if (MAX(sely0, sely1) >= a && MIN(sely0, sely1) <= b) sel = selecting = false; }      // the selection stays with its text
    int h = b - a + 1; if (n > h) n = h; if (n < -h) n = -h;
    if (n > 0) { if (!inalt && a == 0) for (int i = 0; i < n; i++) { memcpy(sb + (u64)sbh * cols, at(i), cols * sizeof(cell)); sbh = (sbh + 1) % SB; sbn = MIN(sbn + 1, SB); if (view) view = MIN(view + 1, sbn); } memmove(at(a), at(a + n), (h - n) * cols * sizeof(cell)); for (int y = b - n + 1; y <= b; y++) blank(y, 0, cols); }
    else if (n < 0) { n = -n; memmove(at(a + n), at(a), (h - n) * cols * sizeof(cell)); for (int y = a; y < a + n; y++) blank(y, 0, cols); }
    for (int y = a; y <= b; y++) dirty[y] = true;
}
static void lf(void) { if (cy == bot) scroll(top, bot, 1); else if (cy < rows - 1) { dirty[cy] = true; cy++; } }
static int width(u32 c) { if (c < 0x300) return 1; if (c <= 0x36f || (c >= 0x200b && c <= 0x200f) || (c >= 0xfe00 && c <= 0xfe0f)) return 0; return (c >= 0x1100 && c <= 0x115f) || (c >= 0x2e80 && c <= 0xa4cf) || (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff) || (c >= 0xff00 && c <= 0xff60) || (c >= 0x1f300 && c <= 0x1faff) ? 2 : 1; }
static void putch(u32 c) {
    if (g0line && c >= 'j' && c <= 'x') { static const u16 g[] = {0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c, 0x2502}; c = g[c - 'j']; }
    int w = width(c); if (!w) return;
    if (wrapn || cx + w > cols) { if (autow) { at(cy)[cols - 1].at |= 128; cx = 0; lf(); } else cx = cols - w; wrapn = false; }
    if (insert) memmove(at(cy) + cx + w, at(cy) + cx, (cols - cx - w) * sizeof(cell));
    cell *k = at(cy) + cx; *k = pen; k->ch = c; if (w == 2) { k->at |= 32; k[1] = pen; k[1].ch = ' '; k[1].at |= 64; } dirty[cy] = true; cx += w; if (cx >= cols) { cx = cols - 1; wrapn = true; }
}
static char ob[4096]; static int obn; static void reply_flush(void) { if (obn) write(mt, ob, obn); obn = 0; }      // keys that came together go on together, so a corrected word appears at once
static void out(const char *s, int n) { if (obn + n > (int)sizeof ob) reply_flush(); if (n > (int)sizeof ob) { write(mt, s, n); return; } memcpy(ob + obn, s, n); obn += n; } static void reply(const char *s) { out(s, strlen(s)); }
static void setalt(bool on) { if (on == inalt) return; sel = selecting = false; cell *t = scr; scr = alt; alt = t; inalt = on; view = 0; if (on) for (int y = 0; y < rows; y++) blank(y, 0, cols); for (int y = 0; y < rows; y++) dirty[y] = true; }
static int ps[32], np; static char priv, inter; static char osc[100000]; static int on;                        // long enough for 75 KB of copied text
static void sgr(void) {
    if (!np) ps[np++] = 0;
    for (int i = 0; i < np; i++) { int p = ps[i];
        if (p == 0) pen = (cell){' ', DFG, DBG, 0}; else if (p == 1) pen.at |= 1; else if (p == 2) pen.at |= 2; else if (p == 3) pen.at |= 16; else if (p == 4) pen.at |= 4; else if (p == 7) pen.at |= 8; else if (p == 22) pen.at &= ~3; else if (p == 23) pen.at &= ~16; else if (p == 24) pen.at &= ~4; else if (p == 27) pen.at &= ~8;
        else if (p >= 30 && p < 38) pen.fg = pal(p - 30); else if (p == 39) pen.fg = DFG; else if (p >= 40 && p < 48) pen.bg = pal(p - 40); else if (p == 49) pen.bg = DBG; else if (p >= 90 && p < 98) pen.fg = pal(p - 82); else if (p >= 100 && p < 108) pen.bg = pal(p - 92);
        else if (p == 38 || p == 48) { u32 c = 0; if (i + 2 < np && ps[i + 1] == 5) { c = pal(ps[i + 2] & 255); i += 2; } else if (i + 4 < np && ps[i + 1] == 2) { c = 0xff000000 | (ps[i + 2] & 255) << 16 | (ps[i + 3] & 255) << 8 | (ps[i + 4] & 255); i += 4; } else break; if (p == 38) pen.fg = c; else pen.bg = c; } }
}
static int b64(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
static void osc52(char *s) {                                        // a program copies text. Reading the clipboard this way ("?") is never answered
    char *p = strchr(s, ';'), *o = s; if (!p) return; u32 v = 0; int n = 0; for (p++; *p && *p != '='; p++) { int d = b64(*p); if (d < 0) return; v = v << 6 | d; if ((n += 6) >= 8) { n -= 8; *o++ = v >> n; } } for (; *p; p++) if (*p != '=') return; clip_set(s, o - s); }
static void csi(char f) {
    int a = np > 0 ? ps[0] : 0, b = np > 1 ? ps[1] : 0, n = MAX(a, 1); char t[64]; if (f != 'm') wrapn = false; dirty[cy] = true;
    if (priv == '?') { if (f == 'h' || f == 'l') for (int i = 0; i < np; i++) { bool h = f == 'h'; switch (ps[i]) { case 1: appcur = h; break; case 7: autow = h; break; case 25: cur = h; break; case 47: case 1047: setalt(h); break; case 1049: if (h) { sx = cx; sy = cy; spen = pen; setalt(true); } else { setalt(false); cx = sx; cy = sy; pen = spen; } break; case 1000: mouse = h; break; case 1002: case 1003: mouse = mdrag = h; break; case 1006: sgrm = h; break; case 2004: paste = h; break; } } else if (f == 'p' && inter == '$') { snprintf(t, 64, "\033[?%d;0$y", a); reply(t); } return; }
    if (priv == '>') { if (f == 'c') reply("\033[>0;1;0c"); return; } if (priv) return;
    if (inter == ' ' && f == 'q') { curstyle = a; return; } if (inter) return;
    switch (f) {
    case 'A': cy = MAX(cy - n, cy >= top ? top : 0); break; case 'B': case 'e': cy = MIN(cy + n, cy <= bot ? bot : rows - 1); break; case 'C': case 'a': cx = MIN(cx + n, cols - 1); break; case 'D': cx = MAX(cx - n, 0); break; case 'E': cy = MIN(cy + n, rows - 1); cx = 0; break; case 'F': cy = MAX(cy - n, 0); cx = 0; break; case 'G': case '`': cx = MIN(n, cols) - 1; break; case 'd': cy = MIN(n, rows) - 1; break;
    case 'H': case 'f': cy = CLAMP(a, 1, rows) - 1; cx = CLAMP(b, 1, cols) - 1; break;
    case 'J': if (a == 0) { blank(cy, cx, cols); for (int y = cy + 1; y < rows; y++) blank(y, 0, cols); } else if (a == 1) { for (int y = 0; y < cy; y++) blank(y, 0, cols); blank(cy, 0, cx + 1); } else { for (int y = 0; y < rows; y++) blank(y, 0, cols); if (a == 3) { sbn = view = 0; sel = selecting = false; } } break;
    case 'K': blank(cy, a == 0 ? cx : 0, a == 1 ? cx + 1 : cols); break;
    case 'L': if (cy >= top && cy <= bot) scroll(cy, bot, -n); break; case 'M': if (cy >= top && cy <= bot) { bool o = inalt; inalt = true; scroll(cy, bot, n); inalt = o; } break; case 'S': scroll(top, bot, n); break; case 'T': scroll(top, bot, -n); break;
    case 'P': n = MIN(n, cols - cx); memmove(at(cy) + cx, at(cy) + cx + n, (cols - cx - n) * sizeof(cell)); blank(cy, cols - n, cols); break; case '@': n = MIN(n, cols - cx); memmove(at(cy) + cx + n, at(cy) + cx, (cols - cx - n) * sizeof(cell)); blank(cy, cx, cx + n); break; case 'X': blank(cy, cx, MIN(cx + n, cols)); break;
    case 'm': sgr(); break; case 'r': top = CLAMP(a, 1, rows) - 1; bot = b ? CLAMP(b, 1, rows) - 1 : rows - 1; if (top >= bot) { top = 0; bot = rows - 1; } cx = cy = 0; break; case 's': sx = cx; sy = cy; break; case 'u': cx = MIN(sx, cols - 1); cy = MIN(sy, rows - 1); break; case 'h': case 'l': if (a == 4) insert = f == 'h'; break;
    case 'n': if (a == 6) { snprintf(t, 64, "\033[%d;%dR", cy + 1, cx + 1); reply(t); } else if (a == 5) reply("\033[0n"); break; case 'c': reply("\033[?62;22c"); break; case 't': if (a == 18) { snprintf(t, 64, "\033[8;%d;%dt", rows, cols); reply(t); } break;
    }
    dirty[cy] = true;
}
static void feed(const u8 *p, s64 n) {
    static int st, need; static u32 u;
    for (; n--; p++) { u8 c = *p;
        if (st == 0) {
            if (need) { if ((c & 0xc0) == 0x80) { u = u << 6 | (c & 63); if (!--need) putch(u); continue; } need = 0; }
            if (c >= 0x80) { need = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; u = c & (0x3f >> need); if (!need) putch(0xfffd); continue; }
            if (c >= 32 && c != 127) { putch(c); continue; }
            switch (c) { case 27: st = 1; break; case '\n': case 11: case 12: lf(); wrapn = false; break; case '\r': dirty[cy] = true; cx = 0; wrapn = false; break; case 8: dirty[cy] = true; if (cx) cx--; wrapn = false; break; case 9: cx = MIN((cx | 7) + 1, cols - 1); dirty[cy] = true; break; case 14: g0line = true; break; case 15: g0line = false; break; }
        } else if (st == 1) { st = 0; switch (c) { case '[': st = 2; np = 0; priv = inter = 0; memset(ps, 0, sizeof ps); break; case ']': st = 3; on = 0; break; case 'P': case '_': case '^': case 'X': st = 4; break; case '(': st = 6; break; case ')': case '*': case '+': case '#': case '%': st = 7; break; case '7': sx = cx; sy = cy; spen = pen; break; case '8': dirty[cy] = true; cx = MIN(sx, cols - 1); cy = MIN(sy, rows - 1); pen = spen; break; case 'M': dirty[cy] = true; if (cy == top) scroll(top, bot, -1); else if (cy) cy--; break; case 'D': lf(); break; case 'E': cx = 0; lf(); break; case 'c': pen = (cell){' ', DFG, DBG, 0}; setalt(false); for (int y = 0; y < rows; y++) blank(y, 0, cols); cx = cy = top = 0; bot = rows - 1; cur = autow = true; appcur = mouse = mdrag = paste = insert = g0line = false; break; } }
        else if (st == 2) { if (c >= '0' && c <= '9') { if (!np) np = 1; ps[np - 1] = MIN(ps[np - 1] * 10 + c - '0', 99999); } else if (c == ';' || c == ':') { if (!np) np = 1; if (np < 32) np++; } else if (c >= '<' && c <= '?') priv = c; else if (c >= 32 && c < 48) inter = c; else if (c >= 64) { st = 0; csi(c); } else if (c == 27) st = 1; }
        else if (st == 3) { if (c == 7 || c == 27) { osc[on < 0 ? 0 : on] = 0; if (!strncmp(osc, "52;", 3)) osc52(osc + 3); if ((osc[0] == '0' || osc[0] == '2') && osc[1] == ';') win_title(osc + 2); if (!strcmp(osc, "11;?")) reply("\033]11;rgb:1414/1717/1d1d\033\\"); if (!strcmp(osc, "10;?")) reply("\033]10;rgb:d8d8/dede/e9e9\033\\"); st = c == 27 ? 5 : 0; } else if (on >= 0) { if (on == sizeof osc - 1) on = -1; else osc[on++] = c; } }     // too long: dropped as a whole
        else if (st == 4) { if (c == 27) st = 5; else if (c == 7) st = 0; } else if (st == 5) st = c == '\\' ? 0 : 0; else if (st == 6) { g0line = c == '0'; st = 0; } else st = 0;
    }
}
static cell *vrow(int y) { return view > y ? sb + (u64)((sbh - view + y + SB) % SB) * cols : at(y - view); }
static bool insel(int x, int y) { if (!sel) return false; int a = sely0 * cols + selx0, b = sely1 * cols + selx1, p = (y - view) * cols + x; return a <= b ? p >= a && p <= b : p >= b && p <= a; }
static int hx0, hy0, hx1 = -1, hy1;                                     // the link under the mouse; hx1 < 0: none
static bool hot(int x, int y) { int p = (y - view) * cols + x; return hx1 >= 0 && p >= hy0 * cols + hx0 && p <= hy1 * cols + hx1; }
static void draw_row(int y) {
    cell *r = vrow(y); surf *s = &win.s; int py = y * ch + 4;
    for (int x = 0; x < cols;) {
        cell c = r[x]; bool sl = insel(x, y), cu = cur && !view && x == cx && y == cy; int e = x + 1; u32 fg = c.fg, bg = c.bg; if (c.at & 8) { u32 t = fg; fg = bg; bg = t; }
        if (sl) bg = 0xff34507f;
        if (cu && win.focused) { u32 t = curstyle >= 3 ? bg : 0xffd8dee9; if (curstyle < 3) fg = DBG; bg = t; } if (c.at & 2) fg = 0xff000000 | ((fg & 0xfefefe) >> 1) + ((bg & 0xfefefe) >> 1);
        if (!cu && c.ch == ' ') while (e < cols && r[e].ch == ' ' && r[e].bg == c.bg && r[e].fg == c.fg && r[e].at == c.at && insel(e, y) == sl && !(cur && !view && e == cx && y == cy)) e++;
        rect k = {x * cw + 4, py, (e - x) * cw * (c.at & 32 ? 2 : 1), ch}; if (!(c.at & 64)) fill(s, k, bg);
        u32 u = c.ch;
        if (u >= 0x2580 && u <= 0x259f) {                           // block elements drawn exactly, so they join up
            int h = ch, w = cw, X = k.x; if (u == 0x2580) fill(s, (rect){X, py, w, h / 2}, fg); else if (u <= 0x2588) { int q = h * (u - 0x2580) / 8; fill(s, (rect){X, py + h - q, w, q}, fg); } else if (u <= 0x258f) fill(s, (rect){X, py, w * (0x2590 - u) / 8, h}, fg); else if (u == 0x2590) fill(s, (rect){X + w / 2, py, w - w / 2, h}, fg); else if (u <= 0x2593) fill(s, k, (fg & 0xffffff) | (u - 0x2590) << 30); else if (u == 0x2594) fill(s, (rect){X, py, w, h / 8}, fg); else if (u == 0x2595) fill(s, (rect){X + w - w / 8, py, w / 8, h}, fg);
            else { static const u8 q[] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14}; int m = q[u - 0x2596]; if (m & 1) fill(s, (rect){X, py, w / 2, h / 2}, fg); if (m & 2) fill(s, (rect){X + w / 2, py, w - w / 2, h / 2}, fg); if (m & 4) fill(s, (rect){X, py + h / 2, w / 2, h - h / 2}, fg); if (m & 8) fill(s, (rect){X + w / 2, py + h / 2, w - w / 2, h - h / 2}, fg); }
        } else if (u == 0x2500 || u == 0x2502 || u == 0x2501 || u == 0x2503 || (u >= 0x250c && u <= 0x254b) || (u >= 0x256d && u <= 0x2570)) {
            int X = k.x + cw / 2, Y = py + ch / 2, l = 0; if (u == 0x2500 || u == 0x2501) l = 3; else if (u == 0x2502 || u == 0x2503) l = 12; else if (u >= 0x256d) l = (const u8[]){10, 9, 5, 6}[u - 0x256d]; else if (u < 0x251c) l = (const u8[]){10, 9, 6, 5}[(u - 0x250c) / 4]; else if (u < 0x2524) l = 14; else if (u < 0x252c) l = 13; else if (u < 0x2534) l = 11; else if (u < 0x253c) l = 7; else l = 15;
            if (l & 1) fill(s, (rect){k.x, Y, X - k.x + 1, 1}, fg); if (l & 2) fill(s, (rect){X, Y, k.x + cw - X, 1}, fg); if (l & 4) fill(s, (rect){X, py, 1, Y - py + 1}, fg); if (l & 8) fill(s, (rect){X, Y, 1, py + ch - Y}, fg);
        } else if (u > 32) { glyph_draw(s, f_mono, FS, k.x, py + base, fg, u); if (c.at & 1) glyph_draw(s, f_mono, FS, k.x + 1, py + base, (fg & 0xffffff) | 0x90000000, u); }
        if (c.at & 4 || hot(x, y)) fill(s, (rect){k.x, py + base + 2, k.w, 1}, fg);
        if (cu && !win.focused) round_frame(s, (rect){k.x, py, cw, ch}, 0, 0xffd8dee9); if (cu && win.focused && curstyle >= 3) fill(s, curstyle >= 5 ? (rect){k.x, py, 2, ch} : (rect){k.x, py + ch - 2, cw, 2}, 0xffd8dee9); x = e;
    }
}
static void repaint(void) { if (menu_open()) { bool any = false; for (int y = 0; y < rows; y++) any |= dirty[y]; if (!any) return; fill(&win.s, (rect){0, 0, win.s.w, win.s.h}, DBG); for (int y = 0; y < rows; y++) dirty[y] = true; } int a = rows, b = -1; for (int y = 0; y < rows; y++) if (view || dirty[y]) { draw_row(y); a = MIN(a, y); b = y; if (!view) dirty[y] = false; } if (view) for (int y = 0; y < rows; y++) dirty[y] = false; if (b >= 0) { win_damage((rect){0, a * ch + 4, win.s.w, (b - a + 1) * ch}); menu_paint(); } }
static void all(void) { for (int y = 0; y < rows; y++) dirty[y] = true; }
static void full(void) { fill(&win.s, (rect){0, 0, win.s.w, win.s.h}, DBG); all(); repaint(); }
static void layout(void) {
    int nc = MAX((win.s.w - 8) / cw, 4), nr = MAX((win.s.h - 8) / ch, 2); if (nc == cols && nr == rows) return;
    cell *n[2]; int shift = cy >= nr ? cy - nr + 1 : 0; for (int k = 0; k < 2; k++) { n[k] = malloc((u64)nc * nr * sizeof(cell)); cell *o = k ? alt : scr; for (int i = 0; i < nc * nr; i++) n[k][i] = (cell){' ', DFG, DBG, 0}; if (o) for (int y = 0; y < MIN(nr, rows - shift); y++) memcpy(n[k] + y * nc, o + (y + shift) * cols, MIN(nc, cols) * sizeof(cell)); free(o); } 
    cell *ns = malloc((u64)SB * nc * sizeof(cell)); if (sb && sbn) { for (int i = 0; i < sbn; i++) { cell *d = ns + (u64)i * nc, *o = sb + (u64)((sbh - sbn + i + SB) % SB) * cols; for (int x = 0; x < nc; x++) d[x] = x < cols ? o[x] : (cell){' ', DFG, DBG, 0}; } sbh = sbn % SB; } free(sb); sb = ns;
    scr = n[0]; alt = n[1]; cy -= shift; cols = nc; rows = nr; cx = MIN(cx, cols - 1); cy = CLAMP(cy, 0, rows - 1); top = 0; bot = rows - 1; free(dirty); dirty = malloc(rows); all(); view = 0; sel = false; wrapn = false; u16 ws[4] = {rows, cols, win.s.w, win.s.h}; ioctl(mt, 0x5414, ws);
}
static cell *srow(int y) { return y < 0 ? sb + (u64)((sbh + y + SB) % SB) * cols : at(y); }      // y counts from the top of the screen; the scrollback is above it
static bool ink(int x, int y) { u32 c = srow(y)[x].ch; return c > 32 && !(c >= 0x2500 && c < 0x2600); }
static bool joined(int y) { return y + 1 < rows && y >= -sbn && (srow(y)[cols - 1].at & 128); }
static void copysel(void) {
    int a = sely0 * cols + selx0, b = sely1 * cols + selx1; if (a > b) { int t = a; a = b; b = t; } a = MAX(a, -sbn * cols); b = MIN(b, rows * cols - 1); if (a > b) return; char *o = malloc((u64)(b - a + 1) * 4 + (b - a) / cols + 8); u64 n = 0, word = 0;
    for (int p = a; p <= b; p++) { int y = (p + cols * SB) / cols - SB, x = p + cols * SB - (y + SB) * cols; cell *r = srow(y); if (!(r[x].at & 64)) { if (r[x].ch <= 32) word = n + 1; n += utf8_put(o + n, r[x].ch); }
        if (x == cols - 1 && p < b && !joined(y)) { o[n] = 0; if (r[x].ch > 32 && ink(0, y + 1) && (!strncmp(o + word, "https://", 8) || !strncmp(o + word, "http://", 7))) continue; while (n && o[n - 1] == ' ') n--; o[n++] = '\n'; word = n; } }      // programs such as Claude Code break a long link at the edge themselves: keep it in one piece
    while (n && o[n - 1] == ' ') n--; clip_set(o, n); free(o);
}
static void word(int x, int y) {                                    // double click: everything up to the next space, across a wrapped line
    if (!ink(x, y)) return; selx0 = selx1 = x; sely0 = sely1 = y; while (selx0 ? ink(selx0 - 1, sely0) : sely0 > -sbn && joined(sely0 - 1) && ink(cols - 1, sely0 - 1)) if (selx0) selx0--; else { selx0 = cols - 1; sely0--; } while (selx1 < cols - 1 ? ink(selx1 + 1, sely1) : joined(sely1) && ink(0, sely1 + 1)) if (selx1 < cols - 1) selx1++; else { selx1 = 0; sely1++; } sel = true; all(); }
static char *picture(void) {                                         // a copied picture is pasted as the name of a file with it
    u64 n; char *p = clip_png(&n); if (!p) return 0; char *t = malloc(60); mkdir("/tmp", 01777); snprintf(t, 60, "/tmp/picture-%lu.png", now_ns() / 1000000); int f = open(t, O_WRONLY | O_CREAT | O_EXCL, 0600); if (f >= 0) { write(f, p, n); close(f); } free(p); return t; }
static void dopaste(void) { char *c = clip_get(); if (!c && !(c = picture())) return; if (paste) reply("\033[200~"); for (char *p = c; *p; p++) if (*p == '\n' && !paste) *p = '\r'; else if (*p == 27) *p = ' '; reply(c); if (paste) reply("\033[201~"); free(c); }
static void menu_do(int a);
static void key(int code, int mods, int c) {
    int id = menu_key(code, c); if (id >= 0) { if (id) menu_do(id); return; }
    if (mods & MOD_SHIFT && (code == K_PGUP || code == K_PGDN)) { view = CLAMP(view + (code == K_PGUP ? rows / 2 : -rows / 2), 0, sbn); all(); return; }
    if (code == 46 && mods & MOD_CTRL && (sel || mods & MOD_SHIFT)) { if (sel) { copysel(); sel = false; all(); } return; }    // as in Windows, plain Ctrl+C copies too while text is selected
    if ((mods & 3) == 3 && code == 47) { dopaste(); return; }
    if (view) { view = 0; all(); } if (sel) { sel = false; all(); }
    char b[16]; int m = 1 + (mods & 1) + (mods & 4 ? 2 : 0) + (mods & 2 ? 4 : 0); const char *cur1 = code == K_UP ? "A" : code == K_DOWN ? "B" : code == K_RIGHT ? "C" : code == K_LEFT ? "D" : code == K_HOME ? "H" : code == K_END ? "F" : 0;
    if (cur1) { if (m > 1) snprintf(b, 16, "\033[1;%d%s", m, cur1); else snprintf(b, 16, "\033%s%s", appcur ? "O" : "[", cur1); reply(b); return; }
    int t = code == K_INS ? 2 : code == K_DEL ? 3 : code == K_PGUP ? 5 : code == K_PGDN ? 6 : code >= 63 && code <= 68 ? (const u8[]){15, 17, 18, 19, 20, 21}[code - 63] : code == 87 ? 23 : code == 88 ? 24 : 0; if (t) { if (m > 1) snprintf(b, 16, "\033[%d;%d~", t, m); else snprintf(b, 16, "\033[%d~", t); reply(b); return; }
    if (code >= K_F1 && code <= K_F4) { snprintf(b, 16, "\033O%c", 'P' + code - K_F1); reply(b); return; }
    if (code == K_TAB && mods & 1) { reply("\033[Z"); return; } if (code == K_BS) { reply(mods & (MOD_ALT | MOD_CTRL) ? mods & MOD_ALT ? "\033\x7f" : "\x17" : "\x7f"); return; } if (c == '\n') { reply(mods & (MOD_ALT | MOD_SHIFT) ? "\033\r" : "\r"); return; } if (!c) return;
    if (mods & MOD_CTRL) { int l = c | 32; if (l >= 'a' && l <= 'z') c = l - 96; else if (c == ' ' || c == '2' || c == '@') { b[0] = 0; out(b, 1); return; } else if (c >= '[' && c <= '_') c -= 64; else if (c == '/' || c == '-') c = 31; else return; }
    int n = 0; if (mods & MOD_ALT) b[n++] = 27; n += utf8_put(b + n, c); out(b, n);
}
// --- links: http, https and www addresses in the text, also across wrapped lines. A click opens them in the browser.
static bool link_at(int x, int y, char *o, int cap) {                // sets hx0..hy1 when there is one
    hx1 = -1; if (x < 0 || x >= cols || y < -sbn || y >= rows || !ink(x, y)) return false; int a = x, ay = y, b = x, by = y, lim = 12;
    while (lim) if (a) { if (!ink(a - 1, ay)) break; a--; } else { if (ay <= -sbn || !ink(cols - 1, ay - 1)) break; ay--; a = cols - 1; lim--; }
    while (lim) if (b < cols - 1) { if (!ink(b + 1, by)) break; b++; } else { if (by + 1 >= rows || !ink(0, by + 1)) break; by++; b = 0; lim--; }
    int n = 0, len = (by - ay) * cols + b - a + 1, me = (y - ay) * cols + x - a; char *t = malloc((u64)len + 1); if (!t) return false; for (; n < len; n++) { int p = a + n; cell *r = srow(ay + p / cols); t[n] = r[p % cols].ch < 127 && r[p % cols].ch > 32 && !strchr("<>\"`", r[p % cols].ch) ? r[p % cols].ch : ' '; } t[len] = 0;
    bool ok = false; for (int k = 0; k < len && !ok; k++) { bool www = !strncmp(t + k, "www.", 4); if (!www && strncmp(t + k, "http://", 7) && strncmp(t + k, "https://", 8)) continue; if (k && ((t[k - 1] | 32) >= 'a' && (t[k - 1] | 32) <= 'z')) continue; int e = k, open = 0; for (int q = k; t[q] && t[q] != ' '; q++) { if (t[q] == '(') open++; if (t[q] == ')' && --open < 0) break; e = q + 1; }
        while (e > k && strchr(".,;:!?'*]}|", t[e - 1])) e--; if (e - k < 10 || me < k || me >= e) { if (me >= e) k = MAX(e - 1, k); continue; } ok = true; snprintf(o, cap, "%s%.*s", www ? "https://" : "", e - k, t + k); int p = a + k, z = a + e - 1; hx0 = p % cols; hy0 = ay + p / cols; hx1 = z % cols; hy1 = ay + z / cols; }
    free(t); return ok;
}
static void visit(const char *u) { char *a[] = {"open", (char *)u, 0}; launch(a); }
// --- the menu of the right mouse button
enum { A_COPY = 1, A_PASTE, A_ALL, A_OPEN, A_LINK, A_CLEAR }; static char murl[2100];
static void menu_at(int x, int y, bool link) { item m[8]; int k = 0; if (link) { m[k++] = (item){"Open link", 0, A_OPEN}; m[k++] = (item){"Copy link", 0, A_LINK}; m[k++] = (item){0}; } m[k++] = (item){"Copy", "Ctrl+Shift+C", A_COPY, .off = !sel}; m[k++] = (item){"Paste", "Ctrl+Shift+V", A_PASTE}; m[k++] = (item){"Select all", 0, A_ALL}; m[k++] = (item){0}; m[k++] = (item){"Clear", 0, A_CLEAR}; menu_show(x, y, m, k); all(); }
static void menu_do(int a) {
    if (a == A_COPY && sel) { copysel(); sel = false; } if (a == A_PASTE) dopaste(); if (a == A_OPEN) visit(murl); if (a == A_LINK) clip_set(murl, strlen(murl)); if (a == A_CLEAR) { sbn = 0; view = 0; reply("\f"); } if (a == A_ALL) { int y = rows - 1; while (y > 0) { bool any = false; for (int x = 0; x < cols; x++) any |= srow(y)[x].ch > 32; if (any) break; y--; } sel = true; selx0 = 0; sely0 = -sbn; selx1 = cols - 1; sely1 = y; } all();
}
static void mousef(int x, int y, int btn, int chg, int wh) {
    int c = CLAMP((x - 4) / cw, 0, cols - 1), r = CLAMP((y - 4) / ch, 0, rows - 1); static int lc, lr, cc = -1, cr; static u64 ct; static bool two; char b[60]; bool prog = mouse && sgrm && !(win.mods & MOD_SHIFT), down = chg && btn & chg;
    int id = menu_mouse(x, y, btn, chg); if (id >= 0) { if (!menu_open()) all(); if (id) menu_do(id); return; }
    if (chg == 2) { if (down) menu_at(x, y, link_at(c, r - view, murl, sizeof murl)); return; }
    if (prog && (wh || win.mods & MOD_ALT)) {                        // Alt hands dragging to the program
        int k = -1; bool up = false; if (wh) { for (int s = win_steps(wh, 60); s; s += s < 0 ? 1 : -1) { snprintf(b, 40, "\033[<%d;%d;%dM", s > 0 ? 64 : 65, c + 1, r + 1); reply(b); } return; } else if (chg) { k = chg == 1 ? 0 : 1; up = !down; } else if (mdrag && btn && (c != lc || r != lr)) k = 32 + (btn & 1 ? 0 : 2); lc = c; lr = r; if (k >= 0) { snprintf(b, 40, "\033[<%d;%d;%d%c", k, c + 1, r + 1, up ? 'm' : 'M'); reply(b); } return; }
    if (wh) { wh = win_steps(wh, 20); if (inalt) { for (int i = wh < 0 ? -wh : wh; i > 0; i--) reply(wh < 0 ? appcur ? "\033OB" : "\033[B" : appcur ? "\033OA" : "\033[A"); } else { int v = CLAMP(view + wh, 0, sbn); if (v != view) { view = v; all(); } } return; }
    if (chg == 1 && down) { two = c == cc && r - view == cr && now_ns() - ct < 400000000; cc = c; cr = r - view; ct = now_ns(); selecting = true; sel = false; selx0 = selx1 = c; sely0 = sely1 = r - view; all(); if (two) word(c, r - view); return; }
    if (selecting && btn & 1) { if (c == cc && r - view == cr && !sel) return; if (y < 4 && view < sbn) { view++; all(); } else if (y > win.s.h - 4 && view) { view--; all(); } if (two && c == cc && r - view == cr) return; if (c != selx1 || r - view != sely1) { selx1 = c; sely1 = r - view; sel = true; all(); } return; }
    if (chg == 1) { selecting = false; if (sel) return; if (link_at(c, r - view, murl, sizeof murl)) visit(murl); else if (prog) { snprintf(b, sizeof b, "\033[<0;%d;%dM\033[<0;%d;%dm", c + 1, r + 1, c + 1, r + 1); reply(b); } return; }      // a plain click: a link opens, anything else goes to a program that uses the mouse
    if (chg == 4) { if (down) dopaste(); return; }
    if (!btn) { static char u[2100]; int o0 = hy0 * cols + hx0, o1 = hx1 < 0 ? -1 : hy1 * cols + hx1; link_at(c, r - view, u, sizeof u); if (o1 != (hx1 < 0 ? -1 : hy1 * cols + hx1) || (hx1 >= 0 && o0 != hy0 * cols + hx0)) all(); }     // underlines the link under the mouse
}
static void onfocus(bool f) { (void)f; dirty[cy] = true; }
int main(int argc, char **argv) {
    fonts_init(); cw = glyph_w(f_mono, FS, 'M'); ch = font_height(f_mono, FS); base = font_ascent(f_mono, FS); win.icon = "term"; if (!win_open("Terminal", cw * 92 + 8, ch * 26 + 8)) return 1;
    mt = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC, 0); int id = 0, z = 0; ioctl(mt, 0x80045430, &id); ioctl(mt, 0x40045431, &z); layout();
    if (!(pid = fork())) { setsid(); char p[32]; snprintf(p, 32, "/dev/pts/%d", id); int s = open(p, O_RDWR, 0); ioctl(s, 0x540e, 0); for (int i = 0; i < 3; i++) dup2(s, i); if (s > 2) close(s); setenv("TERM", "xterm-256color"); setenv("COLORTERM", "truecolor"); char *sh[] = {"/bin/sh", 0}; int e = execvp(argc > 1 ? argv[1] : sh[0], argc > 1 ? argv + 1 : sh); dprintf(2, "%s: %s\n", argc > 1 ? argv[1] : sh[0], strerr(e)); exit(127); }
    fcntl(mt, 4, O_NONBLOCK); win.key = key; win.mouse = mousef; win.resized = layout; win.draw = full; win.focus = onfocus; static u8 b[65536];
    for (;;) {
        reply_flush(); win_flush(); struct pollfd p[2] = {{win.fd, POLLIN, 0}, {mt, POLLIN, 0}}; poll(p, 2, -1); if (p[0].revents && !win_dispatch()) return 0; reply_flush();
        if (p[1].revents) { s64 n; u64 t = now_ns(); int oy = cy; while ((n = read(mt, b, sizeof b)) > 0) { feed(b, n); if (now_ns() - t > 8000000) break; } dirty[MIN(oy, rows - 1)] = dirty[cy] = true; if (n == -EIO || n == 0) return 0; }   // draw at most ~120 times a second under load
        repaint();
    }
}
