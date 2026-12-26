// File manager. With --desktop it also draws the icons on the wallpaper, so that mouse and keys do the same in both places.
// Deleted files go to the Recycle Bin, in the folder other Linux programs use for it too. Long copies run in a child process: the window never waits.
#include "../lib/gui.h"
#define TRASH "/root/.local/share/Trash"
#define CLIP "/run/files.clip"                                       // "cut" or "copy", then one path per line; /run/drag looks the same
#define POSN "/root/.config/desktop"
typedef struct { char name[256], file[256]; u32 mode; s64 size; u64 mtime; bool sel, was, cut, bin; int gx, gy; } ent;      // file: its name on the disk, which differs in the Recycle Bin
static ent *e; static int n, cap, cur = -1, anchor = -1, hov = -1, top, sortk; static char cwd[1024], hist[32][1024], note[200]; static int nh; static bool desk, drives, bin; static u64 dtot, dfree; static surf wall;
static int mx, my, px, py, lasti = -1, defer = -1; static u64 lastc; static bool band, pend, dragging; static rect bandr; static int bandx, bandy;
static bool naming, eall; static char edit[256]; static int ecur; static int pids[16], npid; static int ino = -1, wd = -1; static bool stale; static rect dr;
static const struct { const char *n, *p, *ic; } side[] = {{"Desktop", "/root/Desktop", "desktop"}, {"Drives", ":drives", "drive"}, {"Recycle Bin", ":trash", "trash"}}, drv[] = {{"System (A:)", "/", "sysdrive"}, {"Data (D:)", "/D", "drive"}, {"Data (E:)", "/E", "drive"}};
#define SW (desk ? 0 : 160)
#define TH (desk ? 0 : 48)
#define BH (desk ? 0 : 28)
#define CW 104
#define CH 104
static void touch(rect r) { dr = dr.w ? rect_or(dr, r) : r; }
static void say(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(note, sizeof note, f, a); va_end(a); win_redraw(); }
static void mkdirs(const char *p) { char b[1300]; strlcpy(b, p, sizeof b); for (char *q = b + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(b, 0755); *q = '/'; } mkdir(b, 0755); }
static bool isdir(int i) { return (e[i].mode & S_MT) == S_DIR; } static bool there(const char *p) { struct stat s; return lstat(p, &s) >= 0; }
static void full(char *o, int i) { snprintf(o, 1300, "%s%s%s", bin ? TRASH "/files" : cwd, bin || cwd[1] ? "/" : "", e[i].file); }
static void uniq(char *o, const char *dir, const char *b) {          // a free name there: "report (2).txt"
    snprintf(o, 1300, "%s%s%s", dir, dir[1] ? "/" : "", b); const char *d = strrchr(b, '.'); int l = d && d != b ? d - b : (int)strlen(b); for (int k = 2; there(o) && k < 10000; k++) snprintf(o, 1300, "%s%s%.*s (%d)%s", dir, dir[1] ? "/" : "", l, b, k, b + l); }

