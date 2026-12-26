// Display, PS/2 keyboard and mouse, power control.
#include "os.h"
static struct bootinfo fb;
static u64 fb_mmap(struct file *f, u64 off, u64 len, u64 *attr) { if (off + len > ALIGN_UP((u64)fb.fb_pitch * fb.fb_h * 4, PAGE)) return 0; *attr = 1 << 7; return fb.fb_phys + off; }   // write combining
bool display_beat(u64 *at, u64 *every);
static s64 fb_ioctl(struct file *f, u32 c, u64 a) { if (c == 0x46f0) { if (!user_ok((void *)a, 16, true)) return -EFAULT; u64 v[2]; if (!display_beat(v, v + 1)) return -ENOTTY; memcpy((void *)a, v, 16); return 0; } if (c == 0x46f1) { if (!user_ok((void *)a, 4, true)) return -EFAULT; int v = swirl_stop(); if (v < 0) return -ENOTTY; *(int *)a = v; return 0; } if (c != 0x4600) return -ENOTTY; if (!user_ok((void *)a, 16, true)) return -EFAULT; u32 *o = (void *)a; o[0] = fb.fb_w; o[1] = fb.fb_h; o[2] = fb.fb_pitch; o[3] = fb.fb_bgr; return 0; }
static const struct fops fb_ops = {.mmap = fb_mmap, .ioctl = fb_ioctl};
const struct bootinfo *fb_of(struct file *f) { return f && f->ops == &fb_ops ? &fb : 0; }      // for the graphics chip: whoever holds the screen may let it draw there
void fb_init(struct bootinfo *b) { fb = *b; if (fb.fb_phys) dev_add("fb0", &fb_ops, 0)->rdev = 29 << 8; }

