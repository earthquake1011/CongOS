#!/usr/bin/env python3
"""Builds rootfs/usr/ca from Mozilla's root certificates (Debian package ca-certificates). Only those are used, never authorities added by hand to this computer."""
import glob, os, struct, sys, datetime
from cryptography import x509
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from cryptography.hazmat.primitives.asymmetric import rsa, ec
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); out = b''; n = skip = 0; now = datetime.datetime.utcnow()
def body(d): k = d[1]; return d[2:] if k < 128 else d[2 + (k & 127):]
for f in sorted(glob.glob('/usr/share/ca-certificates/mozilla/*.crt')):
    c = x509.load_pem_x509_certificate(open(f, 'rb').read()); k = c.public_key()
    if c.not_valid_after < now or not (isinstance(k, rsa.RSAPublicKey) and k.key_size >= 2048 or isinstance(k, ec.EllipticCurvePublicKey) and k.curve.name in ('secp256r1', 'secp384r1')): skip += 1; continue
    s = body(c.subject.public_bytes()); p = body(k.public_bytes(Encoding.DER, PublicFormat.SubjectPublicKeyInfo)); out += struct.pack('<HHq', len(s), len(p), int((c.not_valid_after - datetime.datetime(1970, 1, 1)).total_seconds())) + s + p; n += 1
open('rootfs/usr/ca', 'wb').write(out); print(f'{n} authorities, {len(out)} bytes, {skip} skipped')
