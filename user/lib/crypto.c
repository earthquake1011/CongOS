#include "crypto.h"
#include <immintrin.h>
#define TGT(x) __attribute__((target(x)))
typedef unsigned __int128 u128;
static u64 be64(const u8 *p) { u64 v; memcpy(&v, p, 8); return __builtin_bswap64(v); } static void pb64(u8 *p, u64 v) { v = __builtin_bswap64(v); memcpy(p, &v, 8); }
// ---------------------------------------------------------------- SHA-2. Round constants are derived, not typed in: fractional parts of cube roots of primes.
static u64 K5[80]; static u32 K2[64] __attribute__((aligned(16))); static u32 I2[8]; static u64 I5[2][8]; static bool ready, has_ni;
static u64 frac_root(u32 p, int k) {                                // first 64 fractional bits of the k-th root of p, by bisection
    u128 lo = 0, hi = (u128)32 << 64; while (hi - lo > 1) { u128 m = lo + (hi - lo) / 2; u64 a = m >> 64, b = m; u64 t[2] = {b, a}, r[6] = {1, 0, 0, 0, 0, 0}; for (int q = 0; q < k; q++) { u64 z[6] = {0}; for (int i = 0; i < 6; i++) { u64 c = 0; for (int j = 0; j < 2 && i + j < 6; j++) { u128 v = (u128)r[i] * t[j] + z[i + j] + c; z[i + j] = v; c = v >> 64; } if (i + 2 < 6) { for (int j = i + 2; c && j < 6; j++) { u128 v = (u128)z[j] + c; z[j] = v; c = v >> 64; } } } memcpy(r, z, 48); } bool big = false; for (int i = 5; i > k; i--) big |= r[i] != 0; if (big || r[k] >= p) hi = m; else lo = m; } return lo;
}
static void setup(void) { if (ready) return; int n = 0; for (u32 p = 2; n < 80; p++) { bool ok = true; for (u32 d = 2; d * d <= p; d++) if (p % d == 0) ok = false; if (ok) K5[n++] = frac_root(p, 3); } for (int i = 0; i < 64; i++) K2[i] = K5[i] >> 32; static const u8 pr[16] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53}; for (int i = 0; i < 16; i++) { I5[i / 8][i & 7] = frac_root(pr[i], 2); if (i < 8) I2[i] = I5[0][i] >> 32; } u32 a = 7, b, c = 0, d; __asm__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d)); has_ni = b >> 29 & 1; ready = true; }
#define RR(x, n) ((x) >> (n) | (x) << (sizeof(x) * 8 - (n)))
TGT("sha,sse4.1") static void sha2_ni(u32 *h, const u8 *p, u64 blocks) {
    const __m128i sw = _mm_set_epi64x(0x0c0d0e0f08090a0b, 0x0405060700010203); __m128i t = _mm_shuffle_epi32(_mm_loadu_si128((void *)h), 0xb1), s1 = _mm_shuffle_epi32(_mm_loadu_si128((void *)(h + 4)), 0x1b), s0 = _mm_alignr_epi8(t, s1, 8); s1 = _mm_blend_epi16(s1, t, 0xf0);
    for (; blocks--; p += 64) { __m128i a = s0, b = s1, m[4]; for (int i = 0; i < 4; i++) m[i] = _mm_shuffle_epi8(_mm_loadu_si128((void *)(p + i * 16)), sw);
        for (int i = 0; i < 16; i++) { __m128i w = m[i & 3], k = _mm_add_epi32(w, _mm_load_si128((void *)(K2 + i * 4))); s1 = _mm_sha256rnds2_epu32(s1, s0, k); s0 = _mm_sha256rnds2_epu32(s0, s1, _mm_shuffle_epi32(k, 0x0e)); __m128i x = _mm_sha256msg1_epu32(m[i & 3], m[(i + 1) & 3]); x = _mm_add_epi32(x, _mm_alignr_epi8(m[(i + 3) & 3], m[(i + 2) & 3], 4)); m[i & 3] = _mm_sha256msg2_epu32(x, m[(i + 3) & 3]); }
        s0 = _mm_add_epi32(s0, a); s1 = _mm_add_epi32(s1, b); }
    t = _mm_shuffle_epi32(s0, 0x1b); s1 = _mm_shuffle_epi32(s1, 0xb1); s0 = _mm_blend_epi16(t, s1, 0xf0); s1 = _mm_alignr_epi8(s1, t, 8); _mm_storeu_si128((void *)h, s0); _mm_storeu_si128((void *)(h + 4), s1);
}
#define ROUNDS(T, N, k, S0a, S0b, S0c, S1a, S1b, S1c, B0, B1, B2, B3, A0, A1, A2, A3) \
    for (int i = 16; i < N; i++) w[i] = w[i - 16] + w[i - 7] + (RR(w[i - 15], S0a) ^ RR(w[i - 15], S0b) ^ w[i - 15] >> S0c) + (RR(w[i - 2], S1a) ^ RR(w[i - 2], S1b) ^ w[i - 2] >> S1c); \
    T s[8]; memcpy(s, h, sizeof s); for (int i = 0; i < N; i++) { T a = s[7] + (RR(s[4], B0) ^ RR(s[4], B1) ^ RR(s[4], B2)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i], b = (RR(s[0], A0) ^ RR(s[0], A1) ^ RR(s[0], A2)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2])); s[7] = s[6]; s[6] = s[5]; s[5] = s[4]; s[4] = s[3] + a; s[3] = s[2]; s[2] = s[1]; s[1] = s[0]; s[0] = a + b; } for (int i = 0; i < 8; i++) h[i] += s[i];