// All input devices feed one queue of evdev-style records.
struct iev { u64 sec, usec; u16 type, code; s32 val; };
#define NQ 512u
static struct iev iq[NQ]; static u32 ir, iw; static struct evq ievq;
static u32 presses_seen; static struct waitq pressq;
void input_event(int type, int code, int val) {
    if (type == 1 && val == 1) presses_seen++;
    if (iw - ir == NQ) ir++;
    u64 t = now_ns() / 1000; iq[iw++ % NQ] = (struct iev){t / 1000000, t % 1000000, type, code, val};
    if (!type) { ev_wake(&ievq); wake_all(&pressq); }
}
static s64 in_read(struct file *f, void *b, u64 n, s64 *p) {
    if (ir == iw) { if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&ievq, ir != iw); if (r) return r; }
    u64 k = 0; while (ir != iw && k + sizeof(struct iev) <= n) { memcpy((u8 *)b + k, &iq[ir++ % NQ], sizeof(struct iev)); k += sizeof(struct iev); } return k;
}
static int in_poll(struct file *f, struct pollent *e) { ev_add(&ievq, e); return ir != iw ? POLLIN : 0; }
static s64 in_write(struct file *f, const void *b, u64 n, s64 *p);
static const struct fops in_ops = {.read = in_read, .poll = in_poll, .write = in_write};
static void kbd_byte(u8 b) {
    static bool ext; static u8 skip; static const u8 emap[128] = {[0x1c] = 96, [0x1d] = 97, [0x20] = 113, [0x2e] = 114, [0x30] = 115, [0x35] = 98, [0x37] = 99, [0x38] = 100, [0x47] = 102, [0x48] = 103, [0x49] = 104, [0x4b] = 105, [0x4d] = 106, [0x4f] = 107, [0x50] = 108, [0x51] = 109, [0x52] = 110, [0x53] = 111, [0x5b] = 125, [0x5c] = 126, [0x5d] = 127, [0x5e] = 116, [0x5f] = 142};
    if (b == 0xfa || b == 0xfe) return;                             // the keyboard's answer to a command
    if (skip) { skip--; return; }
    if (b == 0xe1) { skip = 2; return; }
    if (b == 0xe0) { ext = true; return; }
    int c = ext ? emap[b & 127] : b & 127; static u8 down[32]; bool dn = !(b & 128); ext = false; if (!c) return;
    bool was = down[c / 8] >> (c & 7) & 1; if (dn) down[c / 8] |= 1 << (c & 7); else down[c / 8] &= ~(1 << (c & 7));
    input_event(1, c, dn ? was ? 2 : 1 : 0); input_event(0, 0, 0);
}
static u8 mpk[4]; static int mpn, mlen = 3;
static void mouse_byte(u8 b) {
    static u8 last; if (!mpn && !(b & 8)) return;                   // resynchronise on the first byte
    mpk[mpn++] = b; if (mpn < mlen) return;
    mpn = 0; int dx = mpk[1] - (mpk[0] << 4 & 256), dy = mpk[2] - (mpk[0] << 3 & 256);
    if (dx) input_event(2, 0, dx);
    if (dy) input_event(2, 1, -dy);
    if (mlen == 4 && mpk[3]) input_event(2, 8, -(s8)mpk[3]);
    for (int i = 0; i < 3; i++) if ((mpk[0] ^ last) >> i & 1) input_event(1, 0x110 + i, mpk[0] >> i & 1);
    last = mpk[0]; input_event(0, 0, 0);
}
static void ps2_irq(void *a) { for (int i = 0; i < 32; i++) { u8 s = inb(0x64); if (!(s & 1) || s == 0xff) break; u8 b = inb(0x60); if (s & 0x20) mouse_byte(b); else kbd_byte(b); } }
// Some laptops describe the keyboard interrupt only in ACPI bytecode. If it does not arrive, polling keeps the keyboard alive.
static void ps2_poll(void *a) { for (;;) { u8 s = inb(0x64); if (s & 1 && s != 0xff) ps2_irq(0); u64 f = irq_save(); wait_on(0, now_ns() + 10000000); irq_restore(f); } }
static bool ps2_wait(bool in) { for (int i = 0; i < 10000; i++) { u8 s = inb(0x64); if (in ? s & 1 : !(s & 2)) return true; udelay(10); } return false; }
static s64 in_write(struct file *f, const void *b, u64 n, s64 *p) {     // the desktop sets the Num Lock (1) and Caps Lock (2) lights
    (void)f; (void)p; struct iev e; if (n != sizeof e) return -EINVAL; memcpy(&e, b, n); if (e.type != 17) return -EINVAL; if (inb(0x64) == 0xff) return n; ps2_wait(false); outb(0x60, 0xed); sleep_ns(8000000); ps2_wait(false); outb(0x60, (e.val & 3) << 1); return n;
}
static void ps2_cmd(u8 c) { ps2_wait(false); outb(0x64, c); }
static int ps2_get(void) { return ps2_wait(true) ? inb(0x60) : -1; }
static int aux(u8 c) { ps2_cmd(0xd4); ps2_wait(false); outb(0x60, c); return ps2_get(); }
void input_init(void) {
    struct node *d = path_lookup(root, "/dev/input", true), *n = node_new(d, "event0", S_CHR | 0666); n->fops = &in_ops; n->rdev = 13 << 8 | 64;
    if (inb(0x64) == 0xff) { kprintf("ps2: no controller\n"); return; }
    ps2_cmd(0xad); ps2_cmd(0xa7); while (inb(0x64) & 1) inb(0x60);
    ps2_cmd(0x20); int cfg = ps2_get(); if (cfg < 0) cfg = 0; ps2_cmd(0x60); ps2_wait(false); outb(0x60, (cfg & ~0x33) | 0x40);
    ps2_cmd(0xa8); bool mouse = aux(0xf6) == 0xfa;
    if (mouse) { static const u8 rates[] = {200, 100, 80}; for (int i = 0; i < 3; i++) { aux(0xf3); aux(rates[i]); } aux(0xf2); if (ps2_get() == 3) mlen = 4; aux(0xf3); aux(100); aux(0xf4); }
    ps2_cmd(0xae); irq_legacy(1, ps2_irq, 0); irq_legacy(12, ps2_irq, 0);
    ps2_cmd(0x60); ps2_wait(false); outb(0x60, (cfg & ~0x30) | 0x43);
    if (!in_vm) { struct thread *t = thread_new("ps2poll", ps2_poll, 0); thread_ready(t); }
    kprintf("ps2: keyboard%s\n", mouse ? mlen == 4 ? ", wheel mouse" : ", mouse" : "");
}
// ACPI fixed hardware. The S5 sleep type comes from the _S5_ package in the DSDT.
static bool find_s5(u8 *fadt, u32 *a, u32 *b) {
    u64 d = *(u32 *)(fadt + 4) >= 148 ? *(u64 *)(fadt + 140) : 0; if (!d) d = *(u32 *)(fadt + 40);
    u8 *t = P2V(d); u32 len = *(u32 *)(t + 4);
    for (u32 i = 36; i + 16 < len; i++) if (!memcmp(t + i, "_S5_", 4) && t[i + 4] == 0x12) { u8 *q = t + i + 5; q += (*q >> 6) + 1; q++; if (*q == 10) q++; *a = *q++; if (*q == 10) q++; *b = *q; return true; }
    return false;
}
void power_off(void) {
    u8 *f = acpi_find("FACP"); u32 a, b; __asm__ volatile("cli"); kprintf("power off\n");
    if (f && find_s5(f, &a, &b)) { u32 p1 = *(u32 *)(f + 64), p2 = *(u32 *)(f + 68); outw(p1, a << 10 | 1 << 13); if (p2) outw(p2, b << 10 | 1 << 13); udelay(1000000); }
    panic("power off failed");
}
void power_reset(void) { __asm__ volatile("cli"); u8 *f = acpi_find("FACP"); if (f && *(u32 *)(f + 4) >= 129 && f[116] == 1) { outb(*(u64 *)(f + 120), f[128]); udelay(100000); } outb(0xcf9, 6); udelay(100000); ps2_cmd(0xfe); for (;;) __asm__ volatile("hlt"); }
// The order matters: files first, then what makes noise or radio waves, then what was written meanwhile, and the drive last.
void nvme_stop(void); void wifi_stop(void); void hda_stop(void); void usb_stop(void);
void gpu_stop(void); void devices_stop(void) { kprintf("stop: files\n"); fs_sync(); kprintf("stop: graphics\n"); gpu_stop(); kprintf("stop: sound\n"); hda_stop(); kprintf("stop: wifi\n"); wifi_stop(); fs_sync(); kprintf("stop: drive\n"); nvme_stop(); kprintf("stop: usb\n"); usb_stop(); }
// Sleep: programs are held, everything is saved, the processors idle until a key or button is pressed. The desktop shows a black screen.
// Firmware-assisted sleep (s2idle with the display switched off) needs the graphics driver and is not done yet.
bool asleep;
s64 power_sleep(void) {
    if (PROC->cls) return -EPERM;
    fs_sync(); asleep = true; for (struct proc *p = procs; p; p = p->next) if (p->cls) for (struct thread *t = p->threads; t; t = t->sibling) if (t->state == T_RUN && t != cur) lapic_ipi(cpus[t->last_cpu].lapic, 33);
    kprintf("sleep\n"); u64 t0 = now_ns(); u32 seen; do { seen = presses_seen; while (presses_seen == seen) wait_on(&pressq, 0); } while (now_ns() - t0 < 400000000);      // ignore the key that started it
    asleep = false; for (struct proc *p = procs; p; p = p->next) if (p->cls) for (struct thread *t = p->threads; t; t = t->sibling) if (t->state == T_BLOCK && t->held) thread_wake(t);
    kprintf("awake after %lu s\n", (now_ns() - t0) / 1000000000); return 0;
}
