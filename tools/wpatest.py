#!/usr/bin/env python3
"""Compares kernel/wpa.h with OpenSSL (through Python) on random inputs, and checks that altered wrapped keys are refused."""
import ctypes, hashlib, hmac, os, random, subprocess, sys
from cryptography.hazmat.primitives.keywrap import aes_key_wrap
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); src = '''#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
#include "kernel/wpa.h"
void t_mac(const u8 *k, u32 kl, const u8 *d, u64 n, u8 *o) { struct mac_key m = mac_key(k, kl); hmac_sha1(&m, d, n, o); }
void t_pmk(const char *p, const u8 *s, u32 n, u8 *o) { wpa_pmk(p, s, n, o); }
void t_ptk(const u8 *p, const u8 *a, const u8 *b, const u8 *c, const u8 *d, u8 *o) { wpa_ptk(p, a, b, c, d, o); }
int t_unwrap(const u8 *k, u8 *d, u32 n) { return aes_unwrap(k, d, n); } int t_same(const u8 *a, const u8 *b, u32 n) { return same(a, b, n); }'''
open('build/wpatest.c', 'w').write(src); subprocess.run(['gcc', '-O2', '-shared', '-fPIC', '-I.', '-o', 'build/wpatest.so', 'build/wpatest.c'], check=True); L = ctypes.CDLL('./build/wpatest.so'); u64 = ctypes.c_uint64
R = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 1); rb = lambda n: R.randbytes(n); bad = 0; count = 0
def check(name, got, want):
    global bad, count
    count += 1
    if got != want: bad += 1; print('WRONG', name)
def out(n): return ctypes.create_string_buffer(n)
o = out(32); L.t_pmk(b'password', b'IEEE', 4, o); check('IEEE 802.11i test vector', o.raw.hex(), 'f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e')
for i in range(400): k, d = rb(R.randrange(65)), rb(i); o = out(20); L.t_mac(k, len(k), d, u64(len(d)), o); check('hmac', o.raw, hmac.new(k, d, 'sha1').digest())
for i in range(40): p = bytes(R.randrange(32, 127) for _ in range(R.randrange(8, 64))); s = rb(R.randrange(1, 33)); o = out(32); L.t_pmk(p, s, len(s), o); check('pmk', o.raw, hashlib.pbkdf2_hmac('sha1', p, s, 4096, 32))
for i in range(300):
    p, a, b, c, d = rb(32), rb(6), rb(6), rb(32), rb(32); o = out(48); L.t_ptk(p, a, b, c, d, o); x = b'Pairwise key expansion\0' + min(a, b) + max(a, b) + min(c, d) + max(c, d); check('ptk', o.raw, b''.join(hmac.new(p, x + bytes([j]), 'sha1').digest() for j in range(3))[:48])
    k, m = rb(16), rb(8 * R.randrange(2, 40)); w = aes_key_wrap(k, m); o = ctypes.create_string_buffer(w, len(w)); check('unwrap', (L.t_unwrap(k, o, len(w)), o.raw[:len(m)]), (1, m)); j = R.randrange(len(w)); w = w[:j] + bytes([w[j] ^ 1 << R.randrange(8)]) + w[j + 1:]; check('altered', L.t_unwrap(k, ctypes.create_string_buffer(w, len(w)), len(w)), 0)
print(f"{'FAIL' if bad else 'PASS'}: {count} checks"); sys.exit(bad > 0)
