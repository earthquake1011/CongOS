#include "gui.h"
// win.s is private: a program draws there, and win_flush() copies what has changed into the memory that the desktop reads. So nobody ever sees a half-drawn window.
window win = {.fd = -1}; static bool redraw, fresh; static rect overs[200]; static int novers, omx = -1, omy = -1;
int desk_connect(void) { int f = SC(41, 1, 1 | O_CLOEXEC, 0, 0, 0, 0); struct { u16 f; char p[32]; } a = {1, "/run/desk"}; int r = SC(42, f, &a, 14, 0, 0, 0); if (r < 0) { close(f); return r; } return f; }
int desk_send(int fd, const msg *m, int pass) {
    struct { u64 l; int lv, ty, fd, pad; } cm = {20, 1, 1, pass, 0}; struct iovec iv = {(void *)m, sizeof *m}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } mh = {0, 0, &iv, 1, pass >= 0 ? &cm : 0, pass >= 0 ? 24 : 0, 0}; return SC(46, fd, &mh, 0, 0, 0, 0);
}
static bool buffer(int w, int h) {
    int f = memfd("win"); u64 n = ((u64)w * h * 4 + 4095) & ~4095ull; if (f < 0 || ftruncate(f, n) < 0) return false;
    u32 *p = mmap(0, n, 3, 1, f, 0); if ((s64)p < 0 && (s64)p > -4096) { close(f); return false; }
    if (win.map) munmap(win.map, win.maplen);
    win.map = p; win.maplen = n; fresh = true; free(win.s.px); win.s = surf_new(w, h); memset(win.s.px, 0, (u64)w * h * 4); msg m = {.type = M_WIN, .a = w, .b = h, .c = win.desk, .d = win.flags}; strlcpy(m.s, win.title, 64); strlcpy(m.s + 64, win.icon ? win.icon : "file", 32); desk_send(win.fd, &m, f); close(f); return true;
}
static const char *opened; bool win_open(const char *t, int w, int h) { fonts_init(); look_load(); opened = t; t = T(t); win.fd = desk_connect(); if (win.fd < 0) { dprintf(2, "no desktop: %s\n", strerr(win.fd)); return false; } strlcpy(win.title, t, 64); redraw = true; return buffer(w, h); }
void win_plain(bool on) { static bool was; if (on == was) return; was = on; msg m = {.type = M_PLAIN, .a = on}; desk_send(win.fd, &m, -1); }      // for passwords: no Telex
void win_title(const char *t) { if (!strcmp(t, win.title)) return; strlcpy(win.title, t, 64); msg m = {.type = M_TITLE}; strlcpy(m.s, t, 64); desk_send(win.fd, &m, -1); }
void win_damage(rect r) { win.dirty = rect_or(win.dirty, rect_and(r, (rect){0, 0, win.s.w, win.s.h})); }
void win_redraw(void) { redraw = true; }
// hover() tells whether the mouse is on r, and remembers r; hover_moved() then knows whether a movement changed anything that was drawn.
bool hover(rect r) { if (novers < NELEM(overs)) overs[novers++] = r; return rect_has(r, omx, omy); }
bool hover_moved(int x, int y) { bool c = novers == NELEM(overs); for (int i = 0; i < novers && !c; i++) c = rect_has(overs[i], x, y) != rect_has(overs[i], omx, omy); omx = x; omy = y; return c; }
static void changed(int y0, int y1, int x0, int x1) { msg m = {.type = M_DAMAGE, .a = x0, .b = y0, .c = x1 - x0, .d = y1 - y0}; desk_send(win.fd, &m, -1); }
void win_flush(void) {
    if (redraw && win.draw) { redraw = false; novers = 0; win.draw(); win.dirty = (rect){0, 0, win.s.w, win.s.h}; } rect d = win.dirty; if (!d.w) return; win.dirty = (rect){0, 0, 0, 0}; u32 *to = win.map; int W = win.s.w;
    if (fresh) { fresh = false; memcpy(to, win.s.px, (u64)W * win.s.h * 4); changed(0, win.s.h, 0, W); return; }
    int y0 = -1, y1 = 0, x0 = 0, x1 = 0; for (int y = d.y; y < d.y + d.h; y++) {
        const u32 *a = win.s.px + (s64)y * W; u32 *b = to + (s64)y * W, o = 0; for (int x = d.x; x < d.x + d.w; x++) o |= a[x] ^ b[x]; if (!o) continue; int l = d.x, r = d.x + d.w; while (a[l] == b[l]) l++; while (a[r - 1] == b[r - 1]) r--; memcpy(b + l, a + l, (r - l) * 4);
        if (y0 >= 0 && y - y1 > 24) { changed(y0, y1, x0, x1); y0 = -1; } if (y0 < 0) { y0 = y; x0 = l; x1 = r; } y1 = y + 1; x0 = MIN(x0, l); x1 = MAX(x1, r); }      // far apart: two messages
    if (y0 >= 0) changed(y0, y1, x0, x1);
}
bool win_dispatch(void) {
    msg q[16]; int rw = 0, rh = 0; static int off; static char part[sizeof(msg)];
    for (;;) {
        struct pollfd p = {win.fd, POLLIN, 0}; if (poll(&p, 1, 0) <= 0) break;
        memcpy(q, part, off); s64 n = read(win.fd, (char *)q + off, sizeof q - off); if (n <= 0) return false; n += off; int k = n / sizeof(msg); off = n % sizeof(msg); memcpy(part, (char *)q + k * sizeof(msg), off);
        for (int i = 0; i < k; i++) switch (q[i].type) {
            case M_KEY: if (win.key && q[i].d) win.key(q[i].a, q[i].b, q[i].c); break;
            case M_MOUSE: win.mods = q[i].s[0]; if (win.mouse) win.mouse(q[i].a, q[i].b, q[i].c, q[i].e, q[i].d * 60); break;
            case M_SCROLL: { static int rest; win.mods = q[i].s[0]; rest += q[i].d; int k = rest / 2; rest -= k * 2; if (k && win.mouse) win.mouse(q[i].a, q[i].b, q[i].c, 0, k); break; }
            case M_DROP: if (win.drop) win.drop(q[i].a, q[i].b, q[i].c); break;
            case M_RESIZE: rw = q[i].a; rh = q[i].b; break;
            case M_FOCUS: win.focused = q[i].a; if (win.focus) win.focus(q[i].a); redraw = true; break;
            case M_LOOK: { bool own = !strcmp(win.title, T(opened)); look_load(); if (own) win_title(T(opened)); if (win.looked) win.looked(); redraw = true; break; }
            case M_CLOSE: if (win.closed) win.closed(); else exit(0); break;
        }
    }
    if (rw && (rw != win.s.w || rh != win.s.h)) { buffer(rw, rh); if (win.resized) win.resized(); redraw = true; }
    return true;
}
int win_steps(int w, int per) { static int rest; if ((w > 0) != (rest > 0)) rest = 0; rest += w; int k = rest / per; rest -= k * per; return k; }
void win_loop(void) { for (;;) { win_flush(); struct pollfd p = {win.fd, POLLIN, 0}; poll(&p, 1, -1); if (!win_dispatch()) exit(0); } }
// One clipboard for everything: a file, replaced as a whole. In a virtual machine that offers it, the text also goes out to the host; nothing ever comes in that way.
// Text or one PNG picture; programs that want text find nothing while a picture is there.
void clip_png_set(const void *p, u64 n) { char t[40]; snprintf(t, sizeof t, "/run/clipboard.%d", getpid()); int f = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (f < 0) return; s64 w = write(f, p, n); close(f); if (w != (s64)n) unlink(t); else rename(t, "/run/clipboard"); }
void clip_set(const char *s, u64 n) { if (!n) return; clip_png_set(s, n); int f; if ((f = open("/dev/hostclip", O_WRONLY, 0)) >= 0) { write(f, s, n); close(f); } }
char *clip_png(u64 *n) { char *t = read_file("/run/clipboard", n); if (t && *n > 8 && !memcmp(t, "\x89PNG", 4)) return t; free(t); return 0; }
char *clip_get(void) { u64 n; char *t = read_file("/run/clipboard", &n); if (t && n > 8 && !memcmp(t, "\x89PNG", 4)) { free(t); return 0; } return t; }
int launch(char *const *argv) { int p = fork(); if (!p) { if (fork()) exit(0); setsid(); SC(436, 3, ~0u, 0, 0, 0, 0); execvp(argv[0], (char **)argv); exit(127); } waitpid(p, 0, 0); return p; }
#define CONF "/root/.config/desk"
void conf_get(const char *k, char *o, int cap) { *o = 0; char *t = read_file(CONF, 0); if (!t) return; int n = strlen(k); for (char *l = t; *l;) { char *e = strchr(l, '\n'); if (e) *e = 0; if (!strncmp(l, k, n) && l[n] == '=') strlcpy(o, l + n + 1, cap); if (!e) break; l = e + 1; } free(t); }
void conf_set(const char *k, const char *v) {
    char *t = read_file(CONF, 0); mkdir("/root/.config", 0755); int f = open(CONF ".new", O_WRONLY | O_CREAT | O_TRUNC, 0644), n = strlen(k); if (f < 0) return;
    for (char *l = t; l && *l;) { char *e = strchr(l, '\n'); if (e) *e = 0; if (strncmp(l, k, n) || l[n] != '=') dprintf(f, "%s\n", l); if (!e) break; l = e + 1; }
    dprintf(f, "%s=%s\n", k, v); close(f); rename(CONF ".new", CONF); free(t);
}
static bool ext(const char *n, const char *list) { const char *d = strrchr(n, '.'); if (!d) return false; char b[16]; int i = 0; for (d++; *d && i < 14; d++) b[i++] = *d >= 'A' && *d <= 'Z' ? *d + 32 : *d; b[i++] = ' '; b[i] = 0; return strstr(list, b) != 0; }
const char *file_icon(const char *n, u32 mode) { if ((mode & S_MT) == S_DIR) return "folder"; if (ext(n, "png jpg jpeg bmp ")) return "image"; if (ext(n, "txt md c h sh py js ts json html css conf log ")) return "text"; return mode & 0111 ? "term" : "file"; }
static bool contains(const char *p, const char *what) { int f = open(p, O_RDONLY, 0), k = strlen(what); if (f < 0) return false; static char b[65536 + 64]; s64 n; int keep = 0; bool y = false; while (!y && (n = read(f, b + keep, 65536)) > 0) { n += keep; for (s64 i = 0; i + k <= n && !y; i++) y = b[i] == *what && !memcmp(b + i, what, k); keep = MIN(n, k); memmove(b, b + n - keep, keep); } close(f); return y; }
bool open_path(const char *p) {                                      // folders, pictures, text and web pages in their application; programs run, those without a window of their own in a terminal
    struct stat s; if (stat(p, &s) < 0) return false; const char *i = file_icon(p, s.mode); char *a[6] = {"edit", (char *)p, 0};
    if (!strcmp(i, "folder")) a[0] = "files"; else if (!strcmp(i, "image")) a[0] = "view"; else if (ext(p, "html htm pdf mp4 webm mkv mp3 ogg flac svg ")) { a[0] = "open"; a[1] = "-b"; a[2] = (char *)p; a[3] = 0; } else if (ext(p, "wav ")) a[0] = "play";
    else if (s.mode & 0111 && !strcmp(i, "term")) { char h[4] = {0}; int f = open(p, O_RDONLY, 0); if (f >= 0) { read(f, h, 4); close(f); } bool elf = !memcmp(h, "\177ELF", 4); if (elf && contains(p, "/run/desk")) { a[0] = (char *)p; a[1] = 0; } else if (elf || (h[0] == '#' && h[1] == '!')) { setenv("CONGOS_RUN", p); a[0] = "term"; a[1] = "sh"; a[2] = "-c"; a[3] = "\"$CONGOS_RUN\"; echo; exec sh"; a[4] = 0; } }
    launch(a); return true;
}
bool wallpaper_set(const char *p) { surf i; msg m = {.type = M_WALLPAPER}; if (strlen(p) >= sizeof m.s || !image_load(p, &i)) return false; free(i.px); strlcpy(m.s, p, sizeof m.s); return desk_send(win.fd, &m, -1) >= 0; }
void notify(const char *title, const char *txt, const char *icon) { int f = desk_connect(); if (f < 0) return; msg m = {.type = M_NOTE}; strlcpy(m.s, title, 64); strlcpy(m.s + 64, txt, 136); strlcpy(m.s + 200, icon, 32); desk_send(f, &m, -1); close(f); }      // the desktop shows it for a few seconds
static void knob(surf *s, rect r, u32 c, bool hot) {                // a button without its text; c: its color, 0 for a plain one
    if (look.buttons != 1) { round_rect(s, r, 6, c ? c : hot ? C_HOVER : C_CARD); if (c && hot) round_rect(s, r, 6, 0x28ffffff); if (!c) round_frame(s, r, 6, C_LINE); return; }
    round_rect(s, r, 5, c ? c : 0xfff0f4f9); if (hot) round_rect(s, r, 5, c ? 0x30ffffff : SEE(C_ACC, 0x38)); for (int y = 2; y < r.h - 2; y++) fill(s, (rect){r.x + 2, r.y + y, r.w - 4, 1}, y < r.h / 2 ? SEE(0xffffff, c ? 0x70 - y * 3 : 0xb0) : SEE(0, 0x06 + (y - r.h / 2))); if (hot) gleam(s, r, 5, r.x + r.w / 2, r.y + r.h, r.w * 2 / 3, 0xd8f6ff, 150);
    round_frame(s, (rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2}, 4, 0xb0ffffff); round_frame(s, r, 5, hot ? C_ACC : 0x90506478); }