// --- the Recycle Bin: files/NAME holds the thing itself, info/NAME.trashinfo where it came from and when
static bool origin(const char *file, char *o, int cap_) { char p[700]; snprintf(p, sizeof p, TRASH "/info/%s.trashinfo", file); char *t = read_file(p, 0), *l = t ? strstr(t, "Path=") : 0; int k = 0; if (l) for (l += 5; *l && *l != '\n' && k < cap_ - 1; l++) { if (*l == '%' && l[1] && l[2]) { char h[3] = {l[1], l[2], 0}; o[k++] = strtol(h, 0, 16); l += 2; } else o[k++] = *l; } o[k] = 0; free(t); return k; }
static void civil(u64 t, int *v) { u64 dn = t / 86400 + 719468; u32 er = dn / 146097, y = dn - er * 146097ul, yy = (y - y / 1460 + y / 36524 - y / 146096) / 365, doy = y - (365 * yy + yy / 4 - yy / 100), mp = (5 * doy + 2) / 153; v[2] = doy - (153 * mp + 2) / 5 + 1; v[1] = mp < 10 ? mp + 3 : mp - 9; v[0] = yy + er * 400 + (v[1] <= 2); v[3] = t / 3600 % 24; v[4] = t / 60 % 60; v[5] = t % 60; }
static struct { char *from, *to; bool info; } un[512]; static int nun; static void undo_new(void) { while (nun) { nun--; free(un[nun].from); free(un[nun].to); } } static void undo_add(const char *from, const char *to, bool info) { if (nun < 512) { un[nun].from = strdup(from); un[nun].to = strdup(to); un[nun++].info = info; } }
static bool trash(const char *p) {
    char f[1300], q[1400], b[256]; mkdirs(TRASH "/files"); mkdirs(TRASH "/info"); strlcpy(b, strrchr(p, '/') + 1, sizeof b); uniq(f, TRASH "/files", b); snprintf(q, sizeof q, TRASH "/info/%s.trashinfo", strrchr(f, '/') + 1);
    int o = open(q, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (o < 0) return false; int v[6]; civil(wall_s() + tz(), v); dprintf(o, "[Trash Info]\nPath="); for (const u8 *c = (const u8 *)p; *c; c++) if (*c <= 32 || *c >= 127 || *c == '%') dprintf(o, "%%%02X", *c); else dprintf(o, "%c", *c); dprintf(o, "\nDeletionDate=%04d-%02d-%02dT%02d:%02d:%02d\n", v[0], v[1], v[2], v[3], v[4], v[5]); close(o);
    if (rename(p, f) < 0) { unlink(q); return false; } undo_add(f, p, true); return true;
}
static void info_gone(const char *file) { char q[700]; snprintf(q, sizeof q, TRASH "/info/%s.trashinfo", file); unlink(q); }
static bool trash_full(void) { int f = open(TRASH "/files", O_RDONLY | O_DIRECTORY, 0); if (f < 0) return false; char b[1024]; s64 r; bool y = false; while (!y && (r = getdents(f, b, sizeof b)) > 0) for (s64 i = 0; i < r;) { struct dirent *d = (void *)(b + i); i += d->reclen; if (strcmp(d->name, ".") && strcmp(d->name, "..")) y = true; } close(f); return y; }

// --- the list
static const char *kind(int i) { const char *d = strrchr(e[i].name, '.'); return isdir(i) ? "" : d ? d + 1 : ""; }
static int cmp(const void *a, const void *b) { const ent *x = a, *y = b; if (x->bin != y->bin) return y->bin - x->bin; bool p = (x->mode & S_MT) == S_DIR, q = (y->mode & S_MT) == S_DIR; if (p != q) return q - p; if (sortk == 1 && x->mtime != y->mtime) return x->mtime < y->mtime ? 1 : -1; if (sortk == 2 && x->size != y->size) return x->size < y->size ? 1 : -1; if (sortk == 3) { const char *s = strrchr(x->name, '.'), *t = strrchr(y->name, '.'); int r = strcmp(s ? s : "", t ? t : ""); if (r) return r; } char u[256], v[256]; fold(x->name, u, 256); fold(y->name, v, 256); int r = strcmp(u, v); return r ? r : strcmp(x->name, y->name); }
static ent *push(void) { if (n == cap) e = realloc(e, (cap = cap ? cap * 2 : 64) * sizeof *e); memset(&e[n], 0, sizeof *e); return &e[n++]; }
static int rows(void) { return MAX((win.s.h - 20) / 100, 1); }
static void save_pos(void) { mkdirs("/root/.config"); int f = open(POSN ".new", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return; for (int i = 0; i < n; i++) dprintf(f, "%d %d %s\n", e[i].gx, e[i].gy, e[i].file); close(f); rename(POSN ".new", POSN); }
static int who(int gx, int gy) { for (int i = 0; i < n; i++) if (e[i].gx == gx && e[i].gy == gy) return i; return -1; }
static void place(bool fresh) {                                      // every icon keeps its cell; new ones take the first free one, column by column
    int R = rows(), C = MAX((win.s.w - 20) / 104, 1); for (int i = 0; i < n; i++) e[i].gx = e[i].gy = -1; char *t = fresh ? 0 : read_file(POSN, 0); for (char *l = t; l && *l;) { char *q = strchr(l, '\n'), *z; if (q) *q = 0; int x = strtol(l, &z, 10), y = strtol(z, &z, 10); if (*z == ' ') z++; if (x >= 0 && y >= 0 && x < C && y < R && who(x, y) < 0) for (int i = 0; i < n; i++) if (!strcmp(e[i].file, z)) { e[i].gx = x; e[i].gy = y; } if (!q) break; l = q + 1; } free(t);
    int c = 0; bool more = fresh; for (int i = 0; i < n; i++) if (e[i].gx < 0) { while (who(c / R, c % R) >= 0) c++; e[i].gx = c / R; e[i].gy = c % R; more = true; } if (more) save_pos();
}
static void load(void) {
    char *keep = n ? malloc((u64)n * 256) : 0, was[256] = ""; int nk = 0; for (int i = 0; i < n; i++) if (e[i].sel) strlcpy(keep + 256 * nk++, e[i].file, 256); if (cur >= 0 && cur < n) strlcpy(was, e[cur].file, 256);
    n = 0; cur = anchor = hov = -1; stale = false; drives = !strcmp(cwd, ":drives"); bin = !strcmp(cwd, ":trash"); if (ino >= 0 && wd >= 0) SC(255, ino, wd, 0, 0, 0, 0); wd = -1; win_redraw(); if (drives) { disk_usage(&dtot, &dfree); win_title(T("Drives")); free(keep); return; }
    if (desk) { ent *k = push(); k->bin = true; k->mode = S_DIR; strlcpy(k->name, "Recycle Bin", 256); strlcpy(k->file, ":bin", 256); }
    const char *dir = bin ? TRASH "/files" : cwd; if (bin) { mkdirs(TRASH "/files"); mkdirs(TRASH "/info"); } if (ino >= 0) wd = SC(254, ino, dir, 0x3ce, 0, 0, 0); char *clip = read_file(CLIP, 0); if (clip && strncmp(clip, "cut\n", 4)) *clip = 0;
    int f = open(dir, O_RDONLY | O_DIRECTORY, 0); static char b[8192]; char p[1300]; s64 r; if (f >= 0) { while ((r = getdents(f, b, sizeof b)) > 0) for (s64 i = 0; i < r;) {
        struct dirent *d = (void *)(b + i); i += d->reclen; if ((d->name[0] == '.' && (!bin || !d->name[1] || (d->name[1] == '.' && !d->name[2]))) || (!cwd[1] && (!strcmp(d->name, "D") || !strcmp(d->name, "E") || !strcmp(d->name, "root") || !strcmp(d->name, "home")))) continue; ent *k = push(); strlcpy(k->name, d->name, 256); strlcpy(k->file, d->name, 256); struct stat s = {0}; full(p, n - 1); if (stat(p, &s) < 0) lstat(p, &s); k->mode = s.mode; k->size = s.size; k->mtime = s.mtime; if (bin) { char o[1200]; if (origin(k->file, o, sizeof o)) strlcpy(k->name, strrchr(o, '/') ? strrchr(o, '/') + 1 : o, 256); } else if (clip && *clip) { int l = strlen(p); for (char *q = clip; (q = strstr(q, p)); q += l) if (q[-1] == '\n' && q[l] == '\n') { k->cut = true; break; } } }
        close(f); }
    free(clip); if (n) sort(e, n, sizeof *e, cmp); if (desk) place(false); for (int i = 0; i < n; i++) { for (int k = 0; k < nk && !e[i].sel; k++) e[i].sel = !strcmp(keep + 256 * k, e[i].file); if (*was && !strcmp(was, e[i].file)) cur = anchor = i; } free(keep);
    if (!desk) { char t[64]; const char *q = strrchr(cwd, '/'); snprintf(t, 64, "%s", bin ? T("Recycle Bin") : !cwd[1] ? T(drv[0].n) : !strcmp(cwd, "/D") ? T(drv[1].n) : !strcmp(cwd, "/E") ? T(drv[2].n) : q + 1); win_title(t); }
}
static void clear(void) { for (int i = 0; i < n; i++) e[i].sel = false; }
static void only(int i) { clear(); if (i >= 0 && i < n) e[i].sel = true; cur = anchor = i; }
static void go(const char *p) { struct stat s; char t[1024]; strlcpy(t, p, 1024); if (*t != ':' && stat(t, &s) < 0) mkdir(t, 0755); if (strcmp(cwd, t) && *cwd) { if (nh == 32) { memmove(hist, hist + 1, 31 * 1024); nh--; } strlcpy(hist[nh++], cwd, 1024); } strlcpy(cwd, t, 1024); n = 0; top = 0; naming = false; *note = 0; load(); }
static void back(void) { if (!nh) return; char t[1024]; strlcpy(t, hist[--nh], 1024); int k = nh; go(t); nh = k; }
static void up(void) { if (drives || desk) return; if (bin || !cwd[1] || !strcmp(cwd, "/D") || !strcmp(cwd, "/E") || !strcmp(cwd, side[0].p)) { go(":drives"); return; } char p[1024]; strlcpy(p, cwd, 1024); char *s = strrchr(p, '/'); if (s == p) s[1] = 0; else if (s) *s = 0; go(p); }

// --- drawing
static int per(void) { return MAX((win.s.w - SW - 16) / (CW + 8), 1); }
static rect cell(int i) { if (desk) return (rect){14 + e[i].gx * 104, 14 + e[i].gy * 100, 100, 96}; return (rect){SW + 10 + i % per() * (CW + 8), TH + 8 + i / per() * CH - top, CW, CH - 6}; }
static rect dcell(int i) { int k = MAX((win.s.w - SW - 24) / 270, 1); return (rect){SW + 14 + i % k * 270, TH + 46 + i / k * 96, 258, 84}; }
static rect area(void) { return (rect){SW, TH, win.s.w - SW, win.s.h - TH - BH}; }
static int fit(const char *t, int w) { int l = strlen(t); while (l && text_w(f_sans, 13, t, l) > w) do l--; while (l && (t[l] & 0xc0) == 0x80); return l; }
static void words_(surf *s, rect r, int y, const char *t, int l, bool dots, u32 c) { int w = text_w(f_sans, 13, t, l) + (dots ? 10 : 0), x = r.x + (r.w - w) / 2; if (desk) { text_n(s, f_sans, 13, x + 1, y + 1, 0xc0000000, t, l); if (dots) text(s, f_sans, 13, x + w - 9, y + 1, 0xc0000000, "…"); } text_n(s, f_sans, 13, x, y, c, t, l); if (dots) text(s, f_sans, 13, x + w - 10, y, c, "…"); }
static void label(surf *s, rect r, const char *t, u32 c) {           // one line, or two
    int len = strlen(t), a = fit(t, r.w - 6); if (a < len) { int b = a; while (b > 0 && t[b] != ' ' && t[b - 1] != '-' && t[b - 1] != '_') b--; if (b > a / 2) a = b; } words_(s, r, r.y + 70, t, a, false, c); t += a; while (*t == ' ') t++; if (*t) { int l = fit(t, r.w - 6); bool d = l < (int)strlen(t); if (d) l = fit(t, r.w - 18); words_(s, r, r.y + 86, t, l, d, c); }
}
static rect nbox(int i) { rect r = cell(i); return (rect){r.x - 10, r.y + 56, r.w + 20, 24}; }
static void paint_items(surf *g) {
    for (int i = 0; i < n; i++) { rect r = cell(i); if (!rect_and((rect){r.x - 12, r.y, r.w + 24, r.h}, g->clip).w) continue; if (e[i].sel) round_rect(g, r, 8, C_SEL); else if (i == hov) round_rect(g, r, 8, desk ? 0x20ffffff : C_CARD); if (i == hov && dragging && isdir(i) && !e[i].sel) round_frame(g, r, 8, C_ACC);
        icon_draw(g, r.x + (r.w - 48) / 2, r.y + 6, 48, e[i].bin ? e[i].size ? "trashfull" : "trash" : file_icon(e[i].name, e[i].mode)); if (e[i].cut) round_rect(g, (rect){r.x + (r.w - 48) / 2, r.y + 6, 48, 48}, 6, desk ? 0x80203050 : SEE(look.bg, 0xa0)); if (!naming || i != cur) label(g, r, e[i].bin ? T(e[i].name) : e[i].name, desk ? 0xffffffff : e[i].cut ? C_DIM : C_TEXT); }
    if (naming && cur >= 0) { rect b = nbox(cur); round_rect(g, b, 4, C_FIELD); round_frame(g, b, 4, C_ACC); surf c = surf_clip(*g, (rect){b.x + 4, b.y, b.w - 8, b.h}); int w = text_w(f_sans, 13, edit, -1), at = text_w(f_sans, 13, edit, ecur), x = w < b.w - 12 ? b.x + (b.w - w) / 2 : b.x + 6 - MAX(at - (b.w - 16), 0); const char *d = strrchr(edit, '.'); int k = d && d != edit && !isdir(cur) ? d - edit : (int)strlen(edit); if (eall) fill(&c, (rect){x, b.y + 4, text_w(f_sans, 13, edit, k), 16}, C_SEL); text(&c, f_sans, 13, x, b.y + 17, C_TEXT, edit); if (!eall) fill(&c, (rect){x + at, b.y + 4, 1, 16}, C_TEXT); }
    if (band) { fill(g, bandr, SEE(look.acc, 0x38)); round_frame(g, bandr, 0, C_ACC); }
}
static rect empty_btn(void) { return (rect){win.s.w - 176, 9, 164, 30}; } static bool tfull;
static rect ghost(void) { return (rect){mx + 6, my + 6, 64, 56}; }
static void paint_all(void) {
    surf *s = &win.s; int W = s->w, H = s->h; if (desk) { if (wall.px) blit(s, 0, 0, &wall, (rect){0, 0, W, H}); else fill(s, (rect){0, 0, W, H}, 0xff2b4a80); } else fill(s, (rect){0, 0, W, H}, C_BG); surf g = surf_clip(*s, area());
    if (drives) { text(&g, f_bold, 14, SW + 16, TH + 30, C_DIM, T("Drives in use")); for (int i = 0; i < NELEM(drv); i++) { rect r = dcell(i); round_rect(&g, r, 10, i == cur ? SEE(look.acc, 0x50) : i == hov ? C_HOVER : C_PANEL); round_frame(&g, r, 10, i == cur ? C_ACC : C_LINE); icon_draw(&g, r.x + 12, r.y + 16, 52, drv[i].ic); text(&g, f_bold, 14, r.x + 76, r.y + 26, C_TEXT, T(drv[i].n)); round_rect(&g, (rect){r.x + 76, r.y + 36, 166, 10}, 5, C_HOVER); int u = dtot ? (dtot - dfree) * 166 / dtot : 0; round_rect(&g, (rect){r.x + 76, r.y + 36, CLAMP(u, 10, 166), 10}, 5, dfree < dtot / 10 ? C_RED : C_ACC); char a[24], b[24], m[64]; fmt_size(a, 24, dfree); fmt_size(b, 24, dtot); snprintf(m, 64, T("%s free of %s"), a, b); text(&g, f_sans, 12, r.x + 76, r.y + 65, C_DIM, m); } } else paint_items(&g);
    if (!desk) {
        if (!n && !drives) { const char *m = T(bin ? "The Recycle Bin is empty" : "This folder is empty"); text(&g, f_sans, 14, SW + (W - SW - text_w(f_sans, 14, m, -1)) / 2, H / 2, C_DIM, m); }
        fill(s, (rect){0, 0, SW, H}, C_PANEL); int on = bin ? 2 : !strncmp(cwd, side[0].p, 13) ? 0 : 1; for (int i = 0; i < NELEM(side); i++) { rect r = {8, 12 + i * 38, SW - 16, 34}; if (on == i || rect_has(r, mx, my)) round_rect(s, r, 7, on == i ? C_HOVER : C_CARD); icon_draw(s, r.x + 8, r.y + 6, 22, i == 2 && tfull ? "trashfull" : side[i].ic); text(s, on == i ? f_bold : f_sans, 14, r.x + 38, r.y + 22, C_TEXT, T(side[i].n)); }
        fill(s, (rect){SW, 0, W - SW, TH}, C_PANEL); rect b = {SW + 8, 9, 34, 30}, u = {SW + 46, 9, 34, 30}; button(b, "", false, rect_has(b, mx, my)); line(s, b.x + 20, b.y + 8, b.x + 13, b.y + 15, 2, nh ? C_TEXT : C_DIM); line(s, b.x + 13, b.y + 15, b.x + 20, b.y + 22, 2, nh ? C_TEXT : C_DIM); button(u, "", false, rect_has(u, mx, my)); line(s, u.x + 10, u.y + 18, u.x + 17, u.y + 11, 2, C_TEXT); line(s, u.x + 17, u.y + 11, u.x + 24, u.y + 18, 2, C_TEXT); int pw = W - SW - 100 - (bin ? 172 : 0); round_rect(s, (rect){SW + 90, 9, pw, 30}, 6, C_BG); char ps[1200]; if (drives) strlcpy(ps, T("Drives"), 60); else if (bin) strlcpy(ps, T("Recycle Bin"), 60); else if (!strncmp(cwd, side[0].p, 13)) { path_show(cwd + 5, ps, sizeof ps); memmove(ps, ps + 6, strlen(ps + 6) + 1); } else { snprintf(ps, 60, "%s › ", T("Drives")); path_show(cwd, ps + strlen(ps), 1100); } surf ad = surf_clip(*s, (rect){SW + 90, 9, pw - 10, 30}); text(&ad, f_sans, 14, SW + 102, 29, C_TEXT, ps); if (bin) button(empty_btn(), "Empty Recycle Bin", false, rect_has(empty_btn(), mx, my));
        fill(s, (rect){SW, H - BH, W - SW, BH}, C_PANEL); char m[260]; int k = 0; u64 z = 0; for (int i = 0; i < n; i++) if (e[i].sel) { k++; if (!isdir(i)) z += e[i].size; } if (npid) strlcpy(m, T("Working..."), 60); else if (*note) strlcpy(m, note, sizeof m); else if (drives) strlcpy(m, T("A: holds the operating system. Keep your own files on D: and E:."), sizeof m); else if (k) { char t[24]; fmt_size(t, 24, z); snprintf(m, sizeof m, T("%d of %d selected%s%s"), k, n, z ? ", " : "", z ? t : ""); } else snprintf(m, sizeof m, n == 1 ? T("%d item") : T("%d items"), n); text(s, f_sans, 13, SW + 14, H - 9, C_DIM, m);
    } else if (*note) { int w = text_w(f_sans, 14, note, -1) + 40; rect r = {(W - w) / 2, H - 60, w, 36}; round_rect(s, r, 9, SEE(C_CARD, 0xf0)); round_frame(s, r, 9, C_LINE); text(s, f_sans, 14, r.x + 20, r.y + 23, C_TEXT, note); }
    if (dragging) { rect r = ghost(); int k = 0, f = -1; for (int i = 0; i < n; i++) if (e[i].sel) { k++; if (f < 0 || i == cur) f = i; } if (f >= 0) icon_draw(s, r.x, r.y, 40, e[f].bin ? "trash" : file_icon(e[f].name, e[f].mode)); if (k > 1) { char t[8]; snprintf(t, 8, "%d", k); int w = text_w(f_bold, 12, t, -1) + 12; round_rect(s, (rect){r.x + 28, r.y + 28, w, 20}, 10, C_ACC); text(s, f_bold, 12, r.x + 34, r.y + 42, 0xffffffff, t); } }
    menu_paint(); ask_paint();
}
static void paint(rect r) {                                          // painted aside and then copied, so that the desktop never shows a half-drawn picture
    static surf mem; surf k = win.s; if (mem.w != k.w || mem.h != k.h) { free(mem.px); mem = surf_new(k.w, k.h); } r = rect_and(r, (rect){0, 0, k.w, k.h}); win.s = mem; win.s.clip = r; paint_all(); win.s = k; blit(&win.s, r.x, r.y, &mem, r); win_damage(r);
}
static void paint_win(void) { paint((rect){0, 0, win.s.w, win.s.h}); }

// --- doing things
static void run(char *const *a) { int p = fork(); if (!p) { execvp(a[0], (char **)a); exit(127); } waitpid(p, 0, 0); }
static bool job(void) { if (npid == 16) return false; int p = fork(); if (p > 0) { pids[npid++] = p; win_redraw(); return false; } return p == 0; }       // true in the child, which works and then exits
static void next_line(char **l, char *o, int c) { char *q = strchr(*l, '\n'); int k = q ? q - *l : (int)strlen(*l); snprintf(o, c, "%.*s", k, *l); *l += k + (q != 0); }
static char *chosen(const char *verb) { int c = 0; for (int i = 0; i < n; i++) c += e[i].sel && !e[i].bin; char *t = malloc(16 + (u64)c * 1300), *o = t; o += snprintf(o, 16, "%s\n", verb); for (int i = 0; i < n; i++) if (e[i].sel && !e[i].bin) { full(o, i); o += strlen(o); *o++ = '\n'; } *o = 0; return t; }
static void put_file(const char *p, const char *t) { int f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (f >= 0) { write(f, t, strlen(t)); close(f); } }
static void transfer(char *list, const char *dir, bool cut) {        // list: paths, one per line
    char p[1300], t[1300]; bool copies = false; undo_new(); *note = 0; for (char *l = list; *l;) { next_line(&l, p, sizeof p); char *b = strrchr(p, '/'); int k = strlen(p); if (!b || !b[1]) continue; if (!strncmp(dir, p, k) && (!dir[k] || dir[k] == '/')) { say(T("A folder cannot go into itself")); continue; } if (!cut) { copies = true; continue; } char from[1300]; snprintf(from, sizeof from, "%.*s", b == p ? 1 : (int)(b - p), p); if (!strcmp(from, dir)) continue; uniq(t, dir, b + 1); if (rename(p, t) < 0) say(T("Could not move %s"), b + 1); else undo_add(t, p, false); }
    if (copies && job()) { for (char *l = list; *l;) { next_line(&l, p, sizeof p); char *b = strrchr(p, '/'); int k = strlen(p); if (!b || !b[1] || (!strncmp(dir, p, k) && (!dir[k] || dir[k] == '/'))) continue; uniq(t, dir, b + 1); char *a[] = {"cp", "-r", p, t, 0}; run(a); } exit(0); }
    load();
}
static void do_trash(void) { undo_new(); char p[1300]; int bad = 0; for (int i = 0; i < n; i++) if (e[i].sel && !e[i].bin) { full(p, i); bad += !trash(p); } if (bad) say(T("%d could not be moved to the Recycle Bin"), bad); clear(); cur = -1; load(); }
static void do_purge(void) { char *l = chosen("x"); if (job()) { char p[1300]; for (char *q = strchr(l, '\n') + 1; *q;) { next_line(&q, p, sizeof p); char *a[] = {"rm", "-r", p, 0}; run(a); if (bin) info_gone(strrchr(p, '/') + 1); } exit(0); } free(l); undo_new(); clear(); }
static void do_empty(void) { if (job()) { char *a[] = {"rm", "-r", TRASH "/files", TRASH "/info", 0}; run(a); mkdirs(TRASH "/files"); mkdirs(TRASH "/info"); exit(0); } undo_new(); }
static void do_undo(void) { int k = 0; for (int i = nun - 1; i >= 0; i--) if (!there(un[i].to) && rename(un[i].from, un[i].to) >= 0) { k++; if (un[i].info) info_gone(strrchr(un[i].from, '/') + 1); } if (nun) say(T("%d undone"), k); undo_new(); load(); }
static void restore(void) { char p[1300], o[1200], t[1300]; for (int i = 0; i < n; i++) if (e[i].sel && origin(e[i].file, o, sizeof o)) { full(p, i); char *b = strrchr(o, '/'); if (!b) continue; char d[1200]; snprintf(d, sizeof d, "%.*s", b == o ? 1 : (int)(b - o), o); mkdirs(d); uniq(t, d, b + 1); if (rename(p, t) >= 0) info_gone(e[i].file); } clear(); load(); }
static bool mine(const char *p) { static const char *ok[] = {"/D/", "/E/", "/root/Desktop/", "/tmp/"}; for (int i = 0; i < 4; i++) if (!strncmp(p, ok[i], strlen(ok[i]))) return true; return false; }
enum { P_NONE, P_TRASH, P_PURGE, P_EMPTY }; static int waiting;
static void del(bool forever) {
    int c = 0, k = -1; bool sys = false; char p[1300], m[700]; for (int i = 0; i < n; i++) if (e[i].sel && !e[i].bin) { c++; k = i; full(p, i); sys |= !bin && !mine(p); } if (!c || drives) return; char w[300]; if (c == 1) snprintf(w, sizeof w, "\"%.60s%s\"", e[k].name, strlen(e[k].name) > 60 ? "…" : ""); else snprintf(w, sizeof w, T("these %d items"), c);
    if (forever || bin) { snprintf(m, sizeof m, T("Do you want to permanently delete %s?\nThis cannot be undone.%s"), w, sys ? T("\nIt belongs to the operating system, which may stop working.") : ""); ask_show(T("Delete permanently"), m, "Delete", true); waiting = P_PURGE; }
    else if (sys) { snprintf(m, sizeof m, T("%s belongs to the operating system,\nwhich may stop working without it."), c == 1 ? w : T("Some of this")); ask_show(T("Move to the Recycle Bin?"), m, "Move", true); waiting = P_TRASH; } else do_trash();
}
static void answered(bool yes) { int k = waiting; waiting = P_NONE; if (yes && k == P_TRASH) do_trash(); if (yes && k == P_PURGE) do_purge(); if (yes && k == P_EMPTY) do_empty(); }
static void rename_start(void) { if (cur < 0 || cur >= n || e[cur].bin || bin || drives) return; only(cur); naming = eall = true; strlcpy(edit, e[cur].name, 256); ecur = strlen(edit); win_redraw(); }
static void commit(void) { naming = false; win_redraw(); if (cur < 0 || !*edit || !strcmp(edit, e[cur].name)) return; if (strchr(edit, '/')) { say(T("A name cannot contain /")); return; } char a[1300], b[1300]; full(a, cur); snprintf(b, sizeof b, "%s%s%s", cwd, cwd[1] ? "/" : "", edit); if (there(b)) { say(T("There is already something named %.80s"), edit); return; } if (rename(a, b) < 0) { say(T("Could not rename")); return; } undo_new(); undo_add(b, a, false); strlcpy(e[cur].file, edit, 256); if (desk) save_pos(); load(); }
static void make(bool dir) { if (bin || drives) return; char p[1300], nm[256]; uniq(p, cwd, T(dir ? "New folder" : "New text file.txt")); int r = dir ? mkdir(p, 0755) : open(p, O_CREAT | O_EXCL | O_WRONLY, 0644); if (r < 0) { say(T("Could not create it here")); return; } if (!dir) close(r); strlcpy(nm, strrchr(p, '/') + 1, 256); load(); for (int k = 0; k < n; k++) if (!strcmp(e[k].file, nm)) { only(k); rename_start(); } }
static void open_one(int i) { char p[1300]; if (drives) { go(drv[i].p); return; } if (e[i].bin) { char *a[] = {"files", ":trash", 0}; launch(a); return; } full(p, i); if (isdir(i) && !desk) go(p); else { if (!desk) chdir(cwd); if (!open_path(p)) say(T("Could not open %.80s"), e[i].name); chdir("/root"); } }
static u64 du(const char *p, int *left) { struct stat s; if (lstat(p, &s) < 0 || --*left < 0) return 0; if ((s.mode & S_MT) != S_DIR) return s.size; u64 z = 0; int f = open(p, O_RDONLY | O_DIRECTORY, 0); if (f < 0) return 0; char *b = malloc(4096), q[1300]; s64 r; while (*left > 0 && (r = getdents(f, b, 4096)) > 0) for (s64 i = 0; i < r;) { struct dirent *d = (void *)(b + i); i += d->reclen; if (strcmp(d->name, ".") && strcmp(d->name, "..")) { snprintf(q, sizeof q, "%s/%s", p, d->name); z += du(q, left); } } free(b); close(f); return z; }
static void props(void) {
    int c = 0, k = -1, left = 4000; u64 z = 0; char p[1300], m[1100], t[24]; for (int i = 0; i < n; i++) if (e[i].sel && !e[i].bin) { c++; k = i; full(p, i); z += du(p, &left); } fmt_size(t, 24, z); if (!c) return; if (c > 1) { snprintf(m, sizeof m, T("Size:  %s%s"), left < 0 ? T("more than ") : "", t); char h[40]; snprintf(h, 40, T("%d items"), c); ask_show(h, m, 0, false); return; }
    char w[700]; if (bin) origin(e[k].file, w, sizeof w); else strlcpy(w, cwd, sizeof w); char ps[720]; if (!strncmp(w, side[0].p, 13)) { path_show(w + 5, ps, sizeof ps); memmove(ps, ps + 6, strlen(ps + 6) + 1); } else path_show(w, ps, sizeof ps); int v[6]; civil(e[k].mtime + tz(), v); const char *d = kind(k); snprintf(m, sizeof m, T("Type:  %s%s%s\n%s  %.90s\nSize:  %s%s\nModified:  %02d/%02d/%04d %02d:%02d"), isdir(k) ? T("Folder") : *d ? d : e[k].mode & 0111 ? T("Program") : T("File"), !isdir(k) && *d ? T(" file") : "", (e[k].mode & S_MT) == S_LNK ? T(" (link)") : "", T(bin ? "Came from:" : "Location:"), ps, left < 0 ? T("more than ") : "", t, v[2], v[1], v[0], v[3], v[4]); ask_show(e[k].name, m, 0, false);
}
enum { OPEN = 1, EDITOR, TERM, CUT, COPY, PASTE, RENAME, DEL, PURGE, PROPS, NEWDIR, NEWFILE, ALL, S0, S1, S2, S3, REFRESH, RESTORE, EMPTY, CPATH, WALL, DISPLAY, UNDO, SETWALL };
static void act(int id) {
    *note = 0; win_redraw(); char p[1300]; if (id >= S0 && id <= S3) { sortk = id - S0; char b[4]; snprintf(b, 4, "%d", sortk); conf_set("sort", b); if (desk && n) { sort(e, n, sizeof *e, cmp); place(true); } load(); }
    if (id == OPEN) { if (drives) { if (cur >= 0) open_one(cur); return; } int k = 0; for (int i = 0; i < n; i++) k += e[i].sel; if (k == 1) { for (int i = 0; i < n; i++) if (e[i].sel) { if (bin) props(); else open_one(i); return; } } else for (int i = 0, o = 0; i < n && o < 10; i++) if (e[i].sel && !bin) { full(p, i); if (e[i].bin) open_one(i); else open_path(p); o++; } }
    if (id == EDITOR && cur >= 0) { full(p, cur); char *a[] = {"edit", p, 0}; launch(a); } if (id == TERM) { chdir(cwd); char *a[] = {"term", 0}; launch(a); chdir("/root"); }
    if ((id == CUT || id == COPY) && !drives) { char *l = chosen(id == CUT ? "cut" : "copy"); if (strchr(l, '\n')[1]) { put_file(CLIP, l); load(); } free(l); }
    if (id == PASTE && !bin && !drives) { char *l = read_file(CLIP, 0); if (l) { bool c = !strncmp(l, "cut", 3); char *q = strchr(l, '\n'); if (c) unlink(CLIP); if (q) transfer(q + 1, cwd, c); free(l); } }
    if (id == RENAME) rename_start(); if (id == DEL) del(false); if (id == PURGE) del(true); if (id == PROPS) props(); if (id == NEWDIR) make(true); if (id == NEWFILE) make(false); if (id == ALL) for (int i = 0; i < n; i++) e[i].sel = true; if (id == REFRESH) load(); if (id == RESTORE) restore(); if (id == UNDO) do_undo();
    if (id == EMPTY && trash_full()) { ask_show(T("Empty the Recycle Bin"), T("Do you want to permanently delete everything in it?\nThis cannot be undone."), "Empty", true); waiting = P_EMPTY; }
    if (id == CPATH) { char *l = chosen("x"), *q = strchr(l, '\n') + 1; int k = strlen(q); if (k) clip_set(q, k - 1); free(l); } if (id == SETWALL) { char *l = chosen("x"), *q = strchr(l, '\n') + 1, *z = strchr(q, '\n'); if (z) *z = 0; if (!wallpaper_set(q)) say(T("This picture cannot be used")); free(l); } if (id == WALL || id == DISPLAY) { char *a[] = {"settings", id == WALL ? "wallpaper" : "display", 0}; launch(a); }
}
static void menu(int x, int y, bool on) {
    item m[24]; int k = 0; struct stat s; bool clip = !stat(CLIP, &s); int c = 0; for (int i = 0; i < n; i++) c += e[i].sel;
#define I(...) m[k++] = (item){__VA_ARGS__}
#define LINE m[k++] = (item){0}
    if (drives) { if (cur < 0) return; I("Open", "Enter", OPEN); }
    else if (on && c == 1 && e[cur].bin) { I("Open", "Enter", OPEN); LINE; I("Empty Recycle Bin", 0, EMPTY, .off = !trash_full()); }
    else if (on && bin) { I("Restore", 0, RESTORE); LINE; I("Delete permanently", "Del", PURGE); LINE; I("Properties", 0, PROPS); }
    else if (on) { I("Open", "Enter", OPEN); if (c == 1 && !isdir(cur)) I("Open with Text Editor", 0, EDITOR); if (c == 1 && !strcmp(file_icon(e[cur].name, e[cur].mode), "image")) I("Set as wallpaper", 0, SETWALL); LINE; I("Cut", "Ctrl+X", CUT); I("Copy", "Ctrl+C", COPY); I("Copy path", 0, CPATH); LINE; I("Rename", "F2", RENAME, .off = c != 1); I("Delete", "Del", DEL); I("Delete permanently", "Shift+Del", PURGE); LINE; I("Properties", 0, PROPS); }
    else if (bin) { I("Refresh", "F5", REFRESH); LINE; I("Empty Recycle Bin", 0, EMPTY, .off = !n); I("Select all", "Ctrl+A", ALL, .off = !n); }
    else { I("Refresh", "F5", REFRESH); LINE; I("New folder", "Ctrl+Shift+N", NEWDIR); I("New text file", 0, NEWFILE); LINE; I("Paste", "Ctrl+V", PASTE, .off = !clip); I("Undo", "Ctrl+Z", UNDO, .off = !nun); I("Select all", "Ctrl+A", ALL); LINE; if (!desk) { I("Sort by name", 0, S0, .mark = sortk == 0); I("Sort by date", 0, S1, .mark = sortk == 1); I("Sort by size", 0, S2, .mark = sortk == 2); I("Sort by type", 0, S3, .mark = sortk == 3); LINE; } I("Open terminal here", 0, TERM); if (desk) { LINE; I("Change wallpaper", 0, WALL); I("Display settings", 0, DISPLAY); } }
    menu_show(x, y, m, k); win_redraw();
}

// --- mouse and keys
static int hit(int x, int y) { if (!rect_has(area(), x, y)) return -1; if (drives) { for (int i = 0; i < NELEM(drv); i++) if (rect_has(dcell(i), x, y)) return i; return -1; } for (int i = 0; i < n; i++) if (rect_has(cell(i), x, y)) return i; return -1; }
static rect wide(int i) { rect r = drives ? dcell(i) : cell(i); return (rect){r.x - 1, r.y - 1, r.w + 2, r.h + 2}; }
static void scroll(int d) { if (desk || drives) return; int m = MAX((n + per() - 1) / per() * CH + 16 - area().h, 0), t = CLAMP(top + d, 0, m); if (t != top) { top = t; win_redraw(); } }
static void show(int i) { if (desk || i < 0) return; rect r = cell(i); if (r.y < TH) scroll(r.y - TH - 8); if (r.y + r.h > win.s.h - BH) scroll(r.y + r.h - win.s.h + BH + 8); }
static void drop(int x, int y, bool self) {                          // things let go over this window, from here or from another one
    char *l = read_file("/run/drag", 0), *q = l ? strchr(l, '\n') : 0; if (!q) { free(l); return; } bool cut = !strncmp(l, "cut", 3); int h = hit(x, y); char d[1300]; strlcpy(d, cwd, sizeof d); bool tr = bin;
    if (drives) { if (h < 0) { free(l); return; } strlcpy(d, drv[h].p, sizeof d); } else if (h >= 0 && e[h].bin && !e[h].sel) tr = true; else if (h >= 0 && isdir(h) && !e[h].sel) full(d, h); if (!desk && x < SW) { int i = (y - 12) / 38; if (i == 0) strlcpy(d, side[0].p, sizeof d); else if (i == 2) tr = true; else { free(l); return; } }
    if (tr) { undo_new(); char p[1300]; for (char *k = q + 1; *k;) { next_line(&k, p, sizeof p); if (*p) trash(p); } load(); }
    else if (self && !strcmp(d, cwd) && cut) { if (desk) { int gx = (px - 14) / 104, gy = (py - 14) / 100, dx = (x - 14 + (x < 14 ? -104 : 0)) / 104 - gx, dy = (y - 14) / 100 - gy, R = rows(), C = MAX((win.s.w - 20) / 104, 1); if (dx || dy) { for (int i = 0; i < n; i++) if (e[i].sel) { int a = CLAMP(e[i].gx + dx, 0, C - 1), b = CLAMP(e[i].gy + dy, 0, R - 1), g = 0; while (g < R * C) { int o = who(a, b); if (o < 0 || o == i) break; if (++b == R) { b = 0; a = (a + 1) % C; } g++; } e[i].gx = a; e[i].gy = b; } save_pos(); win_redraw(); } } }
    else transfer(q + 1, d, cut);
    free(l);
}
static void band_to(int x, int y) { rect a = area(); int x0 = bandx, y0 = bandy - top, X = CLAMP(x, a.x, a.x + a.w - 1), Y = CLAMP(y, a.y, a.y + a.h - 1); rect r = {MIN(x0, X), MIN(y0, Y), MAX(x0, X) - MIN(x0, X) + 1, MAX(y0, Y) - MIN(y0, Y) + 1}; touch((rect){bandr.x, bandr.y, bandr.w, bandr.h}); touch(r); bandr = r; for (int i = 0; i < n; i++) { bool s = e[i].was != (rect_and(cell(i), r).w > 0); if (s != e[i].sel) { e[i].sel = s; touch(wide(i)); } } if (!desk) touch((rect){SW, win.s.h - BH, win.s.w - SW, BH}); }
static void mouse(int x, int y, int b, int chg, int wh) {
    int q = ask_mouse(x, y, b, chg); if (q >= 0) { if (q) answered(q == 1); return; } q = menu_mouse(x, y, b, chg); if (q >= 0) { if (q) act(q); return; }
    if (dragging) touch(ghost()); mx = x; my = y; if (dragging) touch(ghost()); bool ctrl = win.mods & MOD_CTRL, shift = win.mods & MOD_SHIFT, down = chg && b & chg; int h = hit(x, y);
    if (h != hov) { if (hov >= 0 && (drives || hov < n)) touch(wide(hov)); if (h >= 0) touch(wide(h)); hov = h; } static bool edge; bool ed = !desk && (x < SW || y < TH); if (ed || edge) { touch((rect){0, 0, SW, win.s.h}); touch((rect){0, 0, win.s.w, TH}); } edge = ed;
    if (wh) { scroll(-wh * 60); if (band) band_to(x, y); return; }
    if (b & 1 && !chg) { if (band) { if (y < TH) scroll(-20); if (y > win.s.h - BH) scroll(20); band_to(x, y); } else if (pend && (x - px > 5 || px - x > 5 || y - py > 5 || py - y > 5)) { pend = false; dragging = true; defer = -1; touch(ghost()); } return; }
    if (chg == 1 && !down) {
        if (band) { band = false; touch((rect){bandr.x - 1, bandr.y - 1, bandr.w + 2, bandr.h + 2}); } if (defer >= 0 && defer < n) { only(defer); win_redraw(); } defer = -1; pend = false;
        if (dragging) { dragging = false; win_redraw(); char *l = chosen(ctrl ? "copy" : "cut"); put_file("/run/drag", l); free(l); msg m = {.type = M_DROP, .a = x, .b = y}; desk_send(win.fd, &m, -1); } return; }     // the desktop finds out whose window is there and hands it over
    if (!down || chg == 4) return; if (naming) { if (rect_has(nbox(cur), x, y)) { eall = false; touch(nbox(cur)); return; } commit(); h = hit(x, y); } if (*note) { *note = 0; win_redraw(); }
    if (!desk && x < SW) { int i = (y - 12) / 38; if (chg == 1 && y >= 12 && i < NELEM(side)) go(side[i].p); return; } if (!desk && y < TH) { if (chg != 1) return; if (x < SW + 44) back(); else if (x < SW + 84) up(); else if (bin && rect_has(empty_btn(), x, y)) act(EMPTY); return; } if (y >= win.s.h - BH) return;
    win_redraw(); if (chg == 2) { if (h >= 0 && !drives) { if (!e[h].sel) only(h); cur = h; } else { clear(); cur = h; } menu(x, y, h >= 0); return; }
    bool dbl = h >= 0 && h == lasti && now_ns() - lastc < 500000000 && !ctrl && !shift; lasti = h; lastc = dbl ? 0 : now_ns(); if (drives) { cur = h; if (dbl) open_one(h); return; } if (dbl) { only(h); act(OPEN); return; }
    if (h < 0) { if (!ctrl) clear(); for (int i = 0; i < n; i++) e[i].was = e[i].sel; band = true; bandx = x; bandy = y + top; bandr = (rect){x, y, 1, 1}; return; }
    if (shift && anchor >= 0) { if (!ctrl) clear(); for (int i = MIN(anchor, h); i <= MAX(anchor, h); i++) e[i].sel = true; } else if (ctrl) { e[h].sel = !e[h].sel; anchor = h; } else if (!e[h].sel) only(h); else { defer = h; anchor = h; } cur = h; pend = e[h].sel && !bin; px = x; py = y;
}
static void arrow(int c, int m) {                                    // to the nearest item in that direction
    int N = drives ? NELEM(drv) : n; if (!N) return; if (cur < 0) { cur = 0; if (!drives) only(0); return; } rect a = drives ? dcell(cur) : cell(cur); int best = -1, bd = 1 << 30; for (int i = 0; i < N; i++) { rect r = drives ? dcell(i) : cell(i); int dx = r.x - a.x, dy = r.y - a.y, f = c == K_LEFT ? -dx : c == K_RIGHT ? dx : c == K_UP ? -dy : dy, s = c == K_LEFT || c == K_RIGHT ? dy : dx; if (s < 0) s = -s; if (f > 0 && f + s * 4 < bd) { bd = f + s * 4; best = i; } } if (best < 0) return;
    if (!drives) { if (m & MOD_SHIFT) { if (anchor < 0) anchor = cur; clear(); for (int i = MIN(anchor, best); i <= MAX(anchor, best); i++) e[i].sel = true; } else only(best); } cur = best; if (!drives) show(cur);
}
static void key(int c, int m, int ch) {
    int q = ask_key(c, ch); if (q >= 0) { if (q) answered(q == 1); return; } q = menu_key(c, ch); if (q >= 0) { if (q) act(q); return; } win_redraw();
    if (naming) {
        int l = strlen(edit); const char *d = strrchr(edit, '.'); int base = d && d != edit && !isdir(cur) ? d - edit : l; if (ch == '\n') { commit(); return; } if (c == K_ESC) { naming = false; return; } if (m & MOD_CTRL) { if (ch == 'a') eall = true; return; }
        if (eall && (c == K_BS || c == K_DEL || ch >= 32)) { memmove(edit, edit + base, l - base + 1); l -= base; ecur = 0; eall = false; if (c == K_BS || c == K_DEL) return; } if (c == K_LEFT || c == K_RIGHT || c == K_HOME || c == K_END) { if (c == K_HOME) ecur = 0; else if (c == K_END) ecur = l; else if (c == K_LEFT) { if (eall) ecur = 0; else if (ecur) do ecur--; while (ecur && (edit[ecur] & 0xc0) == 0x80); } else if (eall) ecur = base; else if (ecur < l) do ecur++; while ((edit[ecur] & 0xc0) == 0x80); eall = false; return; }
        if (c == K_BS && ecur) { int p = ecur; do p--; while (p && (edit[p] & 0xc0) == 0x80); memmove(edit + p, edit + ecur, l - ecur + 1); ecur = p; } else if (c == K_DEL && ecur < l) { int p = ecur; do p++; while ((edit[p] & 0xc0) == 0x80); memmove(edit + ecur, edit + p, l - p + 1); } else if (ch >= 32 && l < 240) { char u[8]; int k = utf8_put(u, ch); memmove(edit + ecur + k, edit + ecur, l - ecur + 1); memcpy(edit + ecur, u, k); ecur += k; } return; }
    *note = 0; if (m & MOD_CTRL) { int l = ch | 32; if (l == 'n' && m & MOD_SHIFT) act(NEWDIR); else if (l == 'c') act(COPY); else if (l == 'x') act(CUT); else if (l == 'v') act(PASTE); else if (l == 'a') act(ALL); else if (l == 'z') act(UNDO); return; }
    if (m & MOD_ALT) { if (c == K_LEFT) back(); else if (c == K_UP) up(); else if (ch == '\n') act(PROPS); return; } if (c == K_LEFT || c == K_RIGHT || c == K_UP || c == K_DOWN) { arrow(c, m); return; } if (ch == '\n') { act(OPEN); return; } if (c == K_BS) { up(); return; } if (c == K_DEL) { del(m & MOD_SHIFT); return; } if (c == 60) { rename_start(); return; } if (c == K_F5) { load(); return; } if (c == K_ESC) { clear(); return; } if (drives) return;
    if (c == K_HOME || c == K_END) { if (n) { only(c == K_HOME ? 0 : n - 1); show(cur); } return; } if (c == 127) { rect r = cur >= 0 ? cell(cur) : (rect){SW + 20, TH + 20, 0, 0}; menu(r.x + r.w / 2, r.y + r.h / 2, cur >= 0 && e[cur].sel); return; } if (ch > 32) { char w[8], a[8], f[256]; w[utf8_put(w, ch)] = 0; fold(w, a, 8); for (int k = 1; k <= n; k++) { int i = (MAX(cur, 0) + k) % n; fold(e[i].name, f, 256); if (!strncmp(f, a, strlen(a))) { only(i); show(i); break; } } }
}
static void looked(void) { if (!naming) stale = true; }
static void focus(bool f) { if (!f && naming) commit(); if (f && !naming) stale = true; } static void nothing(void) {}
int main(int c, char **v) {
    desk = c > 1 && !strcmp(v[1], "--desktop"); char b[8]; conf_get("sort", b, 8); sortk = *b >= '0' && *b <= '3' ? *b - '0' : 0; win.icon = "folder"; win.desk = desk; win.draw = paint_win; int w = 880, h = 560;
    if (desk) { u32 f[4] = {0}; int d = open("/dev/fb0", O_RDWR, 0); if (d < 0 || ioctl(d, 0x4600, f) < 0) return 1; close(d); w = f[0]; h = f[1] - PANEL_H; if ((d = open("/run/wallpaper", O_RDONLY, 0)) >= 0) { u32 *p = mmap(0, (u64)f[0] * f[1] * 4, 1, 1, d, 0); if ((s64)p > 0 || (s64)p < -4096) wall = surf_wrap(p, f[0], f[1], f[0]); close(d); } } if (!win_open(desk ? "Desktop" : "Files", w, h)) return 1;
    win.key = key; win.mouse = mouse; win.focus = focus; win.drop = drop; win.looked = looked; if (desk) win.closed = nothing; ino = SC(294, O_NONBLOCK | O_CLOEXEC, 0, 0, 0, 0, 0); chdir("/root"); int bw = desk ? (mkdirs(TRASH "/files"), SC(254, ino, TRASH "/files", 0x3c0, 0, 0, 0)) : -1; (void)bw;
    if (c > 2 && !strcmp(v[1], "-s")) { char p[1024]; strlcpy(p, v[2], 1024); char *q = strrchr(p, '/'), nm[256]; strlcpy(nm, q ? q + 1 : "", 256); if (q == p) q[1] = 0; else if (q) *q = 0; go(p); for (int i = 0; i < n; i++) if (!strcmp(e[i].file, nm)) { only(i); show(i); } } else go(desk ? side[0].p : c > 1 ? v[1] : ":drives");
    for (;;) {
        bool t = trash_full(); if (t != tfull) { tfull = t; win_redraw(); } if (desk && n) e[0].size = tfull; if (dr.w) { rect r = dr; dr = (rect){0}; paint(r); } win_flush();
        struct pollfd p[2] = {{win.fd, POLLIN, 0}, {ino, POLLIN, 0}}; poll(p, 2, npid ? 100 : stale && (naming || dragging || band) ? 300 : -1); if (p[0].revents && !win_dispatch()) exit(0);
        if (p[1].revents) { static char q[4096]; s64 k; while ((k = read(ino, q, sizeof q)) > 0) for (s64 i = 0; i < k; i += 16 + *(u32 *)(q + i + 12)) if (*(u32 *)(q + i + 4) != 0x8000) stale = true; }   // 0x8000 only says that load() dropped its old watch; loading again for it would never end
        int st, r; while ((r = waitpid(-1, &st, 1)) > 0) for (int i = 0; i < npid; i++) if (pids[i] == r) { pids[i] = pids[--npid]; stale = true; if (st) say(T("Some of it could not be done")); } if (stale && !naming && !dragging && !band && !menu_open()) load();
    }
}