static void sha2_blk(u32 *h, const u8 *p, u64 blocks) { if (has_ni) { sha2_ni(h, p, blocks); return; } for (; blocks--; p += 64) { u32 w[64]; for (int i = 0; i < 16; i++) { u32 v; memcpy(&v, p + i * 4, 4); w[i] = __builtin_bswap32(v); } ROUNDS(u32, 64, K2, 7, 18, 3, 17, 19, 10, 6, 11, 25, 0, 2, 13, 22, 0) } }
static void sha5_blk(u64 *h, const u8 *p, u64 blocks) { for (; blocks--; p += 128) { u64 w[80]; for (int i = 0; i < 16; i++) w[i] = be64(p + i * 8); ROUNDS(u64, 80, K5, 1, 8, 7, 19, 61, 6, 14, 18, 41, 0, 28, 34, 39, 0) } }
void sha256_init(sha256 *s) { setup(); memcpy(s->h, I2, 32); s->n = 0; }
void sha256_add(sha256 *s, const void *d, u64 n) { const u8 *p = d; u32 k = s->n & 63; s->n += n; if (k) { u32 c = MIN(64 - k, n); memcpy(s->b + k, p, c); p += c; n -= c; if (k + c < 64) return; sha2_blk(s->h, s->b, 1); } sha2_blk(s->h, p, n / 64); memcpy(s->b, p + (n & ~63ull), n & 63); }
void sha256_end(sha256 *s, u8 *o) { u64 bits = s->n * 8; u8 z[72] = {0x80}; int k = s->n & 63, pad = (k < 56 ? 56 : 120) - k; pb64(z + pad, bits); sha256_add(s, z, pad + 8); for (int i = 0; i < 8; i++) { u32 v = __builtin_bswap32(s->h[i]); memcpy(o + i * 4, &v, 4); } }
void sha512_init(sha512 *s, int out) { setup(); memcpy(s->h, I5[out == 48], 64); s->n = 0; s->out = out; }
void sha512_add(sha512 *s, const void *d, u64 n) { const u8 *p = d; u32 k = s->n & 127; s->n += n; if (k) { u32 c = MIN(128 - k, n); memcpy(s->b + k, p, c); p += c; n -= c; if (k + c < 128) return; sha5_blk(s->h, s->b, 1); } sha5_blk(s->h, p, n / 128); memcpy(s->b, p + (n & ~127ull), n & 127); }
void sha512_end(sha512 *s, u8 *o) { u64 bits = s->n * 8; u8 z[144] = {0x80}; int k = s->n & 127, pad = (k < 112 ? 120 : 248) - k; pb64(z + pad, bits); sha512_add(s, z, pad + 8); for (int i = 0; i < s->out / 8; i++) pb64(o + i * 8, s->h[i]); }
void hash(int l, const void *d, u64 n, u8 *o) { if (l == 32) { sha256 s; sha256_init(&s); sha256_add(&s, d, n); sha256_end(&s, o); } else { sha512 s; sha512_init(&s, l); sha512_add(&s, d, n); sha512_end(&s, o); } }
void hmac(int l, const u8 *key, int kl, const void *d, u64 n, u8 *o) {
    int B = l == 32 ? 64 : 128; u8 k[128] = {0}, a[128], in[64]; if (kl > B) hash(l, key, kl, k); else memcpy(k, key, kl);
    for (int pass = 0; pass < 2; pass++) { for (int i = 0; i < B; i++) a[i] = k[i] ^ (pass ? 0x5c : 0x36); const void *m = pass ? in : d; u64 ml = pass ? (u64)l : n; if (l == 32) { sha256 s; sha256_init(&s); sha256_add(&s, a, B); sha256_add(&s, m, ml); sha256_end(&s, pass ? o : in); } else { sha512 s; sha512_init(&s, l); sha512_add(&s, a, B); sha512_add(&s, m, ml); sha512_end(&s, pass ? o : in); } }
}
void sha1(const void *d, u64 n, u8 *o) {
    u32 h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0}; const u8 *p = d; u8 z[128] = {0}; u64 full = n / 64, tail = n % 64; memcpy(z, p + full * 64, tail); z[tail] = 0x80; int tb = tail < 56 ? 1 : 2; pb64(z + tb * 64 - 8, n * 8);
