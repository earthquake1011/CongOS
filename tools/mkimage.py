#!/usr/bin/env python3
"""mkimage.py DIRECTORY IMAGE SIZE_MB: writes a ready CongFS image holding a copy of the directory. Used to test large programs without installing them."""
import os, struct, sys, subprocess, stat, ctypes
src, img, mb = sys.argv[1], sys.argv[2], int(sys.argv[3]); B = 4096; here = os.path.dirname(os.path.abspath(__file__))
with open(img, 'wb') as f: f.truncate(mb << 20)
subprocess.check_call([here + '/../build/root/bin/mkcongfs', '-f', img], stdout=subprocess.DEVNULL); so = '/tmp/.congcrc-%d.so' % os.getuid()
if not os.path.exists(so): subprocess.run(['gcc', '-O2', '-msse4.2', '-shared', '-fPIC', '-x', 'c', '-', '-o', so], input=b'unsigned c(const unsigned char*p,long n){unsigned long long v=~0u;while(n>=8){v=__builtin_ia32_crc32di(v,*(unsigned long long*)p);p+=8;n-=8;}unsigned w=v;while(n--)w=__builtin_ia32_crc32qi(w,*p++);return~w;}', check=True)
lib = ctypes.CDLL(so); lib.c.argtypes = [ctypes.c_char_p, ctypes.c_long]; lib.c.restype = ctypes.c_uint
f = open(img, 'r+b'); magic, ver, lb, blocks, la, lb2, data = struct.unpack('<QIIQQQQ', f.read(48)); f.seek(la * B); gen, = struct.unpack('<Q', f.read(16)[8:]); nxt = data; ids = {'': 1}; rec = []; n = 2
def add(path, name, par, st):
    global nxt, n
    i = n; n += 1; m = st.st_mode; link = os.readlink(path).encode() if stat.S_ISLNK(m) else b''; ext = b''; size = 0
    if stat.S_ISREG(m):
        size = st.st_size; c = (size + B - 1) // B
        if c:
            f.seek(nxt * B)
            with open(path, 'rb') as g:
                while (d := g.read(1 << 22)): f.write(d)
            ext = struct.pack('<III', 0, nxt, c); nxt += c; assert nxt < blocks - 1, 'image too small'
    h = name.encode(); pad = lambda b: b + b'\0' * (-len(b) % 8); body = pad(b'\0' * 40 + h + link); body = struct.pack('<HHIIIQQII', 1, len(h), i, par, m, size, st.st_mtime_ns, len(link), len(body) + len(pad(ext))) + body[40:40] + pad(b'\0' * 40 + h + link)[40:] + pad(ext); rec.append(body); return i
for d, ds, fs in os.walk(src):
    r = os.path.relpath(d, src); r = '' if r == '.' else r
    for x in list(ds) + fs:
        p = os.path.join(d, x); st = os.lstat(p)
        if not (stat.S_ISREG(st.st_mode) or stat.S_ISDIR(st.st_mode) or stat.S_ISLNK(st.st_mode)): continue
        i = add(p, x, ids[r], st)
        if stat.S_ISDIR(st.st_mode): ids[os.path.join(r, x)] = i
out = []; cur = b''
for x in rec:
    if len(cur) + len(x) > 1 << 20: out.append(cur); cur = b''
    cur += x
out.append(cur); pos = la
for k, b in enumerate(out):
    h = struct.pack('<IIQQII', 0x4e585443, len(b), gen, 1 + k, (1 if k == 0 else 0) | (2 if k == len(out) - 1 else 0), 0); c = lib.c(h + b, len(h) + len(b)); t = h[:28] + struct.pack('<I', c) + b; f.seek(pos * B); f.write(t + b'\0' * (-len(t) % B)); pos += (len(t) + B - 1) // B
assert pos <= la + lb, 'log too small'; print(f'{len(rec)} items, {(nxt - data) >> 8} MiB')
