// Pictures into PNG files. Deflate: matches found through a hash table, a Huffman code of its own for every block.
#include "gfx.h"
struct bits { u8 *o; u64 b; int n; };
static inline void put(struct bits *w, u32 v, int n) { w->b |= (u64)v << w->n; w->n += n; while (w->n >= 8) { *w->o++ = w->b; w->b >>= 8; w->n -= 8; } }
static void lengths(const u32 *freq, int n, int most, u8 *len) {      // how long the code of each symbol is, at most `most` bits
    static u32 f[600]; static int up[600], live[300]; u32 g[300]; int used = 0; for (int i = 0; i < n; i++) used += !!(g[i] = freq[i]); for (int i = 0; used < 2; i++) if (!g[i]) { g[i] = 1; used++; }
    for (;;) {
        int k = 0, m = n; for (int i = 0; i < n; i++) if ((f[i] = g[i])) live[k++] = i;
        while (k > 1) { int a = 0, b = 1; if (f[live[b]] < f[live[a]]) a = 1, b = 0; for (int i = 2; i < k; i++) if (f[live[i]] < f[live[a]]) { b = a; a = i; } else if (f[live[i]] < f[live[b]]) b = i; f[m] = f[live[a]] + f[live[b]]; up[live[a]] = up[live[b]] = m; live[MIN(a, b)] = m++; live[MAX(a, b)] = live[--k]; }
        int top = 0; for (int i = 0; i < n; i++) { int d = 0; if (g[i]) for (int j = i; j != m - 1; j = up[j]) d++; len[i] = d; top = MAX(top, d); } if (top <= most) return; for (int i = 0; i < n; i++) if (g[i]) g[i] = g[i] >> 1 | 1;
    }
}
static void codes(const u8 *len, int n, u16 *code) { u32 c = 0; for (int l = 1; l < 16; l++) { for (int i = 0; i < n; i++) if (len[i] == l) { u32 r = 0; for (int k = 0; k < l; k++) r |= (c >> k & 1) << (l - 1 - k); code[i] = r; c++; } c <<= 1; } }
static const u16 lb[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, db[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const u8 le[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static inline int dsym(u32 d) { if (d < 5) return d - 1; int b = 31 - __builtin_clz(d - 1); return b * 2 + ((d - 1) >> (b - 1) & 1); }
static void block(struct bits *w, const u32 *tok, int nt, bool last) { // a token: a byte, or length << 16 | distance
    static u8 lsym[259]; if (!lsym[258]) for (int s = 0; s < 29; s++) for (int l = lb[s]; l <= (s == 28 ? 258 : MIN(lb[s] + (1 << le[s]) - 1, 257)); l++) lsym[l] = s;
    u32 fl[286] = {0}, fd[30] = {0}, fc[19] = {0}; fl[256] = 1; for (int i = 0; i < nt; i++) if (tok[i] >> 16) { fl[257 + lsym[tok[i] >> 16]]++; fd[dsym(tok[i] & 0xffff)]++; } else fl[tok[i]]++;
    u8 l[316], c[19], *d; u16 cl[286], cd[30], cc[19]; lengths(fl, 286, 15, l); int nl = 286; while (nl > 257 && !l[nl - 1]) nl--; d = l + nl; u8 dl[30]; lengths(fd, 30, 15, dl); int nd = 30; while (nd > 1 && !dl[nd - 1]) nd--; codes(l, nl, cl); codes(dl, nd, cd); memcpy(d, dl, nd);
    u16 run[316]; int nr = 0; for (int i = 0; i < nl + nd;) { int k = 1; while (i + k < nl + nd && l[i + k] == l[i]) k++; if (!l[i] && k >= 3) { k = MIN(k, 138); run[nr++] = k < 11 ? 17 | (k - 3) << 8 : 18 | (k - 11) << 8; i += k; } else if (l[i] && k >= 4) { run[nr++] = l[i++]; k = MIN(k - 1, 6); run[nr++] = 16 | (k - 3) << 8; i += k; } else run[nr++] = l[i++]; }
    for (int i = 0; i < nr; i++) fc[run[i] & 255]++; lengths(fc, 19, 7, c); codes(c, 19, cc); static const u8 ord[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15}; int nc = 19; while (nc > 4 && !c[ord[nc - 1]]) nc--;
    put(w, last | 2 << 1, 3); put(w, nl - 257, 5); put(w, nd - 1, 5); put(w, nc - 4, 4); for (int i = 0; i < nc; i++) put(w, c[ord[i]], 3); for (int i = 0; i < nr; i++) { int s = run[i] & 255; put(w, cc[s], c[s]); if (s > 15) put(w, run[i] >> 8, s == 16 ? 2 : s == 17 ? 3 : 7); }
    for (int i = 0; i < nt; i++) { u32 t = tok[i]; if (t >> 16) { int s = lsym[t >> 16], q = dsym(t & 0xffff); put(w, cl[257 + s], l[257 + s]); put(w, (t >> 16) - lb[s], le[s]); put(w, cd[q], dl[q]); if (q > 3) put(w, (t & 0xffff) - db[q], q / 2 - 1); } else put(w, cl[t], l[t]); } put(w, cl[256], l[256]);
}
u64 deflate(const u8 *in, u64 n, u8 *out) {                          // out: room for n + n / 4 + 1000 bytes
    enum { NT = 60000, HB = 15 }; u32 *tok = malloc(NT * 4), *head = calloc(1 << HB, 4), *prev = calloc(32768, 4); int nt = 0; struct bits w = {out, 0, 0};      // head, prev: places + 1
#define HASH(p) ({ u32 v; memcpy(&v, p, 4); v * 2654435761u >> (32 - HB); })
#define KEEP(i) do { u32 h_ = HASH(in + (i)); prev[(i) & 32767] = head[h_]; head[h_] = (i) + 1; } while (0)
    for (u64 i = 0; i < n;) {
        u32 best = 0, far = 0; if (i + 4 < n) { u32 most = MIN(n - i, 258ul); u32 at = head[HASH(in + i)]; for (int k = 0; k < 24 && at && i - (at - 1) <= 32767; k++) { const u8 *a = in + at - 1, *b = in + i; if (a[best] == b[best]) { u32 l = 0; while (l + 8 <= most) { u64 x, y; memcpy(&x, a + l, 8); memcpy(&y, b + l, 8); if (x != y) { l += __builtin_ctzll(x ^ y) / 8; goto got; } l += 8; } while (l < most && a[l] == b[l]) l++; got: if (l > best) { best = l; far = i - (at - 1); if (l >= 128 || l == most) break; } } u32 nx = prev[(at - 1) & 32767]; if (nx >= at) break; at = nx; } }
        if (best >= 4 || (best == 3 && far < 4096)) { tok[nt++] = best << 16 | far; for (u64 e = i + best; i < e; i++) if (i + 4 < n && (best < 64 || !(i & 7))) KEEP(i); } else { if (i + 4 < n) KEEP(i); tok[nt++] = in[i++]; }
        if (nt == NT) { block(&w, tok, nt, false); nt = 0; }
    }
    block(&w, tok, nt, true); if (w.n) put(&w, 0, 8 - w.n); free(tok); free(head); free(prev); return w.o - out;
}
static u8 *be(u8 *o, u32 v) { o[0] = v >> 24; o[1] = v >> 16; o[2] = v >> 8; o[3] = v; return o + 4; }
static u8 *chunk(u8 *o, const char *name, u32 n) {                   // the data is in its place already
    static u32 t[256]; if (!t[1]) for (u32 i = 0; i < 256; i++) { u32 k = i; for (int j = 0; j < 8; j++) k = k & 1 ? 0xedb88320 ^ k >> 1 : k >> 1; t[i] = k; } be(o, n); memcpy(o + 4, name, 4); u32 c = ~0u; for (u32 i = 0; i < n + 4; i++) c = t[(c ^ o[4 + i]) & 255] ^ c >> 8; return be(o + 8 + n, ~c); }
u8 *png_make(const surf *s, u64 *len) {                              // malloc'd; 24 bits a pixel
    u64 st = (u64)s->w * 3, n = (st + 1) * s->h; u8 *raw = malloc(n), *a = calloc(1, st + 3), *b = calloc(1, st + 3), *t[4]; for (int i = 0; i < 4; i++) t[i] = malloc(st);
    for (int y = 0; y < s->h; y++) {                                 // a: this line, b: the one above, both after an empty pixel
        const u32 *p = s->px + (s64)y * s->stride; for (int x = 0; x < s->w; x++) { a[3 + x * 3] = p[x] >> 16; a[4 + x * 3] = p[x] >> 8; a[5 + x * 3] = p[x]; } u32 sum[4] = {0}; u8 *l = a + 3, *u = b + 3;
        for (u64 i = 0; i < st; i++) { int A = l[(s64)i - 3], B = u[i], C = u[(s64)i - 3], pa = B - C, pb = A - C, pc = pa + pb; pa = pa < 0 ? -pa : pa; pb = pb < 0 ? -pb : pb; pc = pc < 0 ? -pc : pc; t[0][i] = l[i]; t[1][i] = l[i] - A; t[2][i] = l[i] - B; t[3][i] = l[i] - (pa <= pb && pa <= pc ? A : pb <= pc ? B : C); }
        int k = 0; for (int f = 0; f < 4; f++) { u32 q = 0; for (u64 i = 0; i < st; i++) { s8 v = t[f][i]; q += v < 0 ? -v : v; } sum[f] = q; if (q < sum[k]) k = f; } u8 *o = raw + (st + 1) * y; *o = k == 3 ? 4 : k; memcpy(o + 1, t[k], st); u8 *z = a; a = b; b = z;
    }
    u8 *out = malloc(n + n / 4 + 2000), *o = out; memcpy(o, "\x89PNG\r\n\x1a\n", 8); o += 8; u8 *d = be(be(o + 8, s->w), s->h); d[0] = 8; d[1] = 2; d[2] = d[3] = d[4] = 0; o = chunk(o, "IHDR", 13);
    d = o + 8; d[0] = 0x78; d[1] = 1; u64 z = deflate(raw, n, d + 2); u32 x = 1, y = 0; for (u64 i = 0; i < n;) { u64 e = MIN(i + 5000, n); for (; i < e; i++) { x += raw[i]; y += x; } x %= 65521; y %= 65521; } be(d + 2 + z, y << 16 | x); o = chunk(o, "IDAT", z + 6); o = chunk(o, "IEND", 0);
    free(raw); free(a); free(b); for (int i = 0; i < 4; i++) free(t[i]); *len = o - out; return out;
}