#define RL(x, k) ((x) << (k) | (x) >> (32 - (k)))
    for (u64 i = 0; i < full + tb; i++) { const u8 *q = i < full ? p + i * 64 : z + (i - full) * 64; u32 w[80], a = h[0], b = h[1], c = h[2], e = h[3], f = h[4]; for (int j = 0; j < 16; j++) { u32 v; memcpy(&v, q + j * 4, 4); w[j] = __builtin_bswap32(v); } for (int j = 16; j < 80; j++) w[j] = RL(w[j - 3] ^ w[j - 8] ^ w[j - 14] ^ w[j - 16], 1); for (int j = 0; j < 80; j++) { u32 t = RL(a, 5) + f + w[j] + (j < 20 ? ((b & c) | (~b & e)) + 0x5a827999 : j < 40 ? (b ^ c ^ e) + 0x6ed9eba1 : j < 60 ? ((b & c) | (b & e) | (c & e)) + 0x8f1bbcdc : (b ^ c ^ e) + 0xca62c1d6); f = e; e = c; c = RL(b, 30); b = a; a = t; } h[0] += a; h[1] += b; h[2] += c; h[3] += e; h[4] += f; }
    for (int i = 0; i < 5; i++) { u32 v = __builtin_bswap32(h[i]); memcpy(o + i * 4, &v, 4); }
}
// ---------------------------------------------------------------- AES-GCM with AES-NI and carry-less multiplication. GHASH is computed as POLYVAL (RFC 8452, appendix A).
#define V __m128i
#define LD(p) _mm_loadu_si128((const V *)(p))
#define ST(p, v) _mm_storeu_si128((V *)(p), v)
TGT("aes,pclmul") static inline V rev(V x) { return _mm_shuffle_epi8(x, _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)); }
TGT("aes,pclmul") static inline V reduce(V lo, V hi) { const V p = _mm_set_epi64x(0xc200000000000000, 1); V t = _mm_clmulepi64_si128(lo, p, 0x10); lo = _mm_xor_si128(_mm_shuffle_epi32(lo, 0x4e), t); t = _mm_clmulepi64_si128(lo, p, 0x10); lo = _mm_xor_si128(_mm_shuffle_epi32(lo, 0x4e), t); return _mm_xor_si128(hi, lo); }
TGT("aes,pclmul") static inline void mulacc(V a, V b, V *lo, V *hi) { V m = _mm_xor_si128(_mm_clmulepi64_si128(a, b, 0x01), _mm_clmulepi64_si128(a, b, 0x10)); *lo = _mm_xor_si128(*lo, _mm_xor_si128(_mm_clmulepi64_si128(a, b, 0), _mm_slli_si128(m, 8))); *hi = _mm_xor_si128(*hi, _mm_xor_si128(_mm_clmulepi64_si128(a, b, 0x11), _mm_srli_si128(m, 8))); }
TGT("aes,pclmul") static inline V enc1(gcm *g, V x) { x = _mm_xor_si128(x, LD(g->rk[0])); for (int i = 1; i < g->rounds; i++) x = _mm_aesenc_si128(x, LD(g->rk[i])); return _mm_aesenclast_si128(x, LD(g->rk[g->rounds])); }
TGT("aes,pclmul") void gcm_init(gcm *g, const u8 *k, int kl) {
    int nk = kl / 4; g->rounds = nk + 6; u32 w[60]; memcpy(w, k, kl); u32 rc = 1;
    for (int i = nk; i < 4 * (g->rounds + 1); i++) { u32 t = w[i - 1]; if (i % nk == 0) { V x = _mm_aeskeygenassist_si128(_mm_set1_epi32(t), 0); t = _mm_extract_epi32(x, 1) ^ rc; rc = rc << 1 ^ (rc >> 7) * 0x11b; } else if (nk > 6 && i % nk == 4) t = _mm_extract_epi32(_mm_aeskeygenassist_si128(_mm_set1_epi32(t), 0), 0); w[i] = w[i - nk] ^ t; }
    memcpy(g->rk, w, 16 * (g->rounds + 1)); V h = rev(enc1(g, _mm_setzero_si128())); u64 l = _mm_extract_epi64(h, 0), u = _mm_extract_epi64(h, 1), c = u >> 63; u = u << 1 | l >> 63; l = l << 1; if (c) { u ^= 0xc200000000000000; l ^= 1; } h = _mm_set_epi64x(u, l);
    V p = h; for (int i = 0; i < 8; i++) { ST(g->h[i], p); V lo = _mm_setzero_si128(), hi = lo; mulacc(p, h, &lo, &hi); p = reduce(lo, hi); }
}
TGT("aes,pclmul") static V absorb(gcm *g, V y, const u8 *p, u64 n) {
    while (n >= 128) { V lo = _mm_setzero_si128(), hi = lo; for (int i = 0; i < 8; i++) { V x = rev(LD(p + i * 16)); if (!i) x = _mm_xor_si128(x, y); mulacc(x, LD(g->h[7 - i]), &lo, &hi); } y = reduce(lo, hi); p += 128; n -= 128; }
    while (n) { u8 b[16] = {0}; u32 c = MIN(n, 16); memcpy(b, p, c); V lo = _mm_setzero_si128(), hi = lo; mulacc(_mm_xor_si128(y, rev(LD(b))), LD(g->h[0]), &lo, &hi); y = reduce(lo, hi); p += c; n -= c; } return y;
}
TGT("aes,pclmul") static void ctr(gcm *g, const u8 *iv, u8 *d, u64 n) {
    V c = _mm_setr_epi8(iv[0], iv[1], iv[2], iv[3], iv[4], iv[5], iv[6], iv[7], iv[8], iv[9], iv[10], iv[11], 0, 0, 0, 0); u32 k = 2; int R = g->rounds; V rk[15]; for (int i = 0; i <= R; i++) rk[i] = LD(g->rk[i]);
    for (; n >= 128; n -= 128, d += 128) { V b[8]; for (int i = 0; i < 8; i++) b[i] = _mm_xor_si128(_mm_insert_epi32(c, __builtin_bswap32(k++), 3), rk[0]);
#pragma clang loop unroll(full)
        for (int r = 1; r < 10; r++) for (int i = 0; i < 8; i++) b[i] = _mm_aesenc_si128(b[i], rk[r]);
        for (int r = 10; r < R; r++) for (int i = 0; i < 8; i++) b[i] = _mm_aesenc_si128(b[i], rk[r]);
        for (int i = 0; i < 8; i++) ST(d + i * 16, _mm_xor_si128(LD(d + i * 16), _mm_aesenclast_si128(b[i], rk[R]))); }
    while (n) { u8 b[16]; ST(b, enc1(g, _mm_insert_epi32(c, __builtin_bswap32(k++), 3))); u32 m = MIN(n, 16); for (u32 i = 0; i < m; i++) d[i] ^= b[i]; d += m; n -= m; }
}
TGT("aes,pclmul") static void tag_of(gcm *g, const u8 *iv, const void *aad, u32 al, const u8 *d, u64 n, u8 *t) { V y = absorb(g, absorb(g, _mm_setzero_si128(), aad, al), d, n); u8 l[16]; pb64(l, (u64)al * 8); pb64(l + 8, n * 8); y = absorb(g, y, l, 16); u8 c[16]; memcpy(c, iv, 12); c[12] = c[13] = c[14] = 0; c[15] = 1; ST(t, _mm_xor_si128(rev(y), enc1(g, LD(c)))); }
void gcm_seal(gcm *g, const u8 *iv, const void *aad, u32 al, u8 *d, u64 n, u8 *tag) { ctr(g, iv, d, n); tag_of(g, iv, aad, al, d, n, tag); }
bool gcm_open(gcm *g, const u8 *iv, const void *aad, u32 al, u8 *d, u64 n, const u8 *tag) { u8 t[16], x = 0; tag_of(g, iv, aad, al, d, n, t); for (int i = 0; i < 16; i++) x |= t[i] ^ tag[i]; if (x) return false; ctr(g, iv, d, n); return true; }
// ---------------------------------------------------------------- Curve25519: field elements of five 51-bit limbs
typedef struct { u64 v[5]; } fe;
#define M51 ((1ull << 51) - 1)
static fe fe_carry(fe a) { for (int k = 0; k < 2; k++) for (int i = 0; i < 5; i++) { u64 c = a.v[i] >> 51; a.v[i] &= M51; if (i < 4) a.v[i + 1] += c; else a.v[0] += c * 19; } return a; }
static fe fe_add(fe a, fe b) { for (int i = 0; i < 5; i++) a.v[i] += b.v[i]; return fe_carry(a); } static fe fe_sub(fe a, fe b) { a.v[0] += 0xfffffffffffda * 2 - b.v[0]; for (int i = 1; i < 5; i++) a.v[i] += 0xffffffffffffe * 2 - b.v[i]; return fe_carry(a); }
static fe fe_mul(fe a, fe b) { u128 t[5]; const u64 *x = a.v, *y = b.v; u64 y1 = y[1] * 19, y2 = y[2] * 19, y3 = y[3] * 19, y4 = y[4] * 19;
    t[0] = (u128)x[0] * y[0] + (u128)x[1] * y4 + (u128)x[2] * y3 + (u128)x[3] * y2 + (u128)x[4] * y1; t[1] = (u128)x[0] * y[1] + (u128)x[1] * y[0] + (u128)x[2] * y4 + (u128)x[3] * y3 + (u128)x[4] * y2; t[2] = (u128)x[0] * y[2] + (u128)x[1] * y[1] + (u128)x[2] * y[0] + (u128)x[3] * y4 + (u128)x[4] * y3; t[3] = (u128)x[0] * y[3] + (u128)x[1] * y[2] + (u128)x[2] * y[1] + (u128)x[3] * y[0] + (u128)x[4] * y4; t[4] = (u128)x[0] * y[4] + (u128)x[1] * y[3] + (u128)x[2] * y[2] + (u128)x[3] * y[1] + (u128)x[4] * y[0];
    fe r; u64 c = 0; for (int i = 0; i < 5; i++) { t[i] += c; r.v[i] = (u64)t[i] & M51; c = t[i] >> 51; } r.v[0] += c * 19; r.v[1] += r.v[0] >> 51; r.v[0] &= M51; return r; }
