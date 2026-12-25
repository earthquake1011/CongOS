#pragma once
#include "u.h"
// Only what TLS 1.3 clients and package signatures need. Signature checks are not constant time: they handle public data only.
typedef struct { u32 h[8]; u64 n; u8 b[64]; } sha256; void sha256_init(sha256 *); void sha256_add(sha256 *, const void *, u64); void sha256_end(sha256 *, u8 out[32]);
typedef struct { u64 h[8], n; u8 b[128]; int out; } sha512; void sha512_init(sha512 *, int outlen); void sha512_add(sha512 *, const void *, u64); void sha512_end(sha512 *, u8 *out);   // outlen 48 or 64
void sha1(const void *d, u64 n, u8 out[20]);                        // only for Alpine package indexes, which still use it
void hash(int len, const void *d, u64 n, u8 *out);                  // len 32, 48, 64 selects SHA-256, SHA-384, SHA-512
void hmac(int len, const u8 *key, int kl, const void *d, u64 n, u8 *out);
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]);
typedef struct { __attribute__((aligned(16))) u8 rk[15][16]; u8 h[8][16]; int rounds; } gcm; void gcm_init(gcm *, const u8 *key, int keylen);
void gcm_seal(gcm *, const u8 iv[12], const void *aad, u32 al, u8 *data, u64 n, u8 tag[16]); bool gcm_open(gcm *, const u8 iv[12], const void *aad, u32 al, u8 *data, u64 n, const u8 tag[16]);   // in place
bool rsa_verify(const u8 *n, int nl, const u8 *e, int el, int hashlen, bool pss, const u8 *digest, const u8 *sig, int sl);
bool ecdsa_verify(int bits, const u8 *point, const u8 *digest, int dl, const u8 *r, int rl, const u8 *s, int sl);     // P-256 or P-384; point is X || Y
bool ed25519_verify(const u8 pub[32], const void *msg, u64 n, const u8 sig[64]);
