#!/usr/bin/env python3
"""Compares user/lib/crypto.c with the Python 'cryptography' library (OpenSSL) on random inputs, and checks that altered signatures and data are rejected."""
import hashlib, hmac, os, random, subprocess, sys
from cryptography.hazmat.primitives.asymmetric import rsa, ec, padding, x25519, ed25519, utils
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); P = subprocess.Popen(['build/root/bin/ctest'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
def ask(op, *a): P.stdin.write(op + ''.join(' ' + (x.hex() or '-') for x in a) + '\n'); P.stdin.flush(); return P.stdout.readline().strip()
n = {}; bad = []
def check(name, got, want): n[name] = n.get(name, 0) + 1; got == want or bad.append((name, got[:80], want[:80]))
R = random.Random(int(sys.argv[1]) if len(sys.argv) > 1 else 1); rb = lambda k: R.getrandbits(8 * k).to_bytes(k, 'big') if k else b''
def flip(b): i = R.randrange(len(b) * 8); b = bytearray(b); b[i // 8] ^= 1 << i % 8; return bytes(b)
H = {32: hashes.SHA256(), 48: hashes.SHA384(), 64: hashes.SHA512()}; HN = {32: 'sha256', 48: 'sha384', 64: 'sha512'}
for i in range(600):
    d = rb(i % 300 if i < 500 else R.randrange(5000)); h = R.choice([32, 48, 64]); check('hash', ask('hash', bytes([h]), d), hashlib.new(HN[h], d).hexdigest()); k = rb(R.randrange(200)); check('hmac', ask('hmac', bytes([h]), k, d), hmac.new(k, d, HN[h]).hexdigest())
    k = rb(R.choice([16, 32])); iv = rb(12); a = rb(R.randrange(40)); c = AESGCM(k).encrypt(iv, d, a); check('gcm seal', ask('seal', k, iv, a, d), c.hex()); check('gcm open', ask('open', k, iv, a, c), d.hex()); check('gcm altered', ask('open', k, iv, a, flip(c)), 'bad'); a and check('gcm altered', ask('open', k, iv, flip(a), c), 'bad')
raw = dict(encoding=ser.Encoding.Raw, format=ser.PublicFormat.Raw)
for i in range(150):
    a, b = x25519.X25519PrivateKey.from_private_bytes(rb(32)), x25519.X25519PrivateKey.from_private_bytes(rb(32)); pa = a.private_bytes(ser.Encoding.Raw, ser.PrivateFormat.Raw, ser.NoEncryption()); check('x25519', ask('x', pa, b.public_key().public_bytes(**raw)), a.exchange(b.public_key()).hex()); check('x25519 base', ask('x', pa, b'\x09' + bytes(31)), a.public_key().public_bytes(**raw).hex())
    e = ed25519.Ed25519PrivateKey.from_private_bytes(rb(32)); m = rb(i); s = e.sign(m); p = e.public_key().public_bytes(**raw); check('ed25519', ask('ed', p, m, s), 'ok'); check('ed25519 altered', ask('ed', p, m, flip(s)), 'bad'); check('ed25519 altered', ask('ed', p, m + b'x', s), 'bad'); L = 2**252 + 27742317777372353535851937790883648493; s2 = s[:32] + (int.from_bytes(s[32:], 'little') + L).to_bytes(32, 'little'); check('ed25519 malleable', ask('ed', p, m, s2), 'bad')
for bits, crv in ((256, ec.SECP256R1()), (384, ec.SECP384R1())):
    for i in range(120):
        k = ec.generate_private_key(crv); q = k.public_key().public_numbers(); B = bits // 8; pub = q.x.to_bytes(B, 'big') + q.y.to_bytes(B, 'big'); h = R.choice([32, 48, 64]); d = rb(h); r, s = utils.decode_dss_signature(k.sign(d, ec.ECDSA(utils.Prehashed(H[h])))); f = lambda v: v.to_bytes(B, 'big'); w = bytes([bits // 8])
        check('ecdsa', ask('ec', w, pub, d, f(r), f(s)), 'ok'); check('ecdsa altered', ask('ec', w, pub, flip(d[:B]) + d[B:], f(r), f(s)), 'bad'); check('ecdsa altered', ask('ec', w, pub, d, flip(f(r)), f(s)), 'bad'); check('ecdsa altered', ask('ec', w, pub, d, f(r), flip(f(s))), 'bad'); check('ecdsa bad point', ask('ec', w, flip(pub), d, f(r), f(s)), 'bad'); check('ecdsa zero', ask('ec', w, pub, d, f(0), f(s)), 'bad'); check('ecdsa zero', ask('ec', w, pub, d, f(r), f(0)), 'bad')
for size in (2048, 3072, 4096):
    k = rsa.generate_private_key(65537, size); q = k.public_key().public_numbers(); N = q.n.to_bytes(size // 8, 'big')
    for i in range(12):
        h = [32, 48, 64][i % 3]; d = rb(h); E = b'\x01\x00\x01'
        for pss in (0, 1):
            s = k.sign(d, padding.PSS(padding.MGF1(H[h]), h) if pss else padding.PKCS1v15(), utils.Prehashed(H[h])); w = bytes([h, pss]); check('rsa', ask('rsa', w, N, E, d, s), 'ok'); check('rsa altered', ask('rsa', w, N, E, d, flip(s)), 'bad'); check('rsa altered', ask('rsa', w, N, E, flip(d), s), 'bad'); check('rsa wrong padding', ask('rsa', bytes([h, 1 - pss]), N, E, d, s), 'bad')
print(', '.join(f'{k}: {v}' for k, v in n.items())); print(ask('speed', bytes(16))); print('PASS' if not bad else f'FAILED {len(bad)}: {bad[:6]}'); sys.exit(bool(bad))