static fe fe_pow(fe a, const u8 *e) { fe r = {{1}}; for (int i = 254; i >= 0; i--) { r = fe_mul(r, r); if (e[i / 8] >> (i & 7) & 1) r = fe_mul(r, a); } return r; }   // public exponents only
static fe fe_inv(fe a) { u8 e[32]; memset(e, 0xff, 32); e[0] = 0xeb; e[31] = 0x7f; return fe_pow(a, e); }
static fe fe_get(const u8 *p) { u64 w[4]; memcpy(w, p, 32); return (fe){{w[0] & M51, (w[0] >> 51 | w[1] << 13) & M51, (w[1] >> 38 | w[2] << 26) & M51, (w[2] >> 25 | w[3] << 39) & M51, w[3] >> 12 & M51}}; }
static void fe_put(u8 *o, fe a) { a = fe_carry(fe_carry(a)); u64 q = (a.v[0] + 19) >> 51; for (int i = 1; i < 5; i++) q = (a.v[i] + q) >> 51; a.v[0] += 19 * q; for (int i = 0; i < 4; i++) { a.v[i + 1] += a.v[i] >> 51; a.v[i] &= M51; } a.v[4] &= M51; u64 w[4] = {a.v[0] | a.v[1] << 51, a.v[1] >> 13 | a.v[2] << 38, a.v[2] >> 26 | a.v[3] << 25, a.v[3] >> 39 | a.v[4] << 12}; memcpy(o, w, 32); }
static void fe_swap(fe *a, fe *b, u64 c) { c = -c; for (int i = 0; i < 5; i++) { u64 t = c & (a->v[i] ^ b->v[i]); a->v[i] ^= t; b->v[i] ^= t; } }
void x25519(u8 *out, const u8 *k, const u8 *u) {                    // Montgomery ladder, no secret-dependent branches
    u8 e[32]; memcpy(e, k, 32); e[0] &= 248; e[31] = (e[31] & 127) | 64; fe x1 = fe_get(u), x2 = {{1}}, z2 = {{0}}, x3 = x1, z3 = {{1}}, a24 = {{121665}}; u64 sw = 0;
    for (int t = 254; t >= 0; t--) { u64 b = e[t / 8] >> (t & 7) & 1; fe_swap(&x2, &x3, sw ^ b); fe_swap(&z2, &z3, sw ^ b); sw = b; fe A = fe_add(x2, z2), AA = fe_mul(A, A), B = fe_sub(x2, z2), BB = fe_mul(B, B), E = fe_sub(AA, BB), C = fe_add(x3, z3), D = fe_sub(x3, z3), DA = fe_mul(D, A), CB = fe_mul(C, B), s = fe_add(DA, CB), d = fe_sub(DA, CB); x3 = fe_mul(s, s); z3 = fe_mul(x1, fe_mul(d, d)); x2 = fe_mul(AA, BB); z2 = fe_mul(E, fe_add(AA, fe_mul(a24, E))); }
    fe_swap(&x2, &x3, sw); fe_swap(&z2, &z3, sw); fe_put(out, fe_mul(x2, fe_inv(z2)));
}
typedef struct { fe x, y, z, t; } ge; static fe D2;
static ge ge_add(ge p, ge q) { fe a = fe_mul(fe_sub(p.y, p.x), fe_sub(q.y, q.x)), b = fe_mul(fe_add(p.y, p.x), fe_add(q.y, q.x)), c = fe_mul(fe_mul(p.t, D2), q.t), d = fe_mul(p.z, q.z); d = fe_add(d, d); fe e = fe_sub(b, a), f = fe_sub(d, c), g = fe_add(d, c), h = fe_add(b, a); return (ge){fe_mul(e, f), fe_mul(g, h), fe_mul(f, g), fe_mul(e, h)}; }   // complete formulas: also doubles
static bool ge_get(ge *r, const u8 *p) {
    static const u8 e38[32] = {0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f}, e14[32] = {0xfb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x1f};
    fe one = {{1}}, d = fe_sub((fe){{0}}, fe_mul((fe){{121665}}, fe_inv((fe){{121666}}))), y = fe_get(p), y2 = fe_mul(y, y), u = fe_sub(y2, one), v = fe_add(fe_mul(d, y2), one), w = fe_mul(u, fe_inv(v)), x = fe_pow(w, e38); D2 = fe_add(d, d); u8 a[32], b[32]; fe_put(a, fe_mul(x, x)); fe_put(b, w); if (memcmp(a, b, 32)) { x = fe_mul(x, fe_pow((fe){{2}}, e14)); fe_put(a, fe_mul(x, x)); if (memcmp(a, b, 32)) return false; }
    fe_put(a, x); if ((a[0] & 1) != p[31] >> 7) x = fe_sub((fe){{0}}, x); fe_put(a, y); memcpy(b, p, 32); b[31] &= 127; if (memcmp(a, b, 32)) return false; *r = (ge){x, y, one, fe_mul(x, y)}; return true;
}
// ---------------------------------------------------------------- Montgomery arithmetic for RSA and the NIST curves
#define ML 128
typedef struct { int k; u64 n[ML], rr[ML], inv; } mod;
static int cmpn(const u64 *a, const u64 *b, int k) { while (k--) if (a[k] != b[k]) return a[k] < b[k] ? -1 : 1; return 0; } static u64 subn(u64 *r, const u64 *a, const u64 *b, int k) { u64 c = 0; for (int i = 0; i < k; i++) { u128 d = (u128)a[i] - b[i] - c; r[i] = d; c = d >> 64 & 1; } return c; } static u64 addn(u64 *r, const u64 *a, const u64 *b, int k) { u64 c = 0; for (int i = 0; i < k; i++) { u128 d = (u128)a[i] + b[i] + c; r[i] = d; c = d >> 64; } return c; }
static bool zero(const u64 *a, int k) { while (k--) if (a[k]) return false; return true; } static void frombe(u64 *r, int k, const u8 *p, int n) { memset(r, 0, k * 8); for (int i = 0; i < n; i++) { int b = n - 1 - i; if (b / 8 < k) r[b / 8] |= (u64)p[i] << (b & 7) * 8; } } static void tobe(u8 *o, int n, const u64 *a) { for (int i = 0; i < n; i++) { int b = n - 1 - i; o[i] = a[b / 8] >> (b & 7) * 8; } }
static void mmul(const mod *m, u64 *r, const u64 *a, const u64 *b) { int k = m->k; u64 t[ML + 2]; memset(t, 0, (k + 2) * 8);
    for (int i = 0; i < k; i++) { u64 c = 0; for (int j = 0; j < k; j++) { u128 v = (u128)a[j] * b[i] + t[j] + c; t[j] = v; c = v >> 64; } u128 v = (u128)t[k] + c; t[k] = v; t[k + 1] = v >> 64; u64 q = t[0] * m->inv; v = (u128)q * m->n[0] + t[0]; c = v >> 64; for (int j = 1; j < k; j++) { v = (u128)q * m->n[j] + t[j] + c; t[j - 1] = v; c = v >> 64; } v = (u128)t[k] + c; t[k - 1] = v; t[k] = t[k + 1] + (u64)(v >> 64); }
    if (t[k] || cmpn(t, m->n, k) >= 0) subn(r, t, m->n, k); else memcpy(r, t, k * 8); }
