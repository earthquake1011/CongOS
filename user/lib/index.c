// Name index for search. The kernel hands over every name in one read (/dev/tree); it is read again only when something changed.
#include "gui.h"
sent *six; int nsix; char *snames, *sfold; static u64 seen = ~0ull;
static int base(u32 c) {                                            // letter without its accents, in lower case; 0 drops the character
    if (c < 128) return c >= 'A' && c <= 'Z' ? c + 32 : c; if (c >= 0x300 && c < 0x370) return 0;
    if (c >= 0x1ea0 && c <= 0x1ef9) return c < 0x1eb8 ? 'a' : c < 0x1ec8 ? 'e' : c < 0x1ecc ? 'i' : c < 0x1ee4 ? 'o' : c < 0x1ef2 ? 'u' : 'y';
    if (c >= 0xc0 && c <= 0xff) return "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy"[c - 0xc0];
    switch (c) { case 0x102: case 0x103: return 'a'; case 0x110: case 0x111: return 'd'; case 0x128: case 0x129: return 'i'; case 0x168: case 0x169: return 'u'; case 0x1a0: case 0x1a1: return 'o'; case 0x1af: case 0x1b0: return 'u'; } return c;
}
int fold(const char *in, char *o, int cap) { int n = 0; while (*in && n + 5 < cap) { int c = base(utf8_get(&in)); if (c) n += utf8_put(o + n, c); } o[n] = 0; return n; }
void index_refresh(void) {
    u64 g = 0; int f = open("/dev/treegen", O_RDONLY | O_CLOEXEC, 0); if (f >= 0) { read(f, &g, 8); close(f); } if (g == seen) return; seen = g;
    u64 len = 0; u8 *d = (u8 *)read_file("/dev/tree", &len); if (!d) return; int n = 0; u64 nb = 0; u32 maxid = 0; for (u64 o = 0; o + 25 <= len; o += 25 + d[o + 24]) { n++; nb += d[o + 24] + 1; u32 id; memcpy(&id, d + o, 4); maxid = MAX(maxid, id); }
    free(six); free(snames); free(sfold); six = malloc((n + 1) * sizeof *six); snames = malloc(nb + 8); sfold = malloc(nb * 2 + 16); u32 *by = calloc(maxid + 1, 4); u32 a = 0, b = 0; nsix = 0;
    for (u64 o = 0; o + 25 <= len; o += 25 + d[o + 24]) { u32 h[4]; memcpy(h, d + o, 16); sent *e = &six[nsix]; memcpy(&e->size, d + o + 16, 8); int l = d[o + 24]; memcpy(snames + a, d + o + 25, l); snames[a + l] = 0; e->name = a; e->fold = b; e->parent = h[1] ? by[h[1]] : 0; e->mode = h[2]; e->mtime = h[3]; by[h[0]] = nsix++; b += fold(snames + a, sfold + b, l * 2 + 8) + 1; a += l + 1; }   // parents always come before their children
    free(by); free(d);
}
void index_path(int i, char *o, int cap) { char t[1024]; int n = sizeof t - 1; t[n] = 0; while (i > 0 && n > 260) { const char *s = snames + six[i].name; int l = strlen(s); n -= l; memcpy(t + n, s, l); t[--n] = '/'; i = six[i].parent; } strlcpy(o, t[n] ? t + n : "/", cap); }
int match_score(const char *f, char *const *w, int nw) {            // 0 = no match; higher is better
    int tot = 0; for (int i = 0; i < nw; i++) { const char *h = strstr(f, w[i]); if (!h) return 0; int l = strlen(w[i]), s = 0;
        for (; h; h = strstr(h + 1, w[i])) { bool st = h == f || !((h[-1] >= 'a' && h[-1] <= 'z') || (h[-1] >= '0' && h[-1] <= '9')); int q = h == f ? 60 : st ? 45 : 15; if (!h[l] || h[l] == '.') q += h == f ? 40 : 10; else if (h[l] == ' ') q += 8; s = MAX(s, q); } tot += s; }
    int l = strlen(f); return tot / nw + MAX(20 - l / 2, 0) + 1;
}
