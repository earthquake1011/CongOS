#!/usr/bin/env python3
"""HTTP client of user/lib/tls.c against a scripted server: connection reuse, stale connections, chunked answers, resuming, and lengths that lie. Runs on the host."""
import hashlib, os, re, socket, subprocess, sys, threading, time
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
A, B = os.urandom(3000000), os.urandom(700); ok = lambda d: f'200 {len(d)} {hashlib.sha256(d).hexdigest()[:16]}'
seen = []; tries = {}; lock = threading.Lock(); bad = count = 0
def cl(d, extra=b'', st=b'200 OK'): return b'HTTP/1.1 ' + st + b'\r\nContent-Length: %d\r\n' % len(d) + extra + b'\r\n' + d
def chunks(d, step=7919): return b''.join(b'%X;x=1\r\n' % len(d[i:i + step]) + d[i:i + step] + b'\r\n' for i in range(0, len(d), step))
TE = b'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n'; TAG = b'ETag: "v1"\r\n'
def rng(q, d, tag=b'"v1"'):                                         # serves a range the way a real server does
    m = re.search(rb'Range: bytes=(\d+)-\r', q); i = int(m[1]) if m else 0
    if m and b'If-Range: ' + tag not in q: return cl(d, b'ETag: ' + tag + b'\r\n'), 0
    return (cl(d[i:], b'ETag: ' + tag + b'\r\nContent-Range: bytes %d-%d/%d\r\n' % (i, len(d) - 1, len(d)), b'206 Partial') if m else cl(d, b'ETag: ' + tag + b'\r\n')), i
def reply(path, q, k):                                              # bytes to send, then: True = close the connection. k counts requests for this path
    if path == '/a': return cl(A), False
    if path == '/b': return cl(B), False
    if path == '/empty': return cl(b''), False
    if path == '/chunk': return TE + chunks(A) + b'0\r\nTrailer: x\r\n\r\n', False
    if path == '/early': return b'HTTP/1.1 103 Early Hints\r\nLink: x\r\n\r\n' + cl(B), False
    if path == '/bclose': return cl(B, b'CONNECTION: Close\r\n'), False       # says so, but leaves the socket open
    if path == '/quiet': return cl(B), True                          # closes without having said so
    if path == '/old': return cl(B).replace(b'HTTP/1.1', b'HTTP/1.0'), False
    if path == '/extra': return cl(B) + b'HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nevil', False
    if path == '/eof': return b'HTTP/1.1 200 OK\r\n\r\n' + B, True
    if path == '/cut': return cl(A)[:1000000], True
    if path == '/resume': r, _ = rng(q, A); return (r[:900000], True) if k < 3 else (r, False)
    if path == '/changed': r, _ = rng(q, A if k == 0 else B * 4000, b'"v%d"' % k); return (r[:900000], True) if k == 0 else (r, False)
    if path == '/wrongrange': return (cl(A, TAG)[:900000], True) if k == 0 else (cl(A[5:], TAG + b'Content-Range: bytes 5-%d/%d\r\n' % (len(A) - 1, len(A)), b'206 P'), False)
    if path == '/dying': return (rng(q, A)[0][:300 if k else 5000], True)
    if path == '/404': return cl(b'no', st=b'404 No'), False
    if path == '/redir': return cl(b'', b'Location: /b\r\n', b'302 F'), False
    if path == '/loop': return cl(b'', b'Location: /loop\r\n', b'302 F'), False
    lies = {'/neg': b'Content-Length: -5\r\n', '/huge': b'Content-Length: 99999999999999999999\r\n', '/two': b'Content-Length: 4\r\nContent-Length: 5\r\n', '/junk': b'Content-Length: 4x\r\n', '/gzip': b'Content-Length: 4\r\nContent-Encoding: gzip\r\n', '/te': b'Transfer-Encoding: gzip, chunked\r\n'}
    if path in lies: return b'HTTP/1.1 200 OK\r\n' + lies[path] + b'\r\nabcdef', True
    if path == '/many': return b'HTTP/1.1 200 OK\r\n' + b'X: y\r\n' * 5000 + b'\r\n', True
    if path == '/hints': return b'HTTP/1.1 100 C\r\n\r\n' * 5000, True
    c = {'/c1': b'-4\r\nabcd\r\n0\r\n\r\n', '/c2': b'ffffffffffffffffffff\r\nabcd', '/c3': b'4\r\nabcdXX\r\n0\r\n\r\n', '/c4': b'4\r\nab', '/c5': b'zz\r\n', '/c6': b'\r\n\r\n'}
    if path in c: return TE + c[path], True
    return b'nonsense\r\n\r\n', True