static void madd(const mod *m, u64 *r, const u64 *a, const u64 *b) { if (addn(r, a, b, m->k) || cmpn(r, m->n, m->k) >= 0) subn(r, r, m->n, m->k); } static void msub(const mod *m, u64 *r, const u64 *a, const u64 *b) { if (subn(r, a, b, m->k)) addn(r, r, m->n, m->k); }
static void mod_init(mod *m, int k) { m->k = k; u64 x = 1; for (int i = 0; i < 6; i++) x *= 2 - m->n[0] * x; m->inv = -x; u64 *r = m->rr; memset(r, 0, k * 8); int top = k * 64 - 1; while (!(m->n[top / 64] >> (top & 63) & 1)) top--; r[top / 64] = 1ull << (top & 63); if (cmpn(r, m->n, k) >= 0) subn(r, r, m->n, k); for (int i = top; i < 2 * 64 * k; i++) madd(m, r, r, r); }   // n must be odd with n0 invertible
static void mpow(const mod *m, u64 *r, const u64 *a, const u64 *e, int bits) { u64 t[ML], one[ML] = {1}; mmul(m, t, one, m->rr); for (int i = bits - 1; i >= 0; i--) { mmul(m, t, t, t); if (e[i / 64] >> (i & 63) & 1) mmul(m, t, t, a); } memcpy(r, t, m->k * 8); }   // Montgomery form in and out
static void mgf(int hl, const u8 *seed, u8 *o, int n) { u8 b[68], h[64]; memcpy(b, seed, hl); for (u32 c = 0; n > 0; c++) { b[hl] = c >> 24; b[hl + 1] = c >> 16; b[hl + 2] = c >> 8; b[hl + 3] = c; hash(hl, b, hl + 4, h); int m = MIN(n, hl); for (int i = 0; i < m; i++) o[i] ^= h[i]; o += m; n -= m; } }
bool rsa_verify(const u8 *n, int nl, const u8 *e, int el, int hl, bool pss, const u8 *dg, const u8 *sig, int sl) {
    while (nl && !*n) n++, nl--; while (el && !*e) e++, el--; if (nl < 256 || nl > ML * 8 || el < 1 || el > 4 || sl != nl || !(n[nl - 1] & 1) || !(e[el - 1] & 1) || (el == 1 && *e < 3)) return false;
    static mod m; int k = (nl + 7) / 8; frombe(m.n, k, n, nl); mod_init(&m, k); u64 s[ML], x[1], one[ML] = {1}; frombe(s, k, sig, sl); if (cmpn(s, m.n, k) >= 0) return false; frombe(x, 1, e, el); mmul(&m, s, s, m.rr); mpow(&m, s, s, x, 64 - __builtin_clzll(x[0])); mmul(&m, s, s, one); u8 em[ML * 8]; tobe(em, nl, s);
    if (!pss && hl == 20) { static const u8 pre[] = {0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14}; u8 w[ML * 8]; memset(w, 0xff, nl); w[0] = 0; w[1] = 1; w[nl - 36] = 0; memcpy(w + nl - 35, pre, 15); memcpy(w + nl - 20, dg, 20); return !memcmp(w, em, nl); }
    if (!pss) { static const u8 pre[] = {0x30, 0, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0, 0x05, 0x00, 0x04, 0}; u8 w[ML * 8]; int t = 19 + hl; if (nl < t + 11) return false; memset(w, 0xff, nl); w[0] = 0; w[1] = 1; w[nl - t - 1] = 0; u8 *p = w + nl - t; memcpy(p, pre, 19); p[1] = 17 + hl; p[14] = hl == 32 ? 1 : hl == 48 ? 2 : 3; p[18] = hl; memcpy(p + 19, dg, hl); return !memcmp(w, em, nl); }
    int bits = nl * 8 - __builtin_clz((u32)n[0] << 24) - 1, l = (bits + 7) / 8; u8 *p = em + nl - l; if (l < nl && em[0]) return false; if (l < 2 * hl + 2 || p[l - 1] != 0xbc) return false; u8 top = 0xff >> (8 * l - bits); if (p[0] & ~top) return false; int db = l - hl - 1; u8 *h = p + db; mgf(hl, h, p, db); p[0] &= top; for (int i = 0; i < db - hl - 1; i++) if (p[i]) return false; if (p[db - hl - 1] != 1) return false;   // TLS and X.509 use a salt as long as the hash
    u8 b[8 + 128] = {0}, r[64]; memcpy(b + 8, dg, hl); memcpy(b + 8 + hl, p + db - hl, hl); hash(hl, b, 8 + 2 * hl, r); return !memcmp(r, h, hl);
}
struct curve { mod p, n; u64 b[6], gx[6], gy[6]; int k; bool ok; }; typedef struct { u64 x[6], y[6], z[6]; } pt; static struct curve cv[2];
static void hexto(u64 *r, int k, const char *h) { u8 b[48]; int n = k * 8; for (int i = 0; i < n; i++) { int v = 0; for (int j = 0; j < 2; j++) { char c = h[i * 2 + j]; v = v * 16 + (c <= '9' ? c - '0' : c - 'a' + 10); } b[i] = v; } frombe(r, k, b, n); }
static struct curve *curve(int bits) {
    struct curve *c = &cv[bits == 384]; if (c->ok) return c; int k = c->k = bits / 64;
    static const char *P[2][5] = {{"ffffffff00000001000000000000000000000000ffffffffffffffffffffffff", "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551", "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b", "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296", "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5"},
        {"fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff", "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973", "b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef", "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7", "3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f"}};
    const char **h = P[bits == 384]; hexto(c->p.n, k, h[0]); hexto(c->n.n, k, h[1]); mod_init(&c->p, k); mod_init(&c->n, k); hexto(c->b, k, h[2]); hexto(c->gx, k, h[3]); hexto(c->gy, k, h[4]); mmul(&c->p, c->b, c->b, c->p.rr); mmul(&c->p, c->gx, c->gx, c->p.rr); mmul(&c->p, c->gy, c->gy, c->p.rr); c->ok = true; return c;
}
static void pdbl(const mod *m, pt *r, const pt *p) { u64 d[6], g[6], b[6], a[6], t[6], u[6]; mmul(m, d, p->z, p->z); mmul(m, g, p->y, p->y); mmul(m, b, p->x, g); msub(m, t, p->x, d); madd(m, u, p->x, d); mmul(m, a, t, u); madd(m, t, a, a); madd(m, a, t, a); madd(m, b, b, b); madd(m, b, b, b); madd(m, u, p->y, p->z); mmul(m, u, u, u); msub(m, u, u, g); msub(m, r->z, u, d); mmul(m, t, a, a); madd(m, u, b, b); msub(m, r->x, t, u); msub(m, t, b, r->x); mmul(m, t, a, t); mmul(m, g, g, g); madd(m, g, g, g); madd(m, g, g, g); madd(m, g, g, g); msub(m, r->y, t, g); }
static void padd(const mod *m, pt *r, const pt *p, const pt *q) {
    if (zero(p->z, m->k)) { *r = *q; return; } if (zero(q->z, m->k)) { *r = *p; return; } u64 z1[6], z2[6], u1[6], u2[6], s1[6], s2[6], h[6], R[6], h2[6], h3[6], t[6], v[6]; mmul(m, z1, p->z, p->z); mmul(m, z2, q->z, q->z); mmul(m, u1, p->x, z2); mmul(m, u2, q->x, z1); mmul(m, t, p->y, q->z); mmul(m, s1, t, z2); mmul(m, t, q->y, p->z); mmul(m, s2, t, z1); msub(m, h, u2, u1); msub(m, R, s2, s1);
    if (zero(h, m->k)) { if (zero(R, m->k)) { pt c = *p; pdbl(m, r, &c); } else memset(r, 0, sizeof *r); return; } mmul(m, t, p->z, q->z); mmul(m, r->z, t, h); mmul(m, h2, h, h); mmul(m, h3, h2, h); mmul(m, v, u1, h2); mmul(m, t, R, R); msub(m, t, t, h3); msub(m, t, t, v); msub(m, r->x, t, v); msub(m, t, v, r->x); mmul(m, t, R, t); mmul(m, s1, s1, h3); msub(m, r->y, t, s1); }
