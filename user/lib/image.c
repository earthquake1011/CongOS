// PNG (all colour types, non-interlaced), baseline and progressive JPEG, 24/32-bit BMP.
#include "gfx.h"
struct bits { const u8 *p, *e; u32 b; int n; };
static u32 need(struct bits *s, int n) { while (s->n < n) { s->b |= (u32)(s->p < s->e ? *s->p : 0) << s->n; s->p++; s->n += 8; } u32 v = s->b & ((1u << n) - 1); return v; }
static u32 getb(struct bits *s, int n) { if (!n) return 0; u32 v = need(s, n); s->b >>= n; s->n -= n; return v; }
struct huff { u16 count[16], sym[288]; };
static void hbuild(struct huff *h, const u8 *l, int n) { u16 o[16]; memset(h->count, 0, 32); for (int i = 0; i < n; i++) h->count[l[i]]++; h->count[0] = 0; o[1] = 0; for (int i = 1; i < 15; i++) o[i + 1] = o[i] + h->count[i]; for (int i = 0; i < n; i++) if (l[i]) h->sym[o[l[i]]++] = i; }
static int hget(struct bits *s, struct huff *h) { int c = 0, f = 0, i = 0; for (int l = 1; l < 16; l++) { c |= getb(s, 1); int n = h->count[l]; if (c - n < f) return h->sym[i + c - f]; i += n; f = (f + n) << 1; c <<= 1; } return -1; }
s64 inflate(const u8 *in, u64 n, u8 *out, u64 cap) {                // raw deflate; returns bytes written or -1
    static const u16 lb[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, db[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 le[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0}, ord[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    struct bits s = {in, in + n, 0, 0}; u64 o = 0; struct huff L, D; int last;
    do {
        last = getb(&s, 1); int t = getb(&s, 2);
        if (t == 0) { s.p -= s.n / 8; s.b = 0; s.n = 0; if (s.p + 4 > s.e) return -1; u32 l = s.p[0] | s.p[1] << 8; s.p += 4; if (s.p + l > s.e || o + l > cap) return -1; memcpy(out + o, s.p, l); o += l; s.p += l; continue; }
        u8 l[320] = {0}; if (t == 3) return -1;
        if (t == 1) { for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; hbuild(&L, l, 288); memset(l, 5, 30); hbuild(&D, l, 30); }
        else {
            int nl = getb(&s, 5) + 257, nd = getb(&s, 5) + 1, nc = getb(&s, 4) + 4; for (int i = 0; i < nc; i++) l[ord[i]] = getb(&s, 3); hbuild(&L, l, 19); memset(l, 0, 19);
            for (int i = 0; i < nl + nd;) { int c = hget(&s, &L), r = 1, v = 0; if (c < 0) return -1; if (c < 16) v = c; else if (c == 16) { if (!i) return -1; v = l[i - 1]; r = 3 + getb(&s, 2); } else r = c == 17 ? 3 + getb(&s, 3) : 11 + getb(&s, 7); if (i + r > nl + nd) return -1; while (r--) l[i++] = v; }
            hbuild(&D, l + nl, nd); hbuild(&L, l, nl);
        }
        for (;;) {
            int c = hget(&s, &L); if (c < 0 || s.p > s.e + 8) return -1;
            if (c < 256) { if (o >= cap) return -1; out[o++] = c; continue; }
            if (c == 256) break;
            c -= 257; if (c > 28) return -1; u32 len = lb[c] + getb(&s, le[c]); int d = hget(&s, &D); if (d < 0 || d > 29) return -1; int de = d < 2 ? 0 : d / 2 - 1; u32 dist = db[d] + getb(&s, de); if (dist > o || o + len > cap) return -1;
            for (; len--; o++) out[o] = out[o - dist];
        }
    } while (!last);
    return o;
}
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static bool png(const u8 *d, u64 n, surf *o) {
    u32 w = 0, h = 0; int bpp = 0, ct = 0, bd = 0; u8 *z = malloc(n); u64 zn = 0; u32 pal[256]; for (int i = 0; i < 256; i++) pal[i] = 0xff000000;
    for (u64 i = 8; i + 12 <= n;) { u32 l = be32(d + i); const u8 *t = d + i + 4, *c = t + 4; if (l > n - i - 12) break; if (!memcmp(t, "IHDR", 4)) { w = be32(c); h = be32(c + 4); bd = c[8]; ct = c[9]; if (c[12]) goto bad; } if (!memcmp(t, "PLTE", 4)) for (u32 k = 0; k < l / 3 && k < 256; k++) pal[k] = (pal[k] & 0xff000000) | c[k * 3] << 16 | c[k * 3 + 1] << 8 | c[k * 3 + 2]; if (!memcmp(t, "tRNS", 4) && ct == 3) for (u32 k = 0; k < l && k < 256; k++) pal[k] = (pal[k] & 0xffffff) | (u32)c[k] << 24; if (!memcmp(t, "IDAT", 4)) { memcpy(z + zn, c, l); zn += l; } i += l + 12; }
    int ch = ct == 0 || ct == 3 ? 1 : ct == 2 ? 3 : ct == 4 ? 2 : 4; if (!w || !h || w > 16384 || h > 16384 || !bd || zn < 6) goto bad;
    u64 st = ((u64)w * ch * bd + 7) / 8; bpp = MAX(ch * bd / 8, 1); u8 *r = malloc((st + 1) * h); if (inflate(z + 2, zn - 2, r, (st + 1) * h) != (s64)((st + 1) * h)) { free(r); goto bad; }
    *o = surf_new(w, h);
    for (u32 y = 0; y < h; y++) {
        u8 *l = r + y * (st + 1), f = *l++, *u = y ? l - st - 1 : 0;
        for (u64 i = 0; i < st; i++) { int a = i >= (u64)bpp ? l[i - bpp] : 0, b = u ? u[i] : 0, c = u && i >= (u64)bpp ? u[i - bpp] : 0, p = 0; if (f == 1) p = a; else if (f == 2) p = b; else if (f == 3) p = (a + b) / 2; else if (f == 4) { int q = a + b - c, pa = q > a ? q - a : a - q, pb = q > b ? q - b : b - q, pc = q > c ? q - c : c - q; p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c; } l[i] += p; }
        for (u32 x = 0; x < w; x++) {
            u32 v[4]; for (int k = 0; k < ch; k++) { u64 b = ((u64)x * ch + k) * bd; v[k] = bd >= 8 ? l[b / 8] : (l[b / 8] >> (8 - bd - (b & 7)) & ((1 << bd) - 1)); if (bd < 8 && ct != 3) v[k] = v[k] * 255 / ((1 << bd) - 1); }
            o->px[y * w + x] = ct == 3 ? pal[v[0]] : ct == 0 ? 0xff000000 | v[0] * 0x10101 : ct == 4 ? v[1] << 24 | v[0] * 0x10101 : (ct == 6 ? v[3] << 24 : 0xff000000) | v[0] << 16 | v[1] << 8 | v[2];
        }
    }
    free(r); free(z); return true;
bad: free(z); return false;
}
struct comp { int id, h, v, tq, td, ta, pred, bw, bh, w; s16 *co; u8 *out; };
struct jpg { const u8 *p, *e; u32 b; int n; bool mark; int eob; struct comp c[4]; int nc, w, h, hm, vm, ri; u16 q[4][64]; struct { u8 cnt[17], sym[256]; s32 maxc[18]; int ptr[17], min[17]; u16 fast[512]; } ht[8]; bool prog; };
static const u8 zz[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static void jfill(struct jpg *j) { while (j->n <= 24) { u32 v = 0; if (!j->mark && j->p < j->e) { v = *j->p; if (v == 0xff) { if (j->p + 1 < j->e && j->p[1] == 0) j->p += 2; else { j->mark = true; v = 0; } } else j->p++; } j->b |= v << (24 - j->n); j->n += 8; } }
static int jbits(struct jpg *j, int n) { if (!n) return 0; if (j->n < n) jfill(j); u32 v = j->b >> (32 - n); j->b <<= n; j->n -= n; return v; }
static int jrecv(struct jpg *j, int n) { int v = jbits(j, n); return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v; }
static int jhuff(struct jpg *j, int t) { if (j->n < 16) jfill(j); u16 f = j->ht[t].fast[j->b >> 23]; if (f) { int l = f >> 8; j->b <<= l; j->n -= l; return f & 255; } u32 c = j->b >> 16; for (int l = 10; l < 17; l++) if ((s32)(c >> (16 - l)) <= j->ht[t].maxc[l]) { int i = j->ht[t].ptr[l] + (c >> (16 - l)) - j->ht[t].min[l]; j->b <<= l; j->n -= l; return j->ht[t].sym[i & 255]; } j->n = 0; return 0; }
static void jblock(struct jpg *j, struct comp *c, s16 *b, int ss, int se, int ah, int al) {
    if (!j->prog) { int t = jhuff(j, c->td); c->pred += jrecv(j, t & 15); b[0] = c->pred; for (int k = 1; k < 64; k++) { int rs = jhuff(j, 4 + c->ta), r = rs >> 4, s = rs & 15; if (!s) { if (r != 15) break; k += 15; continue; } k += r; if (k > 63) break; b[zz[k]] = jrecv(j, s); } return; }
    if (!ss) { if (!ah) { int t = jhuff(j, c->td); c->pred += jrecv(j, t & 15); b[0] = c->pred * (1 << al); } else if (jbits(j, 1)) b[0] |= 1 << al; return; }
    if (!ah) { if (j->eob) { j->eob--; return; } for (int k = ss; k <= se; k++) { int rs = jhuff(j, 4 + c->ta), r = rs >> 4, s = rs & 15; if (!s) { if (r < 15) { j->eob = (1 << r) - 1 + jbits(j, r); break; } k += 15; continue; } k += r; if (k > 63) break; b[zz[k]] = jrecv(j, s) * (1 << al); } return; }
    int k = ss, p1 = 1 << al;
    if (!j->eob) for (; k <= se; k++) {
        int rs = jhuff(j, 4 + c->ta), r = rs >> 4, s = rs & 15, v = 0; if (s) v = jbits(j, 1) ? p1 : -p1; else if (r < 15) { j->eob = (1 << r) + jbits(j, r); break; }
        for (; k <= se; k++) { s16 *q = &b[zz[k]]; if (*q) { if (jbits(j, 1) && !(*q & p1)) *q += *q > 0 ? p1 : -p1; } else if (!r--) { if (v) *q = v; break; } }
    }
    if (j->eob) { for (; k <= se; k++) { s16 *q = &b[zz[k]]; if (*q && jbits(j, 1) && !(*q & p1)) *q += *q > 0 ? p1 : -p1; } j->eob--; }
}
static void idct(const s16 *in, const u16 *q, u8 *out, int st) {
    float t[64]; static const float C[8][8] = {
        {.353553f, .490393f, .461940f, .415735f, .353553f, .277785f, .191342f, .097545f}, {.353553f, .415735f, .191342f, -.097545f, -.353553f, -.490393f, -.461940f, -.277785f}, {.353553f, .277785f, -.191342f, -.490393f, -.353553f, .097545f, .461940f, .415735f}, {.353553f, .097545f, -.461940f, -.277785f, .353553f, .415735f, -.191342f, -.490393f},
        {.353553f, -.097545f, -.461940f, .277785f, .353553f, -.415735f, -.191342f, .490393f}, {.353553f, -.277785f, -.191342f, .490393f, -.353553f, -.097545f, .461940f, -.415735f}, {.353553f, -.415735f, .191342f, .097545f, -.353553f, .490393f, -.461940f, .277785f}, {.353553f, -.490393f, .461940f, -.415735f, .353553f, -.277785f, .191342f, -.097545f}};
    for (int v = 0; v < 8; v++) for (int x = 0; x < 8; x++) { float s = 0; for (int u = 0; u < 8; u++) s += C[x][u] * in[v * 8 + u] * q[v * 8 + u]; t[v * 8 + x] = s; }
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { float s = 128.5f; for (int v = 0; v < 8; v++) s += C[y][v] * t[v * 8 + x]; out[y * st + x] = CLAMP(s, 0, 255); }
}
static bool jpeg(const u8 *d, u64 n, surf *o) {
    struct jpg *j = calloc(1, sizeof *j); const u8 *p = d + 2, *e = d + n; bool ok = false;
    while (p + 4 <= e) {
        if (*p != 0xff) { p++; continue; }
        int m = p[1]; if (m == 0xff) { p++; continue; } if (m == 0 || (m >= 0xd0 && m <= 0xd8)) { p += 2; continue; } if (m == 0xd9) break;
        int l = p[2] << 8 | p[3]; const u8 *s = p + 4, *se = p + 2 + l; if (se > e) break; p = se;
        if (m == 0xdb) while (s < se) { int t = *s++; for (int i = 0; i < 64; i++) { j->q[t & 3][zz[i]] = t >> 4 ? s[0] << 8 | s[1] : *s; s += t >> 4 ? 2 : 1; } }
        else if (m == 0xc4) while (s + 17 <= se) {
            int t = (*s >> 4 & 1) * 4 + (*s & 3), k = 0, code = 0; s++; j->ht[t].cnt[0] = 0; memcpy(j->ht[t].cnt + 1, s, 16); s += 16; for (int i = 1; i < 17; i++) k += j->ht[t].cnt[i]; if (k > 256) goto out; memcpy(j->ht[t].sym, s, k); s += k; memset(j->ht[t].fast, 0, 1024); k = 0;
            for (int i = 1; i < 17; i++) { int c = j->ht[t].cnt[i]; j->ht[t].ptr[i] = k; j->ht[t].min[i] = code; if (i < 10) for (int q = 0; q < c; q++) for (int z = 0; z < 1 << (9 - i); z++) j->ht[t].fast[((code + q) << (9 - i) | z) & 511] = i << 8 | j->ht[t].sym[k + q]; k += c; code += c; j->ht[t].maxc[i] = c ? code - 1 : -1; code <<= 1; }
        } else if (m == 0xdd) j->ri = s[0] << 8 | s[1];
        else if (m == 0xc0 || m == 0xc1 || m == 0xc2) {
            j->prog = m == 0xc2; j->h = s[1] << 8 | s[2]; j->w = s[3] << 8 | s[4]; j->nc = s[5]; if (s[0] != 8 || !j->w || !j->h || (j->nc != 1 && j->nc != 3) || j->w > 16384 || j->h > 16384 || j->c[0].co) goto out; j->hm = j->vm = 1;
            for (int i = 0; i < j->nc; i++) { struct comp *c = &j->c[i]; c->id = s[6 + i * 3]; c->h = s[7 + i * 3] >> 4; c->v = s[7 + i * 3] & 15; c->tq = s[8 + i * 3] & 3; if (!c->h || !c->v || c->h > 4 || c->v > 4) goto out; j->hm = MAX(j->hm, c->h); j->vm = MAX(j->vm, c->v); }
            for (int i = 0; i < j->nc; i++) { struct comp *c = &j->c[i]; c->bw = (j->w + 8 * j->hm - 1) / (8 * j->hm) * c->h; c->bh = (j->h + 8 * j->vm - 1) / (8 * j->vm) * c->v; c->co = calloc((u64)c->bw * c->bh * 64, 2); }
        } else if (m == 0xda && j->nc) {
            int ns = *s++; struct comp *sc[4]; if (ns < 1 || ns > 4) goto out; for (int i = 0; i < ns; i++, s += 2) { sc[i] = 0; for (int k = 0; k < j->nc; k++) if (j->c[k].id == s[0]) sc[i] = &j->c[k]; if (!sc[i]) goto out; sc[i]->td = s[1] >> 4 & 3; sc[i]->ta = s[1] & 3; sc[i]->pred = 0; }
            int ss = s[0], sp = MIN(s[1], 63), ah = s[2] >> 4, al = s[2] & 15; j->p = se; j->e = e; j->b = 0; j->n = 0; j->mark = false; j->eob = 0;
            int mw = (j->w + 8 * j->hm - 1) / (8 * j->hm), mh = (j->h + 8 * j->vm - 1) / (8 * j->vm); struct comp *c = sc[0]; if (ns == 1) { mw = ((j->w * c->h + j->hm - 1) / j->hm + 7) / 8; mh = ((j->h * c->v + j->vm - 1) / j->vm + 7) / 8; }
            for (int i = 0; i < mw * mh; i++) {
                if (j->ri && i && i % j->ri == 0) { j->b = 0; j->n = 0; j->mark = false; while (j->p + 1 < e && !(j->p[0] == 0xff && j->p[1] >= 0xd0 && j->p[1] <= 0xd7)) { if (j->p[0] == 0xff && j->p[1] && j->p[1] != 0xff) break; j->p++; } if (j->p + 1 < e && j->p[1] >= 0xd0 && j->p[1] <= 0xd7) j->p += 2; j->eob = 0; for (int k = 0; k < ns; k++) sc[k]->pred = 0; }
                int mx = i % mw, my = i / mw;
                if (ns == 1) jblock(j, c, c->co + ((u64)my * c->bw + mx) * 64, ss, sp, ah, al);
                else for (int k = 0; k < ns; k++) for (int v = 0; v < sc[k]->v; v++) for (int h = 0; h < sc[k]->h; h++) jblock(j, sc[k], sc[k]->co + ((u64)(my * sc[k]->v + v) * sc[k]->bw + mx * sc[k]->h + h) * 64, ss, sp, ah, al);
            }
            p = j->p; ok = true;
        }
    }
    if (!ok) goto out;
    for (int i = 0; i < j->nc; i++) { struct comp *c = &j->c[i]; c->w = c->bw * 8; c->out = malloc((u64)c->w * c->bh * 8); for (int y = 0; y < c->bh; y++) for (int x = 0; x < c->bw; x++) idct(c->co + ((u64)y * c->bw + x) * 64, j->q[c->tq], c->out + (u64)y * 8 * c->w + x * 8, c->w); }
    *o = surf_new(j->w, j->h);
    for (int y = 0; y < j->h; y++) for (int x = 0; x < j->w; x++) {
        int v[3] = {0, 128, 128}; for (int i = 0; i < j->nc; i++) { struct comp *c = &j->c[i]; v[i] = c->out[(u64)(y * c->v / j->vm) * c->w + x * c->h / j->hm]; }
        float Y = v[0], cb = v[1] - 128, cr = v[2] - 128; int r = CLAMP(Y + 1.402f * cr + .5f, 0, 255), g = CLAMP(Y - .344136f * cb - .714136f * cr + .5f, 0, 255), b = CLAMP(Y + 1.772f * cb + .5f, 0, 255); o->px[(u64)y * j->w + x] = 0xff000000 | r << 16 | g << 8 | b;
    }
out:
    for (int i = 0; i < 4; i++) { free(j->c[i].co); free(j->c[i].out); }
    free(j); return ok;
}
static bool bmp(const u8 *d, u64 n, surf *o) {
    if (n < 54) return false;
    u32 off; s32 w, h; memcpy(&off, d + 10, 4); memcpy(&w, d + 18, 4); memcpy(&h, d + 22, 4); int bp = d[28] / 8; bool up = h > 0; h = up ? h : -h; if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || bp < 3) return false;
    u64 st = (w * bp + 3) & ~3; if (off + st * h > n) return false;
    *o = surf_new(w, h); for (int y = 0; y < h; y++) { const u8 *l = d + off + st * (up ? h - 1 - y : y); for (int x = 0; x < w; x++, l += bp) o->px[(u64)y * w + x] = 0xff000000 | l[2] << 16 | l[1] << 8 | l[0]; } return true;
}
bool image_load(const char *path, surf *o) {
    u64 n; u8 *d = (u8 *)read_file(path, &n); if (!d) return false;
    bool r = n > 64 && (!memcmp(d, "\x89PNG", 4) ? png(d, n, o) : d[0] == 0xff && d[1] == 0xd8 ? jpeg(d, n, o) : d[0] == 'B' && d[1] == 'M' ? bmp(d, n, o) : false); free(d); return r;
}
