#!/usr/bin/env python3
"""Runs the CongOS 'fetch' program (it also runs on Linux) against local TLS servers with good, broken and forged certificates, and through an attacker that alters traffic."""
import datetime as D, hashlib, os, socket, ssl, subprocess, sys, tempfile, threading
from cryptography import x509
from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID as EKU
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import rsa, ec
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); T = tempfile.mkdtemp(dir='build'); now = D.datetime.utcnow(); day = D.timedelta(days=1); name = lambda s: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, s)])
R = lambda: rsa.generate_private_key(65537, 2048); E = lambda c=ec.SECP256R1: ec.generate_private_key(c())
def cert(sub, key, iss, ikey, ca=False, san=None, a=-1, b=30, h=hashes.SHA256, pl=None, eku=None, crit=False, usage=True):
    c = x509.CertificateBuilder().subject_name(name(sub)).issuer_name(name(iss)).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(now + a * day).not_valid_after(now + b * day).add_extension(x509.BasicConstraints(ca, pl), True)
    if san: c = c.add_extension(x509.SubjectAlternativeName([x509.DNSName(x) for x in san]), False)
    if eku: c = c.add_extension(x509.ExtendedKeyUsage([eku]), False)
    if crit: c = c.add_extension(x509.UnrecognizedExtension(x509.ObjectIdentifier('1.2.3.4'), b'\x05\x00'), True)
    if ca and usage is not None: c = c.add_extension(x509.KeyUsage(True, False, False, False, False, usage, usage, False, False), True)
    return c.sign(ikey, h())
rk, ik, i2, xk = R(), R(), E(ec.SECP384R1), R(); root = cert('Test Root', rk, 'Test Root', rk, True); inter = cert('Inter', ik, 'Test Root', rk, True, pl=0); ie = cert('InterEC', i2, 'Test Root', rk, True, h=hashes.SHA384); fake = cert('Test Root', xk, 'Test Root', xk, True)
noca = cert('NoCA', ik, 'Test Root', rk, False); nosign = cert('NoSign', ik, 'Test Root', rk, True, usage=False); deep = cert('Deep', xk, 'Inter', ik, True); oldi = cert('OldI', ik, 'Test Root', rk, True, a=-9, b=-1); G = ['good.test', '*.wild.test']; k, e, e3 = R(), E(), E(ec.SECP384R1)
C = {'rsa': (k, [cert('x', k, 'Inter', ik, san=G), inter], 1), 'ecdsa p256': (e, [cert('x', e, 'InterEC', i2, san=G, h=hashes.SHA384), ie], 1), 'ecdsa p384': (e3, [cert('x', e3, 'InterEC', i2, san=G, h=hashes.SHA384), ie], 1), 'signed by root': (k, [cert('x', k, 'Test Root', rk, san=G, h=hashes.SHA512)], 1), 'extra certificates, wrong order': (k, [cert('x', k, 'Inter', ik, san=G), ie, root, inter], 1),
    'wrong name': (k, [cert('x', k, 'Inter', ik, san=['other.test']), inter], 0), 'name only in subject': (k, [cert('good.test', k, 'Inter', ik), inter], 0), 'expired': (k, [cert('x', k, 'Inter', ik, san=G, a=-9, b=-1), inter], 0), 'not yet valid': (k, [cert('x', k, 'Inter', ik, san=G, a=2), inter], 0), 'self-signed': (k, [cert('x', k, 'x', k, san=G)], 0), 'unknown authority': (k, [cert('x', k, 'Bad', xk, san=G), cert('Bad', xk, 'Bad', xk, True)], 0),
    'fake root with the same name': (k, [cert('x', k, 'Test Root', xk, san=G), fake], 0), 'missing intermediate': (k, [cert('x', k, 'Inter', ik, san=G)], 0), 'intermediate is not an authority': (k, [cert('x', k, 'NoCA', ik, san=G), noca], 0), 'intermediate may not sign': (k, [cert('x', k, 'NoSign', ik, san=G), nosign], 0), 'path too long': (k, [cert('x', k, 'Deep', xk, san=G), deep, inter], 0), 'expired intermediate': (k, [cert('x', k, 'OldI', ik, san=G), oldi], 0), 'unknown critical rule': (k, [cert('x', k, 'Inter', ik, san=G, crit=True), inter], 0), 'client-only certificate': (k, [cert('x', k, 'Inter', ik, san=G, eku=EKU.CLIENT_AUTH), inter], 0), 'sha-1 signature': (k, [cert('x', k, 'Inter', ik, san=G, h=hashes.SHA1), inter], 0)}