bool ecdsa_verify(int bits, const u8 *pub, const u8 *dg, int dl, const u8 *rb, int rl, const u8 *sb, int sl) {
    struct curve *c = curve(bits); int k = c->k, B = k * 8; mod *p = &c->p, *n = &c->n; while (rl && !*rb) rb++, rl--; while (sl && !*sb) sb++, sl--; if (rl > B || sl > B) return false; u64 r[6], s[6], e[6], one[6] = {1}, t[6], u[6]; frombe(r, k, rb, rl); frombe(s, k, sb, sl); if (zero(r, k) || zero(s, k) || cmpn(r, n->n, k) >= 0 || cmpn(s, n->n, k) >= 0) return false;
    pt q = {0}, g = {0}, a = {0}, gq; frombe(q.x, k, pub, B); frombe(q.y, k, pub + B, B); if (cmpn(q.x, p->n, k) >= 0 || cmpn(q.y, p->n, k) >= 0) return false; mmul(p, q.x, q.x, p->rr); mmul(p, q.y, q.y, p->rr); mmul(p, q.z, one, p->rr);
    mmul(p, t, q.x, q.x); mmul(p, t, t, q.x); madd(p, u, q.x, q.x); madd(p, u, u, q.x); msub(p, t, t, u); madd(p, t, t, c->b); mmul(p, u, q.y, q.y); if (cmpn(t, u, k)) return false;      // the point must be on the curve
    frombe(e, k, dg, MIN(dl, B)); if (cmpn(e, n->n, k) >= 0) subn(e, e, n->n, k); u64 two[6] = {2}, ex[6], w[6], u1[6], u2[6]; subn(ex, n->n, two, k); mmul(n, w, s, n->rr); mpow(n, w, w, ex, bits); mmul(n, u1, e, w); mmul(n, u2, r, w);   // w is in Montgomery form, so the products are plain
    memcpy(g.x, c->gx, B); memcpy(g.y, c->gy, B); memcpy(g.z, q.z, B); padd(p, &gq, &g, &q); for (int i = bits - 1; i >= 0; i--) { pt d; pdbl(p, &d, &a); a = d; int x = (u1[i / 64] >> (i & 63) & 1) | (u2[i / 64] >> (i & 63) & 1) << 1; if (x) { padd(p, &d, &a, x == 1 ? &g : x == 2 ? &q : &gq); a = d; } }
    if (zero(a.z, k)) return false; subn(ex, p->n, two, k); mpow(p, t, a.z, ex, bits); mmul(p, t, t, t); mmul(p, t, a.x, t); mmul(p, t, t, one); if (cmpn(t, n->n, k) >= 0) subn(t, t, n->n, k); return !cmpn(t, r, k);
}
bool ed25519_verify(const u8 *pub, const void *msg, u64 n, const u8 *sig) {
    static const u8 L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14, [31] = 0x10}, by[32] = {0x58, [1 ... 31] = 0x66}; for (int i = 31; i >= 0; i--) { if (sig[32 + i] < L[i]) break; if (sig[32 + i] > L[i] || !i) return false; }
    ge A, B; if (!ge_get(&A, pub) || !ge_get(&B, by)) return false; fe z = {{0}}; A.x = fe_sub(z, A.x); A.t = fe_sub(z, A.t); sha512 h; sha512_init(&h, 64); sha512_add(&h, sig, 32); sha512_add(&h, pub, 32); sha512_add(&h, msg, n); u8 d[64]; sha512_end(&h, d);
    u64 l[4], k[5] = {0}; memcpy(l, L, 32); for (int i = 511; i >= 0; i--) { for (int j = 3; j > 0; j--) k[j] = k[j] << 1 | k[j - 1] >> 63; k[0] = k[0] << 1 | (d[i / 8] >> (i & 7) & 1); if (cmpn(k, l, 4) >= 0) subn(k, k, l, 4); }
    ge r = {{{0}}, {{1}}, {{1}}, {{0}}}, AB = ge_add(A, B); for (int i = 255; i >= 0; i--) { r = ge_add(r, r); int x = (sig[32 + i / 8] >> (i & 7) & 1) | (k[i / 64] >> (i & 63) & 1) << 1; if (x) r = ge_add(r, x == 1 ? B : x == 2 ? A : AB); }
    u8 o[32], q[32]; fe zi = fe_inv(r.z), x = fe_mul(r.x, zi); fe_put(o, fe_mul(r.y, zi)); fe_put(q, x); o[31] |= (q[0] & 1) << 7; return !memcmp(o, sig, 32);
}
