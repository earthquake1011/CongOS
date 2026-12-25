#!/usr/bin/env python3
"""Lays out a disk like the real laptop: GPT, a foreign partition, and an ext4 partition holding /congos/congos.img. Runs CongOS on it and
proves that no byte outside congos.img changed. Also checks that unsafe images are refused."""
import os, struct, subprocess, sys, zlib, hashlib
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); os.environ['PATH'] += ':/sbin:/usr/sbin'
d = 'build/ext4t' + ('f' if '-f' in sys.argv else ''); subprocess.call(['rm', '-rf', d]); os.makedirs(d + '/src/congos'); sh = lambda *a: subprocess.run(a, check=True, capture_output=True, text=True).stdout
FRAG = '-f' in sys.argv; MB = 1 << 20; IMG = 100 if FRAG else 200
with open(d + '/src/congos/congos.img', 'wb') as f:
    for _ in range(IMG // 50): f.write(os.urandom(50 * MB))
sh('build/root/bin/mkcongfs', d + '/src/congos/congos.img'); os.makedirs(d + '/src/home/user')
for i in range(200): open(f'{d}/src/home/user/f{i}', 'wb').write(os.urandom(5000 + i * 37))
P1, P2 = 32 * MB, 300 * MB; ext = d + '/ext4'; open(ext, 'wb').truncate(P2)
if FRAG:                                                            # thousands of small files, every second one deleted, so that the image ends up in many pieces
    os.rename(d + '/src/congos/congos.img', d + '/congos.img'); os.makedirs(d + '/src/fill')
    for i in range(5000): open(f"{d}/src/fill/{i}", "wb").write(os.urandom(12288 + i % 7 * 8192))
sh('mke2fs', '-q', '-t', 'ext4', '-b', '4096', '-N', '8192', '-d', d + '/src', ext)
if FRAG: subprocess.run(['debugfs', '-w', '-f', '-', ext], input='\n'.join(f'rm /fill/{i}' for i in range(0, 5000, 2)) + f'\nwrite {d}/congos.img /congos/congos.img\n', text=True, capture_output=True, check=True); os.unlink(d + '/congos.img')
subprocess.call(['rm', '-rf', d + '/src'])
disk = d + '/disk'; total = MB + P1 + P2 + MB
def entry(a, n): return os.urandom(16) + os.urandom(16) + struct.pack('<QQQ', a // 512, (a + n) // 512 - 1, 0) + b'\0' * 72
tab = (entry(MB, P1) + entry(MB + P1, P2)).ljust(128 * 128, b'\0'); h = struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0, 1, total // 512 - 1, 34, total // 512 - 34, os.urandom(16), 2, 128, 128, zlib.crc32(tab))
with open(disk, 'wb') as f:
    f.write(b'\0' * 510 + b'\x55\xaa' + h.ljust(512, b'\0') + tab); f.seek(MB); f.write(os.urandom(P1)); f.seek(MB + P1)
    with open(ext, 'rb') as e:
        while (b := e.read(16 * MB)): f.write(b)
    f.truncate(total)
import re
exts = []                                                           # leaf lines look like " 1/ 1   1/ 5     0 - 32767  34816 - 67583  32768"
for l in sh('debugfs', '-R', 'dump_extents /congos/congos.img', ext).splitlines():
    m = re.match(r'\s*(\d+)/\s*(\d+)\s+\d+/\s*\d+\s+\d+\s*-\s*\d+\s+(\d+)\s*-\s*(\d+)', l)
    if m and m[1] == m[2]: exts.append((int(m[3]), int(m[4])))
base = (MB + P1) // 4096; inside = set()
for a, b in exts: inside.update(range(base + a, base + b + 1))
print(f'{len(exts)} pieces, {len(inside) >> 8} MiB'); assert len(inside) == IMG * 256
hashes = lambda: [hashlib.blake2b(b, digest_size=8).digest() for b in iter(lambda f=open(disk, 'rb'): f.read(4096), b'')]
before = hashes(); os.unlink(ext)
def differ():                                                       # compare against the pristine hashes, reading the disk once
    return [i for i, a in enumerate(hashes()) if a != before[i]]
def run(cmd, t='40'): return subprocess.run(['tools/vmrun.sh', cmd, '-drive', f'if=none,id=d,format=raw,file={disk}', '-device', 'nvme,drive=d,serial=t'], capture_output=True, text=True, env={**os.environ, 'T': t}).stdout
show = lambda o: print('\n'.join('   ' + x for x in o.splitlines() if any(k in x for k in ('congfs', 'nvme0:', 'fstest', 'BLOCK', 'PANIC', 'MB/s', 'FINISH', 'same', 'bad', 'BAD'))))
o = run(f'fstest 400 5; yes 0123456789abcde | head -c {40000000 if FRAG else 90000000} > /root/huge; sync; sha256sum /root/huge > /root/sum; df'); show(o)
o2 = run('fstest 0; a=$(date +%s%N); sha256sum /root/huge > /tmp/s; cmp=$(cat /tmp/s); [ "$cmp" = "$(cat /root/sum)" ] && echo same contents after reboot'); show(o2)
ch = differ(); out = [i for i in ch if i not in inside]
print(f'{len(ch)} blocks changed, {len(out)} of them outside congos.img')
with open(disk, 'rb') as f, open(ext, 'wb') as e: f.seek(MB + P1); [e.write(f.read(16 * MB)) for _ in range(P2 // (16 * MB))]
r = subprocess.run(['e2fsck', '-fn', ext], capture_output=True, text=True); print('e2fsck:', 'clean' if r.returncode == 0 else r.stdout[-300:]); os.unlink(ext)
with open(disk, 'r+b') as f: f.seek(MB + P1 + 1024 + 0x60); v = struct.unpack('<I', f.read(4))[0]; f.seek(-4, 1); f.write(struct.pack('<I', v | 4))
o3 = run('echo x > /root/new; df', '15'); show(o3); refused = 'not shut down cleanly' in o3
ok = not out and r.returncode == 0 and 'same contents' in o2 and '0 bad' in o and 'check ok' in o2 and refused; print('PASS' if ok else 'FAILED'); subprocess.call(['rm', '-rf', d]); sys.exit(not ok)
