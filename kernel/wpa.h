// The cryptography of WPA2-Personal (IEEE 802.11i): SHA-1, HMAC, PBKDF2, key derivation, AES key unwrap. Plain integer code, because the
// kernel does not use vector registers. Included by wifi.c only; tools/wpatest.py compares it with OpenSSL.
#pragma once
static u32 rol(u32 x, int n) { return x << n | x >> (32 - n); }
static void sha1_block(u32 *h, const u8 *p) {
    u32 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4]; for (int i = 0; i < 16; i++) w[i] = (u32)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3]; for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) { u32 f = i < 20 ? ((b & c) | (~b & d)) + 0x5a827999 : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1 : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6, t = rol(a, 5) + f + e + w[i]; e = d; d = c; c = rol(b, 30); b = a; a = t; }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}
static void sha1_end(const u32 *from, u64 before, const u8 *d, u64 n, u8 *out) {     // finishes a hash that already took in `before` bytes, a multiple of 64
    u32 h[5]; memcpy(h, from, 20); u64 bits = (before + n) * 8; for (; n >= 64; d += 64, n -= 64) sha1_block(h, d);
    u8 z[128] = { 0 }; memcpy(z, d, n); z[n] = 0x80; int t = n < 56 ? 64 : 128; for (int i = 0; i < 8; i++) z[t - 1 - i] = bits >> 8 * i; for (int i = 0; i < t; i += 64) sha1_block(h, z + i);
    for (int i = 0; i < 20; i++) out[i] = h[i / 4] >> (24 - i % 4 * 8);
}
struct mac_key { u32 in[5], out[5]; };
static struct mac_key mac_key(const u8 *k, u32 n) {                  // n <= 64
    static const u32 iv[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 }; struct mac_key m; u8 b[64]; memcpy(m.in, iv, 20); memcpy(m.out, iv, 20);
    memset(b, 0x36, 64); for (u32 i = 0; i < n; i++) b[i] ^= k[i]; sha1_block(m.in, b); memset(b, 0x5c, 64); for (u32 i = 0; i < n; i++) b[i] ^= k[i]; sha1_block(m.out, b); return m;
}
static void hmac_sha1(const struct mac_key *k, const u8 *d, u64 n, u8 *out) { u8 t[20]; sha1_end(k->in, 64, d, n, t); sha1_end(k->out, 64, t, 20, out); }
static void wpa_pmk(const char *pass, const u8 *ssid, u32 sl, u8 *pmk) {              // PBKDF2 with 4096 rounds; ssid is at most 32 bytes
    struct mac_key k = mac_key((const u8 *)pass, strlen(pass)); u8 s[36], t[20], u[20]; memcpy(s, ssid, sl);
    for (int b = 1; b <= 2; b++) { s[sl] = s[sl + 1] = s[sl + 2] = 0; s[sl + 3] = b; hmac_sha1(&k, s, sl + 4, u); memcpy(t, u, 20); for (int i = 1; i < 4096; i++) { hmac_sha1(&k, u, 20, u); for (int j = 0; j < 20; j++) t[j] ^= u[j]; } memcpy(pmk + (b - 1) * 20, t, b == 1 ? 20 : 12); }
}
static void wpa_ptk(const u8 *pmk, const u8 *a1, const u8 *a2, const u8 *n1, const u8 *n2, u8 *ptk) {      // 16 bytes each: message check, key wrapping, traffic
    static const char l[23] = "Pairwise key expansion"; struct mac_key k = mac_key(pmk, 32); u8 d[100], t[20]; memcpy(d, l, 23); int c = memcmp(a1, a2, 6); memcpy(d + 23, c < 0 ? a1 : a2, 6); memcpy(d + 29, c < 0 ? a2 : a1, 6); c = memcmp(n1, n2, 32); memcpy(d + 35, c < 0 ? n1 : n2, 32); memcpy(d + 67, c < 0 ? n2 : n1, 32);
    for (int i = 0; i < 3; i++) { d[99] = i; hmac_sha1(&k, d, 100, t); memcpy(ptk + i * 20, t, i == 2 ? 8 : 20); }
}
static bool same(const u8 *a, const u8 *b, u32 n) { u8 d = 0; for (u32 i = 0; i < n; i++) d |= a[i] ^ b[i]; return !d; }     // takes equally long wherever they differ
static u8 gmul(u8 a, u8 b) { u8 r = 0; while (b) { if (b & 1) r ^= a; a = a << 1 ^ (a >> 7) * 0x1b; b >>= 1; } return r; }
static u8 sbox[256], inv[256];
static void aes_tables(void) { if (sbox[0]) return; u8 p = 1, q = 1; do { p = p ^ p << 1 ^ (p >> 7) * 0x1b; q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 9; u8 x = q ^ (u8)(q << 1 | q >> 7) ^ (u8)(q << 2 | q >> 6) ^ (u8)(q << 3 | q >> 5) ^ (u8)(q << 4 | q >> 4) ^ 0x63; sbox[p] = x; inv[x] = p; } while (p != 1); sbox[0] = 0x63; inv[0x63] = 0; }
static void aes_key(const u8 *k, u8 *r) { aes_tables(); memcpy(r, k, 16); u8 rc = 1; for (int i = 16; i < 176; i += 4) { u8 t[4]; memcpy(t, r + i - 4, 4); if (!(i & 15)) { u8 x = t[0]; t[0] = sbox[t[1]] ^ rc; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[x]; rc = gmul(rc, 2); } for (int j = 0; j < 4; j++) r[i + j] = r[i - 16 + j] ^ t[j]; } }
static void aes_dec(const u8 *r, u8 *b) {
    for (int i = 0; i < 16; i++) b[i] ^= r[160 + i];
    for (int n = 9; n >= 0; n--) { u8 t[16]; for (int i = 0; i < 16; i++) t[(i + i % 4 * 4) % 16] = inv[b[i]]; for (int i = 0; i < 16; i++) t[i] ^= r[n * 16 + i];
        if (n) for (int c = 0; c < 16; c += 4) for (int i = 0; i < 4; i++) b[c + i] = gmul(t[c + i], 14) ^ gmul(t[c + (i + 1) % 4], 11) ^ gmul(t[c + (i + 2) % 4], 13) ^ gmul(t[c + (i + 3) % 4], 9); else memcpy(b, t, 16); }
}
static bool aes_unwrap(const u8 *kek, u8 *d, u32 n) {                // RFC 3394, in place: n bytes in, n - 8 out at d; false when the check value is wrong
    if (n < 24 || n % 8) return false; u8 r[176], a[8], b[16]; aes_key(kek, r); u32 k = n / 8 - 1; memcpy(a, d, 8); memmove(d, d + 8, n - 8);
    for (int j = 5; j >= 0; j--) for (u32 i = k; i >= 1; i--) { u64 t = (u64)k * j + i; memcpy(b, a, 8); for (int x = 0; x < 8; x++) b[7 - x] ^= t >> 8 * x; memcpy(b + 8, d + (i - 1) * 8, 8); aes_dec(r, b); memcpy(a, b, 8); memcpy(d + (i - 1) * 8, b + 8, 8); }
    u8 bad = 0; for (int i = 0; i < 8; i++) bad |= a[i] ^ 0xa6; return !bad;
}