pem = lambda c: c.public_bytes(ser.Encoding.PEM); BODY = os.urandom(3000000); bad = count = 0; links = []
def forged(c): d = bytearray(c.public_bytes(ser.Encoding.DER)); d[-5] ^= 1; return ssl.DER_cert_to_PEM_cert(bytes(d)).encode()
def serve(key, chain, mode='', tls12=False, pems=None):
    f = f'{T}/{os.urandom(4).hex()}'; open(f, 'wb').write(key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()) + b''.join(pems or map(pem, chain))); x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); x.set_ciphers('ALL:@SECLEVEL=0'); x.load_cert_chain(f)
    if tls12: x.maximum_version = ssl.TLSVersion.TLSv1_2
    s = socket.create_server(('127.0.0.1', 0)); 
    def run():
        while True:
            try: c, _ = s.accept()
            except OSError: return
            def one(c=c):
                try:
                    t = x.wrap_socket(c, server_side=True); q = b''; links.append(1)
                    if mode in ('keep', 'idle'):                    # several answers on one connection; 'idle' says goodbye after each
                        while True:
                            while b'\r\n\r\n' not in q:
                                d = t.recv(4096)
                                if not d: return
                                q += d
                            q = q.split(b'\r\n\r\n', 1)[1]; t.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n' % len(BODY) + BODY)
                            if mode == 'idle': t.unwrap(); return
                    while b'\r\n\r\n' not in q: q += t.recv(4096)
                    if mode == 'chunk':
                        t.sendall(b'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n'); i = 0
                        while i < len(BODY): n = min(1 + (i * 7919) % 50000, len(BODY) - i); t.sendall(b'%x\r\n' % n + BODY[i:i + n] + b'\r\n'); i += n
                        t.sendall(b'0\r\n\r\n')
                    elif mode == 'plainredirect': t.sendall(b'HTTP/1.1 302 X\r\nLocation: http://good.test/\r\n\r\n')
                    elif mode == 'nolength': t.sendall(b'HTTP/1.1 200 OK\r\n\r\n' + BODY); c2 = t.unwrap(); c2.close(); return
                    elif mode == 'nolengthcut': t.sendall(b'HTTP/1.1 200 OK\r\n\r\n' + BODY[:500000]); t.shutdown(2); return
                    else: t.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n' % len(BODY) + (BODY[:1000000] if mode == 'cut' else BODY))
                    t.close()
                except (OSError, ssl.SSLError): pass
            threading.Thread(target=one, daemon=True).start()
    threading.Thread(target=run, daemon=True).start(); return s.getsockname()[1]
def attacker(port, at):                                             # flips one bit at a byte offset of the server's answer
    s = socket.create_server(('127.0.0.1', 0))
    def run():
        c, _ = s.accept(); u = socket.create_connection(('127.0.0.1', port))
        def up():
            try:
                while (d := c.recv(65536)): u.sendall(d)
            except OSError: pass
        threading.Thread(target=up, daemon=True).start(); n = 0
        try:
            while (d := u.recv(65536)):
                if n <= at < n + len(d): d = bytearray(d); d[at - n] ^= 0x10
                c.sendall(d); n += len(d)
        except OSError: pass
        c.close()
    threading.Thread(target=run, daemon=True).start(); return s.getsockname()[1]
