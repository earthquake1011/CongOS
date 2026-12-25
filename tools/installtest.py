#!/usr/bin/env python3
"""install against a local mirror that breaks things: cut lines, altered packages, a killed installer, a power cut. Every faulty package must be refused, and a second run must end with exactly the files of an undisturbed installation.
The first run fetches a few small packages from Alpine into build/mirror; the program list there is the real signed one."""
import fsck, os, re, subprocess, sys
from mirror import Mirror, ROOT
os.chdir(ROOT); PROG = 'git jq'; bad = 0; V = 'jq'
LIST = r'''list() { (cd /; for f in /usr/share/installed/*; do case $f in *'*') ;; *) echo "$f"; cat "$f"; tail -n +2 "$f" | while read x; do if [ -L "$x" ]; then readlink "$x"; else sha256sum "$x"; fi; done;; esac; done) | sha256sum; ls -A /usr/share/installed | wc -l; }
isin() { case $(readlink /proc/$1/exe) in */install) true;; *) false;; esac; }
left() { for d in /proc/[0-9]*; do isin ${d#/proc/} && echo x; done | wc -l; }
boss() { for d in /proc/[0-9]*; do if isin ${d#/proc/}; then q=$(grep PPid $d/status | tr -dc 0-9); isin $q && echo $q; fi; done | head -n 1; }     # the installer itself: the parent of the fetching processes
'''
def vm(m, script, disk=None, t=60): r = subprocess.run(['tools/vmrun.sh', m.setup() + LIST + script] + (['-drive', f'if=none,id=d,format=raw,file={disk}', '-device', 'nvme,drive=d,serial=t'] if disk else []), env=dict(os.environ, T=str(t), SMP='4', MEM='1G'), capture_output=True, text=True, errors='replace'); return re.sub('\x1b\\[[0-9;]*[mK]', '', r.stdout)
def report(name, ok, out): global bad; bad += not ok; print('ok  ' if ok else 'FAIL', name, '' if ok else '\n' + out[-1800:], flush=True)
def state(o): return re.findall(r'^([0-9a-f]{64}  -\n\d+)$', o, re.M)
hit = lambda p, w: p.rsplit('/', 1)[1].startswith(w + '-')
m = Mirror(); o = vm(m, f'install {PROG}; echo rc $?; list; jq --version; git --version; install {PROG} && echo again $?'); good = state(o); n = len([a for a in m.asked if a.endswith('.apk')])
report(f'undisturbed: {n} packages over {m.links} connections', len(good) == 1 and 'rc 0' in o and 'jq-' in o and 'git version' in o and 'again 0' in o and o.count('already installed and up to date') == 2 and m.links <= 14, o); good = good[0] if good else ''
cuts = []
def cutter(path, k, d):                                             # every package is cut once, at a different place
    if path.endswith('.apk') and k == 1: cuts.append(path); return d[:len(d) * (len(cuts) % 5) // 5], True
m = Mirror(fault=cutter); o = vm(m, f'install {PROG}; echo rc $?; list'); report(f'every download cut once ({len(cuts)})', 'rc 0' in o and state(o) == [good] and len(cuts) == n, o)
def refused(name, fault, why):
    on = [True]; m = Mirror(fault=lambda p, k, d: fault(d) if on[0] and hit(p, V) else None); d = f'build/it-{os.getpid()}.img'; subprocess.run(f'truncate -s 600M {d}; build/root/bin/mkcongfs {d}', shell=True, check=True, capture_output=True)
    a = vm(m, f'install jq; echo rc $?; ls /usr/bin/jq /usr/share/installed/jq; sleep 0.3; echo left $(left); sync', d); on[0] = False; b = vm(m, f'install {PROG}; echo rc $?; list', d); os.unlink(d)
    report(name, 'rc 1' in a and why in a and a.count('No such file') == 2 and 'left 0' in a and 'rc 0' in b and state(b) == [good], a + b)
flip = lambda d, at: d[:at] + bytes([d[at] ^ 1]) + d[at + 1:]
refused('one bit altered in the files', lambda d: flip(d, len(d) * 2 // 3), 'install: jq: '); refused('one bit altered in the description', lambda d: flip(d, 900), 'install: jq: '); refused('package too long', lambda d: d + b'x', 'larger than the signed list says'); refused('package too short', lambda d: d[:-1], 'not the size in the signed list'); refused('another package under this name', lambda d: open('build/mirror/' + [a for a in os.popen('cd build/mirror; ls -d main/x86_64/oniguruma-*').read().split()][0], 'rb').read(), 'install: jq: ')
for what, ends in (('killed', 'kill -9 $p; sleep 1; echo left $(left)'), ('stopped with SIGTERM', 'kill $p; sleep 1; echo left $(left)')):
    m = Mirror(rtt=.02, rate=2e6); o = vm(m, f'install {PROG} & sleep 3; echo before $(left); p=$(boss); {ends}; list; install {PROG}; echo rc $?; list'); s = state(o); report(f'installer {what} half way, second run', 'before 5' in o and 'left 0' in o and 'rc 0' in o and len(s) == 2 and s[0] != good and s[1] == good, o)
d = f'build/it-{os.getpid()}.img'; subprocess.run(f'truncate -s 600M {d}; build/root/bin/mkcongfs {d}', shell=True, check=True, capture_output=True); m = Mirror(rtt=.02, rate=2e6); o = vm(m, f'install {PROG} & sleep 2.5; sync; sleep 1; echo b > /proc/sysrq-trigger; sleep 60', d, 8); before = len(m.asked); o2 = vm(m, f'ls -A /usr/share/installed | wc -l; install {PROG}; echo rc $?; list', d); f = fsck.load(open(d, 'rb').read())[1]; os.unlink(d); f = [x for x in f if '/usr/ca' not in x];     # setup() replaces a file of the boot image, whose stored copy is ignored at the next start
report('power cut half way, second run', 'DID NOT FINISH' in o and 'rc 0' in o2 and state(o2) == [good] and not f and 'killed by' not in o2, o + o2 + str(f))
print('PASS' if not bad else f'FAILED: {bad}'); sys.exit(bool(bad))
