#!/usr/bin/env python3
"""Power-failure test. Runs a workload while QEMU logs every write and flush, then rebuilds the disk as it could look after losing power at many
points (everything before the last flush, plus a random part of what came after it) and checks each one with tools/fsck.py.
usage: crash.py [steps] [crash points] [seed]"""
import os, random, struct, subprocess, sys, ctypes, time
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); sys.path.insert(0, 'tools')
steps, points, seed = (int(sys.argv[i]) if len(sys.argv) > i else d for i, d in ((1, 400), (2, 250), (3, 1)))
d = f'build/crash-{seed}'; os.makedirs(d, exist_ok=True); open(d + '/crc.c', 'w').write('unsigned c(const unsigned char*p,long n){unsigned long long v=~0u;while(n>=8){v=__builtin_ia32_crc32di(v,*(unsigned long long*)p);p+=8;n-=8;}unsigned w=v;while(n--)w=__builtin_ia32_crc32qi(w,*p++);return~w;}')
subprocess.check_call(['gcc', '-O2', '-msse4.2', '-shared', '-fPIC', '-o', d + '/crc.so', d + '/crc.c']); lib = ctypes.CDLL('./' + d + '/crc.so'); lib.c.argtypes = [ctypes.c_char_p, ctypes.c_long]; lib.c.restype = ctypes.c_uint
import fsck; fsck.crc = lambda b: lib.c(b, len(b))
img, log = d + '/disk.img', d + '/log'; open(img, 'wb').write(bytes(24 << 20)); open(log, 'wb').truncate(3 << 30)
subprocess.check_call(['build/root/bin/mkcongfs', img]); base = bytearray(open(img, 'rb').read())
out = subprocess.run(['tools/vmrun.sh', f'fstest {steps} {seed}', '-blockdev', f'driver=file,filename={img},node-name=f0', '-blockdev', f'driver=file,filename={log},node-name=f1', '-blockdev', 'driver=blklogwrites,node-name=l0,file=f0,log=f1,log-sector-size=512', '-device', 'nvme,drive=l0,serial=t'], capture_output=True, text=True, env={**os.environ, 'T': '45'}).stdout
print('\n'.join(x for x in out.splitlines() if 'fstest' in x or 'BAD' in x or 'congfs' in x or 'PANIC' in x or 'FINISH' in x or 'nvme:' in x))
f = open(log, 'rb'); magic, ver, n, ss = struct.unpack('<QQQI', f.read(28)); assert magic == 0x6a736677736872; f.seek(ss); ops = []
for _ in range(n):
    s, c, fl, dl = struct.unpack('<QQQQ', f.read(ss)[:32]); ops.append((s * ss, f.read(c * ss) if c and not fl & 4 else b'', fl))
flushes = [i for i, o in enumerate(ops) if o[2] & 1]; print(f'{n} operations, {len(flushes)} flushes, {sum(len(o[1]) for o in ops) >> 20} MiB written')
def ok(p, x):
    if not (p.startswith('/root/t/s') and '.' not in p): return True
    b = x[4](); m, sd, sz, _ = struct.unpack('<IIII', b[:16]) if len(b) >= 16 else (0,) * 4
    if m != 0x54534554 or sz != len(b): return False
    return check.g(b, len(b)) == 1
open(d + '/g.c', 'w').write('int g(const unsigned char*b,long n){unsigned h[4];__builtin_memcpy(h,b,16);unsigned s=h[1]*2654435761u+1;for(long i=16;i<n;i++){s=s*1664525+1013904223;if(b[i]!=(unsigned char)(s>>24))return 0;}return 1;}')
subprocess.check_call(['gcc', '-O2', '-shared', '-fPIC', '-o', d + '/g.so', d + '/g.c']); check = ctypes.CDLL('./' + d + '/g.so'); check.g.argtypes = [ctypes.c_char_p, ctypes.c_long]
rng = random.Random(seed); at = sorted(rng.sample(range(n), min(points, n))); cur = bytearray(base); done = 0; fails = 0; files = 0; t = time.time()
for p in at:
    last = max([i for i in flushes if i <= p], default=-1)
    for i in range(done, last + 1): o, b, _ = ops[i]; cur[o:o + len(b)] = b
    done = max(done, last + 1); im = bytearray(cur)
    for o, b, _ in ops[last + 1:p + 1]:                              # not yet flushed: each 512-byte sector may or may not have made it
        r = rng.random()
        if r < .4: im[o:o + len(b)] = b
        elif r < .8:
            for k in range(0, len(b), 512):
                if rng.random() < .5: im[o + k:o + k + 512] = b[k:k + 512]
    fs, bad = fsck.load(im); bad = list(bad)
    if fs is not None: bad += [q + ': contents damaged' for q, x in fs.items() if not ok(q, x)]; files += len(fs)
    if fs is None or bad: fails += 1; print(f'crash after operation {p}:', bad[:4])
    if fails > 5: break
fs, bad = fsck.load(open(img, 'rb').read()); print('final image:', bad or 'clean', len(fs or {}), 'items')
print(f'{"FAILED" if fails or bad or "0 bad" not in out else "PASS"}: {len(at)} crash points, {fails} damaged, {files // max(len(at), 1)} items on average, {time.time() - t:.0f} s'); os.unlink(log); sys.exit(bool(fails or bad))