// --- menu
static item mi[24]; static int mn, mh, mpx, mpy; static rect mr, mz; static surf mbg; static bool mhave, msame;      // mz: the menu with its shadow; mbg: what is below it; msame: only the menu itself has changed
 static int ih(const item *t) { return t->label ? 28 : 9; }
bool menu_open(void) { return mn; }
void menu_show(int x, int y, const item *it, int n) {
    mn = MIN(n, NELEM(mi)); mh = -1; int w = 0, h = 10; for (int i = 0; i < mn; i++) { mi[i] = it[i]; mi[i].label = T(it[i].label); h += ih(&mi[i]); if (mi[i].label) w = MAX(w, text_w(f_sans, 14, mi[i].label, -1) + (mi[i].key ? text_w(f_sans, 12, mi[i].key, -1) + 30 : 0)); }
    mr = (rect){0, 0, w + 56, h}; mr.x = x + mr.w > win.s.w ? MAX(x - mr.w, 0) : x; mr.y = y + h > win.s.h ? MAX(win.s.h - h - 2, 0) : y; mz = rect_and((rect){mr.x - 24, mr.y - 24, mr.w + 48, mr.h + 48}, (rect){0, 0, win.s.w, win.s.h}); mhave = false; mpx = x; mpy = y;
}
static int mat(int x, int y) { int t = mr.y + 5; if (!rect_has(mr, x, y)) return -1; for (int i = 0; i < mn; i++) { int h = ih(&mi[i]); if (y >= t && y < t + h) return mi[i].label && !mi[i].off ? i : -1; t += h; } return -1; }
void menu_paint(void) {
    if (!mn) return; surf *s = &win.s; rect whole = s->clip, f = rect_and(whole, mz); if (!mhave) { free(mbg.px); mbg = surf_new(mz.w, mz.h); f = mz; } if (!mhave || !msame) blit(&mbg, f.x - mz.x, f.y - mz.y, s, f); mhave = true; msame = false;
    s->clip = rect_and(mz, (rect){0, 0, s->w, s->h}); blit(s, mz.x, mz.y, &mbg, (rect){0, 0, mz.w, mz.h}); shadow(s, mr, 20, look.light ? 110 : 160); glassy(s, mr, look.rad, POP(0)); int t = mr.y + 5;
    for (int i = 0; i < mn; i++) { item *k = &mi[i]; if (!k->label) { fill(s, (rect){mr.x + 10, t + 4, mr.w - 20, 1}, HI(0x24)); if (look.light) fill(s, (rect){mr.x + 10, t + 5, mr.w - 20, 1}, 0x80ffffff); t += 9; continue; } bool h = i == mh; if (h) plate(s, (rect){mr.x + 4, t, mr.w - 8, 28}, 5, 255, mpx, mpy); if (k->mark) round_rect(s, (rect){mr.x + 13, t + 11, 6, 6}, 3, C_ACC);
        text(s, f_sans, 14, mr.x + 28, t + 19, k->off ? SEE(C_TEXT, 0x70) : C_TEXT, k->label); if (k->key) text(s, f_sans, 12, mr.x + mr.w - 14 - text_w(f_sans, 12, k->key, -1), t + 19, SEE(C_TEXT, k->off ? 0x60 : 0xb0), k->key); t += 28; }
    s->clip = whole; win_damage(mz);
}
int menu_mouse(int x, int y, int btn, int chg) { if (!mn) return -1; int h = mat(x, y); mpx = x; mpy = y; if (h != mh || h >= 0) { mh = h; msame = true; menu_paint(); } if (!(chg && btn & chg)) return 0; if (h < 0 && rect_has(mr, x, y)) return 0; mn = 0; win_redraw(); return h >= 0 ? mi[h].id : 0; }
int menu_key(int c, int ch) { if (!mn) return -1; if (c == K_ESC) { mn = 0; win_redraw(); return 0; } if (c == K_DOWN || c == K_UP) { for (int k = 0; k < mn; k++) { mh = (mh + (c == K_DOWN ? 1 : mh < 0 ? mn : mn - 1) + (mh < 0 && c == K_DOWN ? 0 : 0) + mn) % mn; if (mi[mh].label && !mi[mh].off) break; } msame = true; mpx = mr.x + mr.w / 2; mpy = mr.y + mr.h; menu_paint(); return 0; } if (ch == '\n' && mh >= 0) { int id = mi[mh].id; mn = 0; win_redraw(); return id; } return 0; }
// --- question
static char qt[200], qx[1200]; static const char *qy; static bool qd, qon; static int qh = 1;                                             // qh: the button Enter presses, 0 = yes
void ask_show(const char *title, const char *txt, const char *yes, bool danger) { strlcpy(qt, title, sizeof qt); strlcpy(qx, txt, sizeof qx); qy = yes; qd = danger; qon = true; qh = yes ? 0 : 1; win_redraw(); }
static int qlines(void) { int n = 1; for (char *p = qx; *p; p++) n += *p == '\n'; return n; }
static rect qr(void) { int w = MAX(text_w(f_bold, 16, qt, -1), 300); char b[1200]; strlcpy(b, qx, sizeof b); for (char *l = b; l;) { char *e = strchr(l, '\n'); if (e) *e++ = 0; w = MAX(w, text_w(f_sans, 14, l, -1)); l = e; } w = MIN(w + 48, win.s.w - 20); int h = 104 + qlines() * 20; return (rect){(win.s.w - w) / 2, MAX((win.s.h - h) / 2 - 20, 4), w, h}; }
static rect qb(int i) { rect r = qr(); return (rect){r.x + r.w - 20 - 104 * (2 - i) + 8, r.y + r.h - 48, 96, 32}; }
void ask_paint(void) {
    if (!qon) return; surf *s = &win.s; rect r = qr(); fill(s, (rect){0, 0, s->w, s->h}, 0x40000000); shadow(s, r, 28, 170); glassy(s, r, look.rad, SEE(look.pop, sheer ? 0xc0 : 255)); surf c = surf_clip(*s, (rect){r.x + 16, r.y, r.w - 32, r.h}); text(&c, f_bold, 16, r.x + 24, r.y + 34, C_TEXT, qt);
    char b[1200]; strlcpy(b, qx, sizeof b); int y = r.y + 60; for (char *l = b; l; y += 20) { char *e = strchr(l, '\n'); if (e) *e++ = 0; text(&c, f_sans, 14, r.x + 24, y, C_DIM, l); l = e; }
    for (int i = qy ? 0 : 1; i < 2; i++) { rect k = qb(i); knob(s, k, i ? 0 : qd ? C_RED : C_ACC, qh == i); if (qh == i) halo(s, k, 6, 1, 1.5f, 6, i ? SEE(C_TEXT, 0xa0) : qd ? C_RED : C_ACC); const char *t = T(i ? qy ? "Cancel" : "OK" : qy); text(s, f_sans, 14, k.x + (k.w - text_w(f_sans, 14, t, -1)) / 2, k.y + 21, i ? C_TEXT : 0xffffffff, t); }
}
int ask_mouse(int x, int y, int btn, int chg) { if (!qon) return -1; int h = qy && rect_has(qb(0), x, y) ? 0 : rect_has(qb(1), x, y) ? 1 : -1; if (h >= 0 && h != qh) { qh = h; win_redraw(); } if (chg == 1 && btn & 1 && h >= 0) { qon = false; win_redraw(); return h + 1; } return 0; }
int ask_key(int c, int ch) { if (!qon) return -1; if (c == K_ESC) { qon = false; win_redraw(); return 2; } if (c == K_LEFT || c == K_RIGHT || c == K_TAB) { if (qy) qh = !qh; win_redraw(); return 0; } if (ch == '\n') { qon = false; win_redraw(); return qh + 1; } return 0; }
void fmt_size(char *b, int n, u64 v) { if (v < 1024) { snprintf(b, n, "%lu B", v); return; } int u = 0; u64 r = v; while (r >= 1024 * 1024 && u < 3) r >>= 10, u++; snprintf(b, n, "%lu.%lu %cB", r >> 10, (r & 1023) * 10 >> 10, "KMGT"[u]); }
bool button(rect r, const char *l, bool pri, bool hov) { surf *s = &win.s; l = T(l); knob(s, r, pri ? C_ACC : 0, hov); int w = text_w(f_sans, 14, l, -1); text(s, f_sans, 14, r.x + (r.w - w) / 2, r.y + r.h / 2 + 5, pri ? 0xffffffff : C_TEXT, l); return hov; }
void icon_draw(surf *s, int x, int y, int z, const char *n) {
#define P(v) ((v) * z / 48)
    if (!strcmp(n, "drive") || !strcmp(n, "sysdrive")) { round_rect(s, (rect){x + P(4), y + P(14), P(40), P(20)}, P(5), 0xffc3cad6); round_rect(s, (rect){x + P(4), y + P(25), P(40), P(9)}, P(4), 0xff8b95a7); fill(s, (rect){x + P(4), y + P(24), P(40), P(4)}, 0xffa7b0c0); round_rect(s, (rect){x + P(34), y + P(28), P(5), MAX(P(3), 2)}, 1, 0xff5fe08a); if (*n == 's') { round_rect(s, (rect){x + P(8), y + P(8), P(14), P(14)}, P(4), 0xff4c8dff); text(s, f_bold, MAX(P(11), 6), x + P(11), y + P(19), 0xffffffff, "C"); } return; }
    if (!strncmp(n, "trash", 5)) { u32 c = 0xffb9c2d0; round_rect(s, (rect){x + P(19), y + P(4), P(10), P(6)}, P(2), c); round_rect(s, (rect){x + P(7), y + P(8), P(34), P(5)}, P(2), c); round_rect(s, (rect){x + P(10), y + P(15), P(28), P(29)}, P(4), 0xff5b87c7); if (n[5]) { round_rect(s, (rect){x + P(13), y + P(12), P(12), P(10)}, P(2), 0xffeef1f6); round_rect(s, (rect){x + P(23), y + P(13), P(12), P(9)}, P(2), 0xffd6dce6); round_rect(s, (rect){x + P(10), y + P(18), P(28), P(26)}, P(4), 0xff5b87c7); } for (int i = 0; i < 3; i++) round_rect(s, (rect){x + P(16 + i * 7), y + P(22), MAX(P(2), 1), P(16)}, 1, 0xffcfe0ff); return; }
    if (!strcmp(n, "wifi")) { for (int i = 0; i < 4; i++) round_rect(s, (rect){x + P(6 + i * 10), y + P(32 - i * 8), P(7), P(9 + i * 8)}, 1, 0xff4c8dff); return; }
    if (!strcmp(n, "desktop")) { round_rect(s, (rect){x + P(4), y + P(8), P(40), P(27)}, P(4), 0xff39414f); round_rect(s, (rect){x + P(7), y + P(11), P(34), P(21)}, P(2), 0xff4c8dff); fill(s, (rect){x + P(7), y + P(28), P(34), P(4)}, 0xff2f6fd6); fill(s, (rect){x + P(21), y + P(35), P(6), P(5)}, 0xff8b95a7); round_rect(s, (rect){x + P(14), y + P(39), P(20), P(3)}, 1, 0xff8b95a7); return; }
    if (!strcmp(n, "tasks")) { round_rect(s, (rect){x + P(4), y + P(6), P(40), P(36)}, P(7), 0xff1f3a34); round_frame(s, (rect){x + P(4), y + P(6), P(40), P(36)}, P(7), 0xff3f8f74); static const s8 q[7][2] = {{9, 27}, {15, 27}, {19, 15}, {25, 35}, {29, 21}, {32, 27}, {39, 27}}; for (int i = 0; i < 6; i++) line(s, x + P(q[i][0]), y + P(q[i][1]), x + P(q[i + 1][0]), y + P(q[i + 1][1]), z / 18.f, 0xff5fe0a8); return; }
    if (!strcmp(n, "theme")) { static const u32 k[] = {0xffff5f57, 0xfffebc2e, 0xff34c759, 0xff4c8dff}; round_rect(s, (rect){x + P(5), y + P(5), P(38), P(38)}, P(19), 0xffeef1f6); if (look.light) round_frame(s, (rect){x + P(5), y + P(5), P(38), P(38)}, P(19), 0xffa9b4c6); for (int i = 0; i < 4; i++) round_rect(s, (rect){x + P(i & 1 ? 26 : 12), y + P(i & 2 ? 26 : 12), P(10), P(10)}, P(5), k[i]); return; }
    if (!strcmp(n, "shot")) { round_rect(s, (rect){x + P(4), y + P(4), P(40), P(40)}, P(10), 0xff7a5cf0); for (int i = 0; i < 4; i++) { int l = i & 1, t = i >> 1, X = x + P(l ? 36 : 12), Y = y + P(t ? 36 : 12); line(s, X, Y, X + P(l ? -8 : 8), Y, z / 15.f, 0xffffffff); line(s, X, Y, X, Y + P(t ? -8 : 8), z / 15.f, 0xffffffff); } round_rect(s, (rect){x + P(20), y + P(20), P(9), P(9)}, P(4), 0xffffffff); return; }
    if (!strcmp(n, "claude")) { round_rect(s, (rect){x + P(4), y + P(4), P(40), P(40)}, P(10), 0xffd97757); float c = z / 2.f; static const s8 d[6][2] = {{0, 12}, {10, 6}, {10, -6}, {0, -12}, {-10, -6}, {-10, 6}}; for (int i = 0; i < 6; i++) line(s, x + c, y + c, x + c + d[i][0] * z / 48.f, y + c + d[i][1] * z / 48.f, z / 13.f, 0xffffffff); return; }
    if (!strcmp(n, "search")) { float c = z * .42f, r = z * .24f, px = x + c + r, py = y + c; static const s8 d[12][2] = {{87, 50}, {50, 87}, {0, 100}, {-50, 87}, {-87, 50}, {-100, 0}, {-87, -50}, {-50, -87}, {0, -100}, {50, -87}, {87, -50}, {100, 0}}; for (int i = 0; i < 12; i++) { float qx = x + c + r * d[i][0] / 100, qy = y + c + r * d[i][1] / 100; line(s, px, py, qx, qy, z / 13.f, C_DIM); px = qx; py = qy; } line(s, x + c + r * .75f, y + c + r * .75f, x + z * .8f, y + z * .8f, z / 11.f, C_DIM); return; }
    if (!strcmp(n, "folder")) {
        round_rect(s, (rect){x + P(4), y + P(8), P(20), P(12)}, P(4), 0xff2f6fd6); round_rect(s, (rect){x + P(4), y + P(12), P(40), P(28)}, P(4), 0xff3a7de8); round_rect(s, (rect){x + P(4), y + P(17), P(40), P(23)}, P(4), 0xff62a0ff);
    } else if (!strcmp(n, "file") || !strcmp(n, "text") || !strcmp(n, "image")) {
        round_rect(s, (rect){x + P(9), y + P(4), P(30), P(40)}, P(4), 0xffeef1f6); if (look.light) round_frame(s, (rect){x + P(9), y + P(4), P(30), P(40)}, P(4), 0xffa9b4c6);
        if (*n == 't') for (int i = 0; i < 5; i++) round_rect(s, (rect){x + P(14), y + P(12 + i * 6), P(i == 4 ? 12 : 20), MAX(P(2), 1)}, 1, 0xff8d98ab);
        if (*n == 'i') { round_rect(s, (rect){x + P(13), y + P(12), P(22), P(22)}, P(2), 0xff7fc7ff); round_rect(s, (rect){x + P(27), y + P(15), P(5), P(5)}, P(3), 0xffffd75e); for (int i = 0; i < P(10); i++) fill(s, (rect){x + P(22) - i, y + P(24) + i, 2 * i + 1 - MAX(0, i - P(9)), 1}, 0xff3f9b5b); }
    } else if (!strcmp(n, "term")) { round_rect(s, (rect){x + P(4), y + P(7), P(40), P(34)}, P(6), 0xff10131a); round_frame(s, (rect){x + P(4), y + P(7), P(40), P(34)}, P(6), 0xff5a6478); line(s, x + P(12), y + P(17), x + P(19), y + P(23), z / 14.f, 0xff5fe08a); line(s, x + P(19), y + P(23), x + P(12), y + P(29), z / 14.f, 0xff5fe08a); line(s, x + P(23), y + P(30), x + P(33), y + P(30), z / 14.f, 0xffe6e9ef); }
    else if (!strcmp(n, "gear")) { round_rect(s, (rect){x + P(4), y + P(4), P(40), P(40)}, P(10), 0xff5d6677); float c = z / 2.f; static const s8 d[8][2] = {{10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7}, {0, -10}, {7, -7}}; for (int i = 0; i < 8; i++) line(s, x + c, y + c, x + c + d[i][0] * z / 38.f, y + c + d[i][1] * z / 38.f, z / 9.f, 0xffeef1f6); round_rect(s, (rect){x + P(15), y + P(15), P(18), P(18)}, P(9), 0xffeef1f6); round_rect(s, (rect){x + P(20), y + P(20), P(8), P(8)}, P(4), 0xff5d6677); }
    else if (!strcmp(n, "edit")) { round_rect(s, (rect){x + P(6), y + P(5), P(34), P(38)}, P(5), 0xfffff3cf); for (int i = 0; i < 4; i++) round_rect(s, (rect){x + P(12), y + P(13 + i * 6), P(20), MAX(P(2), 1)}, 1, 0xffc9b27a); line(s, x + P(24), y + P(36), x + P(41), y + P(17), z / 9.f, 0xffff8a3d); }
    else if (!strcmp(n, "globe")) { round_rect(s, (rect){x + P(5), y + P(5), P(38), P(38)}, P(19), 0xff3a7de8); round_frame(s, (rect){x + P(15), y + P(5), P(18), P(38)}, P(9), 0xffffffff); fill(s, (rect){x + P(6), y + P(24), P(36), 1}, 0xffffffff); fill(s, (rect){x + P(9), y + P(15), P(30), 1}, 0xffffffff); fill(s, (rect){x + P(9), y + P(33), P(30), 1}, 0xffffffff); }
    else if (!strcmp(n, "power")) { round_frame(s, (rect){x + P(10), y + P(11), P(28), P(28)}, P(14), C_TEXT); fill(s, (rect){x + P(19), y + P(8), P(10), P(8)}, C_PANEL); line(s, x + P(24), y + P(7), x + P(24), y + P(22), z / 14.f, C_TEXT); }
}

void path_show(const char *p, char *o, int cap) { char d = 'A'; if ((p[1] == 'D' || p[1] == 'E') && (!p[2] || p[2] == '/')) { d = p[1]; p += 2; } int n = snprintf(o, cap, "%c:", d); for (; *p && n + 6 < cap; p++) if (*p == '/') { if (p[1]) n += snprintf(o + n, cap - n, " › "); } else { o[n++] = *p; o[n] = 0; } }
void disk_usage(u64 *t, u64 *a) { u64 s[15] = {0}; SC(137, "/", s, 0, 0, 0, 0); *t = s[2] * 4096; *a = s[3] * 4096; }
