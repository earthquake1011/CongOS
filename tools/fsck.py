#!/usr/bin/env python3
"""Independent CongFS checker. usage: fsck.py IMAGE [-l]   As a module: load(bytes-like) -> (files, problems)."""
import struct, sys, mmap
B = 4096
T = []
for i in range(256):
    c = i
    for _ in range(8): c = c >> 1 ^ (0x82f63b78 if c & 1 else 0)
    T.append(c)
try:
    from crc32c import crc32c as crc                                  # optional speed-up
except ImportError:
    def crc(b):
        c = 0xffffffff
        for x in b: c = T[(c ^ x) & 255] ^ c >> 8
        return c ^ 0xffffffff
def load(img):
    size = len(img); bad = []; f = '<QIIQQQQ16sI'; h = img[:struct.calcsize(f)]; magic, ver, lb, blocks, la, lb2, data, uuid, c = struct.unpack(f, h)
    if magic != 0x3153464731534f43 or blocks * B != size: return None, ['no superblock']
    if bytes(img[(blocks - 1) * B:(blocks - 1) * B + len(h)]) != h: bad.append('superblock copies differ')
    def txns(base, first):
        pos = 0; g = sq = None
        while pos < lb:
            o = (base + pos) * B; m, ln, gen, seq, fl, cc = struct.unpack('<IIQQII', img[o:o + 32])
            if m != 0x4e585443 or (g is None and not fl & 1) or (g is not None and (gen != g or seq != sq)) or pos * B + 32 + ln > lb * B: return
            raw = bytearray(img[o:o + 32 + ln]); raw[28:32] = b'\0' * 4
            if crc(bytes(raw)) != cc: return
            yield gen, fl, bytes(raw[32:]); g = gen; sq = seq + 1; pos += (32 + ln + B - 1) // B
    best = None
    for base in (la, lb2):
        t = list(txns(base, True))
        if any(x[1] & 2 for x in t) and (best is None or t[0][0] > best[0][0]): best = t
    if not best: return None, bad + ['no valid log']
    ent = {}
    for _, _, p in best:
        o = 0
        while o + 40 <= len(p):
            ty, nl, i, par, mode, sz, mt, ll, nx = struct.unpack('<HHIIIQQII', p[o:o + 40]); xo = o + (40 + nl + ll + 7 & ~7)
            if nx < 40 or o + nx > len(p): bad.append('bad record'); break
            if ty == 2: ent.pop(i, None)
            else: ent[i] = (p[o + 40:o + 40 + nl].decode(errors='replace'), par, mode, sz, p[o + 40 + nl:o + 40 + nl + ll].decode(errors='replace'), [x for x in struct.iter_unpack('<III', p[xo:xo + (o + nx - xo) // 12 * 12]) if x[2]])
            o += nx
    used = {}; files = {}
    def path(i, d=0):
        if i == 1: return ''
        if i not in ent or d > 60: return None
        q = path(ent[i][1], d + 1); return None if q is None else q + '/' + ent[i][0]
    for i, (name, par, mode, sz, ln, xs) in ent.items():
        p = path(i)
        if p is None: bad.append(f'{name}: no parent'); continue
        if p in files: bad.append(f'{p}: two entries')
        for fb, db, n in xs:
            if db < data or db + n > blocks - 1: bad.append(f'{p}: extent outside data area ({fb},{db},{n})')
            for b in range(db, db + n):
                if b in used: bad.append(f'{p}: block {b} shared with {used[b]}'); break
                used[b] = p
        def read(xs=xs, sz=sz):
            o = bytearray((sz + B - 1) // B * B)
            for fb, db, n in xs: e = img[db * B:(db + n) * B]; k = max(0, min(len(o) - fb * B, len(e))); o[fb * B:fb * B + k] = e[:k]
            return bytes(o[:sz])
        files[p] = (mode, sz, ln, xs, read)
    return files, bad
if __name__ == '__main__':
    with open(sys.argv[1], 'rb') as f: m = mmap.mmap(f.fileno(), 0, prot=mmap.PROT_READ)
    files, bad = load(m)
    if '-l' in sys.argv:
        for p, x in sorted((files or {}).items()): print(f'{x[0]:o} {x[1]:>10} {p}', x[2] and '-> ' + x[2], x[3][:4])
    print('problems:', bad if bad else 'none', '| items:', len(files or {})); sys.exit(bool(bad))
