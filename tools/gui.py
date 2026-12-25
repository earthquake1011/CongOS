#!/usr/bin/env python3
"""Drive CongOS in a headless VM. Steps: key:<qemu-key>  type:<text>  move:<x>,<y>  click[:button]  wheel:<n>  dbl  down  up  wait:<s>  shot:<name>
Screenshots go to build/shots/<name>.png, the serial log to build/<TAG>-serial.txt."""
import os, socket, subprocess, sys, time, shutil
from PIL import Image
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
subprocess.run('./build.sh ' + os.environ.get('MAKEARGS', '') + ' > build/log.txt 2>&1', shell=True, check=True)
os.makedirs('build/esp/EFI/BOOT', exist_ok=True); os.makedirs('build/shots', exist_ok=True)
shutil.copy('build/congos.efi', 'build/esp/EFI/BOOT/BOOTX64.EFI'); shutil.copy('/usr/share/OVMF/OVMF_VARS_4M.fd', 'build/' + os.environ.get('TAG', 'gui') + '-vars.fd')
tag = os.environ.get('TAG', 'gui'); mon = f'build/{tag}-mon.sock'; serial = f'build/{tag}-serial.txt'
for f in (mon, serial):
    if os.path.exists(f): os.unlink(f)
extra = os.environ.get('QEMU', '').split()
vm = subprocess.Popen(['qemu-system-x86_64', '-machine', 'q35', '-accel', 'kvm', '-cpu', 'host', '-m', os.environ.get('MEM', '2G'), '-smp', '4', '-display', 'none', '-no-reboot',
    '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd', '-drive', 'if=pflash,format=raw,file=build/' + tag + '-vars.fd',
    '-drive', 'format=raw,snapshot=on,file=fat:build/esp', '-serial', 'file:' + serial, '-monitor', f'unix:{mon},server,nowait', '-device', 'isa-debug-exit,iobase=0xf4']
    + ([] if '-netdev' in extra else ['-net', 'none']) + extra)
def log(): 
    try: return open(serial, errors='replace').read()
    except FileNotFoundError: return ''
t0 = time.time()
while 'first frame' not in log() and time.time() - t0 < 25 and vm.poll() is None: time.sleep(.05)
while not os.path.exists(mon) and vm.poll() is None: time.sleep(.02)
s = socket.socket(socket.AF_UNIX); s.connect(mon)
def cmd(c):
    s.sendall(c.encode() + b'\n'); b = b''
    while not b.endswith(b'(qemu) '): b += s.recv(65536)
    return b
b = b''
while not b.endswith(b'(qemu) '): b += s.recv(65536)
names = {' ': 'spc', '/': 'slash', '.': 'dot', '-': 'minus', '\n': 'ret', ',': 'comma', ';': 'semicolon', "'": 'apostrophe', '=': 'equal', '[': 'bracket_left', ']': 'bracket_right', '\\': 'backslash', '`': 'grave_accent'}
shift = dict(zip('!@#$%^&*()_+{}:"|<>?~', ['1','2','3','4','5','6','7','8','9','0','minus','equal','bracket_left','bracket_right','semicolon','apostrophe','backslash','comma','dot','slash','grave_accent']))
def key(k): cmd(f'sendkey {k} 8'); time.sleep(.022)
pos = None
def move(x, y):                                                     # home to the corner first; small steps avoid pointer acceleration
    global pos
    if pos is None:
        for _ in range(12): cmd('mouse_move -200 -200')
        pos = (0, 0); time.sleep(.1)
    dx, dy = x - pos[0], y - pos[1]
    while dx or dy:
        a = max(-6, min(6, dx)); b = max(-6, min(6, dy)); cmd(f'mouse_move {a} {b}'); dx -= a; dy -= b; time.sleep(.0015)
    pos = (x, y); time.sleep(.06)
def btn(n): cmd(f'mouse_button {n}'); time.sleep(.05)
for a in sys.argv[1:]:
    if vm.poll() is not None: break
    op, _, v = a.partition(':')
    if op == 'key': key(v)
    elif op == 'type':
        for c in v.replace('\\n', '\n'): key(names.get(c) or ('shift-' + shift[c] if c in shift else 'shift-' + c.lower() if c.isupper() else c))
    elif op == 'move': move(*map(int, v.split(',')))
    elif op == 'wheel':                                              # 3: three notches up, -3: down
        for _ in range(abs(int(v))): cmd(f'mouse_move 0 0 {1 if int(v) > 0 else -1}'); time.sleep(.03)
    elif op == 'click': btn(int(v or 1)); btn(0)
    elif op == 'dbl': btn(1); btn(0); btn(1); btn(0)
    elif op == 'down': btn(1)
    elif op == 'up': btn(0)
    elif op == 'wait': time.sleep(float(v))
    elif op == 'shot':
        time.sleep(.15); cmd(f'screendump build/shots/{v}.ppm'); Image.open(f'build/shots/{v}.ppm').save(f'build/shots/{v}.png'); os.unlink(f'build/shots/{v}.ppm')
print(log()[-int(os.environ.get('TAIL', 1500)):].split('CongOS kernel', 1)[-1])
if vm.poll() is None: vm.kill()
