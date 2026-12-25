#!/usr/bin/env python3
"""Alpine mirror for tests: keeps what it fetched in build/mirror, answers over TLS with a throwaway authority, and can imitate a slow or broken line. Guests reach it as https://mirror.test:PORT/
Usage in a script: from mirror import Mirror; m = Mirror(port, rtt=.04, rate=7e6, fault=f). fault(path, request number, body) may return other bytes, or (bytes, True) to cut the connection after them."""
import datetime as D, os, re, socket, ssl, struct, sys, tempfile, threading, time, urllib.request
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import rsa
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'); CACHE = os.path.join(ROOT, 'build/mirror'); REAL = 'https://dl-cdn.alpinelinux.org/alpine/latest-stable/'
def authority():
    n = lambda s: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, s)]); now = D.datetime.utcnow(); k, r = rsa.generate_private_key(65537, 2048), rsa.generate_private_key(65537, 2048)
    def c(sub, key, ca): b = x509.CertificateBuilder().subject_name(n(sub)).issuer_name(n('Mirror Test')).public_key(key.public_key()).serial_number(5).not_valid_before(now - D.timedelta(1)).not_valid_after(now + D.timedelta(9)).add_extension(x509.BasicConstraints(ca, None), True); return (b if ca else b.add_extension(x509.SubjectAlternativeName([x509.DNSName('mirror.test')]), False)).sign(r, hashes.SHA256())
    body = lambda d: d[2:] if d[1] < 128 else d[2 + (d[1] & 127):]
    root = c('Mirror Test', r, True); s, p = body(root.subject.public_bytes()), body(r.public_key().public_bytes(ser.Encoding.DER, ser.PublicFormat.SubjectPublicKeyInfo))
    f = tempfile.NamedTemporaryFile(delete=False); f.write(k.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption()) + c('m', k, False).public_bytes(ser.Encoding.PEM)); f.close(); x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); x.load_cert_chain(f.name); os.unlink(f.name); return x, struct.pack('<HHq', len(s), len(p), 1 << 40) + s + p
class Mirror:
    def __init__(self, port=0, rtt=0, rate=0, fault=None):
        self.rtt, self.rate, self.fault, self.links, self.asked, self.sent, self.free, self.lock = rtt, rate, fault, 0, [], 0, 0, threading.Lock(); self.tls, self.ca = authority(); self.s = socket.create_server(('0.0.0.0', port)); self.port = self.s.getsockname()[1]
        self.h = socket.create_server(('0.0.0.0', 0)); self.hport = self.h.getsockname()[1]   # plain HTTP, only to hand out the test authority
        for s, t in ((self.s, True), (self.h, False)): threading.Thread(target=self.loop, args=(s, t), daemon=True).start()
    def setup(self): return f'''i=0; while ! grep -q 'gw 10' /dev/net && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
echo "10.0.2.2 mirror.test" >> /etc/hosts; fetch http://10.0.2.2:{self.hport}/ca /usr/ca.test 2>/dev/null; cat /usr/ca.test /usr/ca > /usr/ca.both; mv /usr/ca.both /usr/ca
export CONGOS_ALPINE=https://mirror.test:{self.port}/ CONGOS_REPO=https://mirror.test:{self.port}/repo/
'''
    def loop(self, s, tls):
        while True: c, _ = s.accept(); threading.Thread(target=self.one, args=(c, tls), daemon=True).start()
    def file(self, path):
        if path == 'ca': return self.ca
        if not re.fullmatch(r'(repo|main/x86_64|community/x86_64)/[\w.+-]+', path): return None
        if path.startswith('repo/'): f = os.path.join(ROOT, 'packages', path[5:])
        else:
            f = os.path.join(CACHE, path)
            if not os.path.exists(f): os.makedirs(os.path.dirname(f), exist_ok=True); d = urllib.request.urlopen(REAL + path.replace('+', '%2B'), timeout=60).read(); t = f + str(threading.get_ident()); open(t, 'wb').write(d); os.rename(t, f)
        return open(f, 'rb').read() if os.path.exists(f) else None
    def send(self, c, d):
        for i in range(0, len(d), 65536):
            p = d[i:i + 65536]
            if self.rate:                                           # one line shared by every connection
                with self.lock: now = time.time(); self.free = max(self.free, now - .02) + len(p) / self.rate; w = self.free - now
                if w > 0: time.sleep(w)
            c.sendall(p)
            with self.lock: self.sent += len(p)
    def one(self, c, tls):
        try:
            c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1); time.sleep(self.rtt * (2 if tls else 1))
            if tls: c = self.tls.wrap_socket(c, server_side=True); self.links += 1
            q = b''
            while True:
                while b'\r\n\r\n' not in q:
                    d = c.recv(4096)
                    if not d: return
                    q += d
                r, q = q.split(b'\r\n\r\n', 1); time.sleep(self.rtt); path = r.split()[1].decode().lstrip('/')
                with self.lock: self.asked.append(path); n = self.asked.count(path)
                try: d = self.file(path)
                except OSError as e: print('mirror:', path, e, file=sys.stderr); d = None
                if d is None: self.send(c, b'HTTP/1.1 404 No\r\nContent-Length: 0\r\n\r\n'); continue
                end = False; o = self.fault(path, n, d) if self.fault and tls else None
                if isinstance(o, tuple): cut, end = o
                elif o is not None: d = o
                m = re.search(rb'\r\nRange: bytes=(\d+)-', r); a = int(m[1]) if m else 0; tag = b'ETag: "%x"\r\nContent-Length: %d\r\n' % (len(d), len(d) - a); h = b'HTTP/1.1 206 P\r\nContent-Range: bytes %d-%d/%d\r\n' % (a, len(d) - 1, len(d)) if m else b'HTTP/1.1 200 OK\r\n'
                self.send(c, h + tag + b'\r\n' + (d[a:a + len(cut)] if end else d[a:]))
                if end: return
        except (OSError, ssl.SSLError): pass
        finally: c.close()
if __name__ == '__main__': m = Mirror(int(sys.argv[1]) if len(sys.argv) > 1 else 0); print(m.setup(), flush=True); threading.Event().wait()