def serve(c, ident):
    buf = b''
    try:
        while True:
            while b'\r\n\r\n' not in buf:
                d = c.recv(4096)
                if not d: return
                buf += d
            q, buf = buf.split(b'\r\n\r\n', 1); q += b'\r\n'; path = q.split()[1].decode()
            with lock: seen.append((path, ident)); k = tries[path] = tries.get(path, -1) + 1
            out, end = reply(path, q, k); c.sendall(out)
            if end: return
    except OSError: pass
    finally:
        try: c.shutdown(socket.SHUT_WR); time.sleep(.05)
        except OSError: pass
        c.close()
s = socket.create_server(('127.0.0.1', 0)); port = s.getsockname()[1]
def loop():
    i = 0
    while True: c, _ = s.accept(); i += 1; threading.Thread(target=serve, args=(c, i), daemon=True).start()
threading.Thread(target=loop, daemon=True).start()
def case(name, paths, want, conns=None):
    global bad, count; seen.clear(); tries.clear(); r = subprocess.run(['build/root/bin/nettest'] + [p if p[0] == '+' else f'http://127.0.0.1:{port}{p}' for p in paths], capture_output=True, text=True, timeout=60)
    got = r.stdout.splitlines(); n = len({i for _, i in seen}); good = r.returncode == 0 and len(got) == len(want) and all(g == w if w.startswith('200') else w in g and not g.startswith('200') for g, w in zip(got, want)) and (conns is None or n == conns)
    count += 1; bad += not good; print(f'{"ok  " if good else "FAIL"} {name:44} {n} connection(s)' + ('' if good else f' {got} exit {r.returncode}, wanted {want} on {conns}'))
a, b = ok(A), ok(B)
case('six requests share one connection', ['/a', '/b', '/chunk', '/empty', '/early', '/b'], [a, b, a, ok(b''), b, b], 1)
case('server announces the end', ['/bclose', '/b'], [b, b], 2); case('server closes silently, seen in time', ['/quiet', '+200', '/b'], [b, b], 2); case('server closes silently, at once', ['/quiet'] * 8, [b] * 8, 8)
case('HTTP/1.0 is not reused', ['/old', '/b'], [b, b], 2); case('unasked data is never taken for an answer', ['/extra', '/b', '/extra', '+50', '/b'], [b] * 4, 3); case('body without a length', ['/eof', '/b'], [b, b], 2)
case('cut without a tag', ['/cut', '/b'], ['cut short', b], 2); case('cut three times, resumed', ['/resume', '/b'], [a, b], 4); case('file changed while resuming', ['/changed'], ['changed during']); case('server resumes at the wrong place', ['/wrongrange'], ['changed during']); case('endless cuts give up', ['/dying'], ['cut short'])
case('not found', ['/404', '/b'], ['not found', b]); case('redirect', ['/redir'], [b]); case('redirect loop', ['/loop'], ['too many redirects'])
for p in ('/neg', '/huge', '/two', '/junk', '/gzip', '/te', '/many', '/hints', '/none'): case('refused header ' + p, [p, '/b'], ['no valid answer', b])
for i in range(1, 7): case(f'refused chunk {i}', [f'/c{i}', '/b'], ['cut short', b])
r = subprocess.run(['build/root/bin/nettest', '-s'], capture_output=True, text=True); count += 1; bad += r.returncode != 0; print('host', r.stdout.strip())
print(count, 'cases'); print('PASS' if not bad else f'FAILED: {bad}'); sys.exit(bool(bad))
