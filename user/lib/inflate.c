// Deflate decoder: a 64-bit bit buffer and 10-bit lookup tables.
#include "u.h"
#define TB 10
struct huff { u16 fast[1 << TB]; u16 count[16], sym[288]; u32 first[17]; int off[17]; };     // fast: symbol << 4 | length, 0 = longer code
static u32 rev(u32 v, int n) { u32 r = 0; while (n--) { r = r << 1 | (v & 1); v >>= 1; } return r; }
static bool build(struct huff *h, const u8 *l, int n) {
    memset(h, 0, sizeof *h); for (int i = 0; i < n; i++) h->count[l[i]]++; h->count[0] = 0; u32 code = 0, next[16]; int o = 0; for (int i = 1; i < 16; i++) { code = (code + h->count[i - 1]) << 1; h->first[i] = next[i] = code; h->off[i] = o; o += h->count[i]; if (code + h->count[i] > 1u << i) return false; }
    int at[16]; for (int i = 0; i < 16; i++) at[i] = h->off[i]; for (int i = 0; i < n; i++) if (l[i]) { h->sym[at[l[i]]++] = i; u32 c = rev(next[l[i]]++, l[i]); if (l[i] <= TB) for (u32 k = c; k < 1u << TB; k += 1u << l[i]) h->fast[k] = i << 4 | l[i]; } return true; }
struct in { const u8 *p, *e; u64 b; int n; };
static inline void fill(struct in *s) { while (s->n <= 56) { if (s->p < s->e) s->b |= (u64)*s->p << s->n; s->p++; s->n += 8; } }
static inline u32 bits(struct in *s, int n) { u32 v = s->b & ((1ull << n) - 1); s->b >>= n; s->n -= n; return v; }
static inline int code(struct in *s, struct huff *h) { u32 f = h->fast[s->b & ((1 << TB) - 1)]; if (f) { s->b >>= f & 15; s->n -= f & 15; return f >> 4; } u32 c = rev(s->b & ((1 << TB) - 1), TB); u64 b = s->b >> TB; for (int l = TB + 1; l < 16; l++) { c = c << 1 | (b & 1); b >>= 1; if (c - h->first[l] < h->count[l]) { s->b >>= l; s->n -= l; return h->sym[h->off[l] + c - h->first[l]]; } } return -1; }
s64 inflate_used(const u8 *in, u64 n, u8 *out, u64 cap, u64 *used) {        // raw deflate; returns bytes written or -1; used = input consumed
    static const u16 lb[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, db[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577}; static const u8 le[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0}, ord[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    struct in s = {in, in + n, 0, 0}; u64 o = 0; static struct huff L, D; int last;
    do { fill(&s); last = bits(&s, 1); int t = bits(&s, 2); if (t == 3) return -1;
        if (!t) { bits(&s, s.n & 7); s.p -= s.n / 8; s.b = 0; s.n = 0; if (s.p + 4 > s.e) return -1; u32 l = s.p[0] | s.p[1] << 8; s.p += 4; if (s.p + l > s.e || o + l > cap) return -1; memcpy(out + o, s.p, l); o += l; s.p += l; continue; }
        u8 l[320] = {0}; if (t == 1) { for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; build(&L, l, 288); memset(l, 5, 30); build(&D, l, 30); }
        else { int nl = bits(&s, 5) + 257, nd = bits(&s, 5) + 1, nc = bits(&s, 4) + 4; for (int i = 0; i < nc; i++) { fill(&s); l[ord[i]] = bits(&s, 3); } if (!build(&L, l, 19)) return -1; memset(l, 0, 19); for (int i = 0; i < nl + nd;) { fill(&s); int c = code(&s, &L), r = 1, v = 0; if (c < 0 || s.p > s.e + 16) return -1; if (c < 16) v = c; else if (c == 16) { if (!i) return -1; v = l[i - 1]; r = 3 + bits(&s, 2); } else r = c == 17 ? 3 + bits(&s, 3) : 11 + bits(&s, 7); if (i + r > nl + nd) return -1; while (r--) l[i++] = v; } if (!build(&D, l + nl, nd) || !build(&L, l, nl)) return -1; }
        for (;;) { fill(&s); int c = code(&s, &L); if (c < 256) { if (c < 0 || o >= cap || s.p > s.e + 16) return -1; out[o++] = c; c = code(&s, &L); if (c < 256) { if (c < 0 || o >= cap) return -1; out[o++] = c; continue; } fill(&s); }
            if (c == 256) break; c -= 257; if (c > 28) return -1; u32 len = lb[c] + bits(&s, le[c]); int d = code(&s, &D); if (d < 0 || d > 29) return -1; if (s.n < 14) fill(&s); u32 dist = db[d] + bits(&s, d < 2 ? 0 : d / 2 - 1); if (dist > o || o + len > cap) return -1;
            if (dist >= 8 && o + len + 8 <= cap) { u8 *q = out + o; for (u32 k = 0; k < len; k += 8) { u64 v; memcpy(&v, q + k - dist, 8); memcpy(q + k, &v, 8); } o += len; } else for (; len--; o++) out[o] = out[o - dist]; }
    } while (!last);
    if (used) *used = s.p - in - s.n / 8; return o;
}
s64 inflate(const u8 *in, u64 n, u8 *out, u64 cap) { return inflate_used(in, n, out, cap, 0); }