subprocess.run([sys.executable, '-c', f'''
import struct
from cryptography import x509
from cryptography.hazmat.primitives.serialization import Encoding as E, PublicFormat as P
def body(d): k = d[1]; return d[2:] if k < 128 else d[2 + (k & 127):]
c = x509.load_pem_x509_certificate(open("{T}/root","rb").read()); s = body(c.subject.public_bytes()); p = body(c.public_key().public_bytes(E.DER, P.SubjectPublicKeyInfo)); open("{T}/ca","wb").write(struct.pack("<HHq", len(s), len(p), 1 << 40) + s + p)'''], check=True) if open(f'{T}/root', 'wb').write(pem(root)) else 0
open(f'{T}/hosts', 'w').write('127.0.0.1 good.test\n127.0.0.1 a.wild.test\n127.0.0.1 a.b.wild.test\n127.0.0.1 wild.test\n')
box = subprocess.check_output(['docker', 'run', '-d', '--rm', '--network', 'host', '-v', f'{os.path.abspath(T)}/ca:/usr/ca:ro', '-v', f'{os.path.abspath(T)}/hosts:/etc/hosts:ro', '-v', f'{os.path.abspath("build/root/bin/fetch")}:/bin/fetch:ro', '-v', f'{os.path.abspath("build/root/bin/nettest")}:/bin/nettest:ro', 'alpine:3.20', 'sleep', '100'], text=True).strip()
def go(port, host='good.test'): r = subprocess.run(['docker', 'exec', box, 'fetch', f'https://{host}:{port}/'], capture_output=True, timeout=45); return r.returncode == 0 and r.stdout == BODY, r.returncode, r.stderr.decode().strip()
def report(n, got, want):
    global bad, count; ok = got[0] == bool(want) and (want or got[1] == 1); bad += not ok; count += 1; (want or got[1] == 0 or '-v' in sys.argv or not ok) and print(f'{"ok  " if ok else "FAIL"} {n:42} {got[2][:110] or "accepted"}')
try:
    for n, (key, ch, want) in C.items(): report(n, go(serve(key, ch)), want)
    key, ch, _ = C['rsa']; p = serve(key, ch); report('wildcard name', go(p, 'a.wild.test'), 1); report('wildcard is one level only', go(p, 'a.b.wild.test'), 0); report('wildcard does not match the bare domain', go(p, 'wild.test'), 0)
    report('certificate with an altered signature', go(serve(key, ch, pems=[forged(ch[0]), pem(ch[1])])), 0); report('old TLS 1.2 only', go(serve(key, ch, tls12=True)), 0)
    for m, w in (('chunk', 1), ('nolength', 1), ('cut', 0), ('nolengthcut', 0), ('plainredirect', 0)): report('transfer: ' + m, go(serve(key, ch, m)), w)
    for m, w in (('keep', 1), ('idle', 5)):
        p2 = serve(key, ch, m); links.clear(); r = subprocess.run(['docker', 'exec', box, 'nettest'] + [f'https://good.test:{p2}/'] * 5, capture_output=True, text=True, timeout=45).stdout; report(f'five requests, server mode {m}: {len(links)} handshake(s)', (r == f'200 {len(BODY)} {hashlib.sha256(BODY).hexdigest()[:16]}\n' * 5 and len(links) == w, 0, ''), 1)
    from concurrent.futures import ThreadPoolExecutor as TP
    ats = [1, 3, 20, 80, 110, 200, 900, 2500, 3500, 100000, 1500000, 2900000]
    for at, r in zip(ats, TP(12).map(lambda at: go(attacker(p, at)), ats)): report(f'attacker flips a bit at byte {at}', r, 0)
finally: subprocess.run(['docker', 'kill', box], capture_output=True); subprocess.run(['rm', '-rf', T])
print(count, 'cases'); print('PASS' if not bad else f'FAILED: {bad}'); sys.exit(bool(bad))
