#include "gui.h"
window win = {.fd = -1}; static bool redraw;
int desk_connect(void) { int f = SC(41, 1, 1 | O_CLOEXEC, 0, 0, 0, 0); struct { u16 f; char p[32]; } a = {1, "/run/desk"}; int r = SC(42, f, &a, 14, 0, 0, 0); if (r < 0) { close(f); return r; } return f; }
int desk_send(int fd, const msg *m, int pass) {
    struct { u64 l; int lv, ty, fd, pad; } cm = {20, 1, 1, pass, 0}; struct iovec iv = {(void *)m, sizeof *m}; struct { void *n; u64 nl; void *i; u64 il; void *c; u64 cl; u64 fl; } mh = {0, 0, &iv, 1, pass >= 0 ? &cm : 0, pass >= 0 ? 24 : 0, 0}; return SC(46, fd, &mh, 0, 0, 0, 0);
}
static bool buffer(int w, int h) {
    int f = memfd("win"); u64 n = ((u64)w * h * 4 + 4095) & ~4095ull; if (f < 0 || ftruncate(f, n) < 0) return false;
    u32 *p = mmap(0, n, 3, 1, f, 0); if ((s64)p < 0 && (s64)p > -4096) { close(f); return false; }
    if (win.map) munmap(win.map, win.maplen);
    win.map = p; win.maplen = n; win.s = surf_wrap(p, w, h, w); msg m = {.type = M_WIN, .a = w, .b = h}; strlcpy(m.s, win.title, 64); strlcpy(m.s + 64, win.icon ? win.icon : "file", 32); desk_send(win.fd, &m, f); close(f); return true;
}
bool win_open(const char *t, int w, int h) { fonts_init(); win.fd = desk_connect(); if (win.fd < 0) { dprintf(2, "no desktop: %s\n", strerr(win.fd)); return false; } strlcpy(win.title, t, 64); redraw = true; return buffer(w, h); }
void win_plain(bool on) { static bool was; if (on == was) return; was = on; msg m = {.type = M_PLAIN, .a = on}; desk_send(win.fd, &m, -1); }      // for passwords: no Telex
void win_title(const char *t) { if (!strcmp(t, win.title)) return; strlcpy(win.title, t, 64); msg m = {.type = M_TITLE}; strlcpy(m.s, t, 64); desk_send(win.fd, &m, -1); }
void win_damage(rect r) { win.dirty = rect_or(win.dirty, rect_and(r, (rect){0, 0, win.s.w, win.s.h})); }
void win_redraw(void) { redraw = true; }
void win_flush(void) {
    if (redraw && win.draw) { redraw = false; win.draw(); win.dirty = (rect){0, 0, win.s.w, win.s.h}; }
    if (win.dirty.w) { msg m = {.type = M_DAMAGE, .a = win.dirty.x, .b = win.dirty.y, .c = win.dirty.w, .d = win.dirty.h}; desk_send(win.fd, &m, -1); win.dirty = (rect){0, 0, 0, 0}; }
}
bool win_dispatch(void) {
    msg q[16]; int rw = 0, rh = 0; static int off; static char part[sizeof(msg)];
    for (;;) {
        struct pollfd p = {win.fd, POLLIN, 0}; if (poll(&p, 1, 0) <= 0) break;
        memcpy(q, part, off); s64 n = read(win.fd, (char *)q + off, sizeof q - off); if (n <= 0) return false; n += off; int k = n / sizeof(msg); off = n % sizeof(msg); memcpy(part, (char *)q + k * sizeof(msg), off);
        for (int i = 0; i < k; i++) switch (q[i].type) {
            case M_KEY: if (win.key && q[i].d) win.key(q[i].a, q[i].b, q[i].c); break;
            case M_MOUSE: win.mods = q[i].s[0]; if (win.mouse) win.mouse(q[i].a, q[i].b, q[i].c, q[i].e, q[i].d); break;
            case M_RESIZE: rw = q[i].a; rh = q[i].b; break;
            case M_FOCUS: win.focused = q[i].a; if (win.focus) win.focus(q[i].a); redraw = true; break;
            case M_CLOSE: if (win.closed) win.closed(); else exit(0); break;
        }
    }
    if (rw && (rw != win.s.w || rh != win.s.h)) { buffer(rw, rh); if (win.resized) win.resized(); redraw = true; }
    return true;
}
void win_loop(void) { for (;;) { win_flush(); struct pollfd p = {win.fd, POLLIN, 0}; poll(&p, 1, -1); if (!win_dispatch()) exit(0); } }
// One clipboard for everything: a file, replaced as a whole. In a virtual machine that offers it, the text also goes out to the host; nothing ever comes in that way.
void clip_set(const char *s, u64 n) { if (!n) return; char t[40]; snprintf(t, sizeof t, "/run/clipboard.%d", getpid()); int f = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (f < 0) return; s64 w = write(f, s, n); close(f); if (w != (s64)n) { unlink(t); return; } rename(t, "/run/clipboard"); if ((f = open("/dev/hostclip", O_WRONLY, 0)) >= 0) { write(f, s, n); close(f); } }
char *clip_get(void) { return read_file("/run/clipboard", 0); }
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
bool open_path(const char *p) {
    struct stat s; if (stat(p, &s) < 0) return false;
    const char *i = file_icon(p, s.mode); char *app = !strcmp(i, "folder") ? "files" : !strcmp(i, "image") ? "view" : (s.mode & 0111) && !strcmp(i, "term") ? (char *)p : "edit";
    char *a[] = {app, app == p ? 0 : (char *)p, 0}; launch(a); return true;
}
void fmt_size(char *b, int n, u64 v) { if (v < 1024) { snprintf(b, n, "%lu B", v); return; } int u = 0; u64 r = v; while (r >= 1024 * 1024 && u < 3) r >>= 10, u++; snprintf(b, n, "%lu.%lu %cB", r >> 10, (r & 1023) * 10 >> 10, "KMGT"[u]); }
bool button(rect r, const char *l, bool pri, bool hov) { surf *s = &win.s; round_rect(s, r, 6, pri ? hov ? 0xff6aa1ff : C_ACC : hov ? C_HOVER : C_CARD); if (!pri) round_frame(s, r, 6, C_LINE); int w = text_w(f_sans, 14, l, -1); text(s, f_sans, 14, r.x + (r.w - w) / 2, r.y + r.h / 2 + 5, pri ? 0xffffffff : C_TEXT, l); return hov; }
void icon_draw(surf *s, int x, int y, int z, const char *n) {
#define P(v) ((v) * z / 48)
    if (!strcmp(n, "drive") || !strcmp(n, "sysdrive")) { round_rect(s, (rect){x + P(4), y + P(14), P(40), P(20)}, P(5), 0xffc3cad6); round_rect(s, (rect){x + P(4), y + P(25), P(40), P(9)}, P(4), 0xff8b95a7); fill(s, (rect){x + P(4), y + P(24), P(40), P(4)}, 0xffa7b0c0); round_rect(s, (rect){x + P(34), y + P(28), P(5), MAX(P(3), 2)}, 1, 0xff5fe08a); if (*n == 's') { round_rect(s, (rect){x + P(8), y + P(8), P(14), P(14)}, P(4), 0xff4c8dff); text(s, f_bold, MAX(P(11), 6), x + P(11), y + P(19), 0xffffffff, "C"); } return; }
    if (!strcmp(n, "wifi")) { for (int i = 0; i < 4; i++) round_rect(s, (rect){x + P(6 + i * 10), y + P(32 - i * 8), P(7), P(9 + i * 8)}, 1, 0xff4c8dff); return; }
    if (!strcmp(n, "desktop")) { round_rect(s, (rect){x + P(4), y + P(8), P(40), P(27)}, P(4), 0xff39414f); round_rect(s, (rect){x + P(7), y + P(11), P(34), P(21)}, P(2), 0xff4c8dff); fill(s, (rect){x + P(7), y + P(28), P(34), P(4)}, 0xff2f6fd6); fill(s, (rect){x + P(21), y + P(35), P(6), P(5)}, 0xff8b95a7); round_rect(s, (rect){x + P(14), y + P(39), P(20), P(3)}, 1, 0xff8b95a7); return; }
    if (!strcmp(n, "tasks")) { round_rect(s, (rect){x + P(4), y + P(6), P(40), P(36)}, P(7), 0xff1f3a34); round_frame(s, (rect){x + P(4), y + P(6), P(40), P(36)}, P(7), 0xff3f8f74); static const s8 q[7][2] = {{9, 27}, {15, 27}, {19, 15}, {25, 35}, {29, 21}, {32, 27}, {39, 27}}; for (int i = 0; i < 6; i++) line(s, x + P(q[i][0]), y + P(q[i][1]), x + P(q[i + 1][0]), y + P(q[i + 1][1]), z / 18.f, 0xff5fe0a8); return; }
    if (!strcmp(n, "claude")) { round_rect(s, (rect){x + P(4), y + P(4), P(40), P(40)}, P(10), 0xffd97757); float c = z / 2.f; static const s8 d[6][2] = {{0, 12}, {10, 6}, {10, -6}, {0, -12}, {-10, -6}, {-10, 6}}; for (int i = 0; i < 6; i++) line(s, x + c, y + c, x + c + d[i][0] * z / 48.f, y + c + d[i][1] * z / 48.f, z / 13.f, 0xffffffff); return; }
    if (!strcmp(n, "search")) { float c = z * .42f, r = z * .24f, px = x + c + r, py = y + c; static const s8 d[12][2] = {{87, 50}, {50, 87}, {0, 100}, {-50, 87}, {-87, 50}, {-100, 0}, {-87, -50}, {-50, -87}, {0, -100}, {50, -87}, {87, -50}, {100, 0}}; for (int i = 0; i < 12; i++) { float qx = x + c + r * d[i][0] / 100, qy = y + c + r * d[i][1] / 100; line(s, px, py, qx, qy, z / 13.f, C_DIM); px = qx; py = qy; } line(s, x + c + r * .75f, y + c + r * .75f, x + z * .8f, y + z * .8f, z / 11.f, C_DIM); return; }
    if (!strcmp(n, "folder")) {
        round_rect(s, (rect){x + P(4), y + P(8), P(20), P(12)}, P(4), 0xff2f6fd6); round_rect(s, (rect){x + P(4), y + P(12), P(40), P(28)}, P(4), 0xff3a7de8); round_rect(s, (rect){x + P(4), y + P(17), P(40), P(23)}, P(4), 0xff62a0ff);
    } else if (!strcmp(n, "file") || !strcmp(n, "text") || !strcmp(n, "image")) {
        round_rect(s, (rect){x + P(9), y + P(4), P(30), P(40)}, P(4), 0xffeef1f6);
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
