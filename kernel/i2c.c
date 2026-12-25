// Touchpads that speak HID over I2C, behind the DesignWare controllers of AMD laptops (Renoir and relatives).
// The addresses normally come from ACPI bytecode; here the usual places are probed and the answer is verified.
#include "pci.h"
struct i2c { volatile u32 *r; }; struct pad { struct i2c c; u8 addr; u16 in, cmd, data, max; struct hid *h; volatile u32 *gpio; };
static bool xfer(struct i2c *c, u8 addr, const u8 *w, int wn, u8 *rd, int rn) {
    volatile u32 *r = c->r; r[0x6c / 4] = 0; for (int i = 0; i < 200 && r[0x9c / 4] & 1; i++) udelay(10); r[0] = 0x65; r[1] = addr; r[0x1c / 4] = 132; r[0x20 / 4] = 239; r[0x30 / 4] = 0; r[0x6c / 4] = 1; (void)r[0x40 / 4];
    int sent = 0, asked = 0, got = 0; u64 end = now_ns() + 30000000; while (sent < wn || got < rn) {
        if (r[0x34 / 4] & 0x40) { (void)r[0x54 / 4]; r[0x6c / 4] = 0; return false; }                      // nobody answered
        if (now_ns() > end) { r[0x6c / 4] = 0; return false; }
        while (r[0x70 / 4] & 2 && r[0x74 / 4] < 16 && (sent < wn || (asked < rn && asked - got < 24))) { u32 v; if (sent < wn) { v = w[sent++]; if (sent == wn && !rn) v |= 0x200; } else { v = 0x100 | (asked == 0 && wn ? 0x400 : 0) | (asked == rn - 1 ? 0x200 : 0); asked++; } r[0x10 / 4] = v; }
        while (got < rn && r[0x78 / 4]) rd[got++] = r[0x10 / 4]; breathe();
    }
    for (int i = 0; i < 300 && !(r[0x34 / 4] & 0x200); i++) udelay(10); (void)r[0x60 / 4]; bool ok = !(r[0x34 / 4] & 0x40); (void)r[0x54 / 4]; return ok;
}
static void worker(void *a) {
    struct pad *p = a; u8 *b = kmalloc(p->max + 8); u64 last = now_ns(); int quiet = 0;
    for (;;) { u64 now = now_ns(); bool ready = !(*p->gpio >> 16 & 1); if (ready) { quiet = 0; if (xfer(&p->c, p->addr, 0, 0, b, p->max)) { int n = b[0] | b[1] << 8; if (n > 2 && n <= p->max) { hid_report(p->h, b + 2, n - 2); last = now; continue; } } else quiet = 50; }
        u64 f = irq_save(); wait_on(0, now_ns() + (quiet ? 100000000 : now - last < 2000000000 ? 4000000 : 20000000)); irq_restore(f); if (quiet) quiet--; }       // the line is watched often while the pad is in use, rarely otherwise
}
void i2c_init(void) {
    u32 v[4]; cpuid(0, 0, v); if (in_vm || v[1] != 0x68747541) return;     // "Auth"enticAMD
    static const u32 base[4] = {0xfedc2000, 0xfedc3000, 0xfedc4000, 0xfedc5000}; static const u8 addrs[] = {0x2c, 0x15, 0x2a, 0x20, 0x38, 0x4b, 0x5d, 0x10}; static const u16 regs[] = {0x20, 0x01, 0x00}; volatile u8 *aoac = mmio_map(0xfed81e00, 256, false); volatile u32 *gpio = mmio_map(0xfed81500, 1024, false);
    for (int c = 3; c >= 0; c--) {
        volatile u8 *pw = aoac + 0x40 + (5 + c) * 2; *pw = (*pw & ~3) | 8; for (int i = 0; i < 100 && (pw[1] & 7) != 7; i++) udelay(100);
        struct i2c k = {mmio_map(base[c], 4096, false)}; if (k.r[0xfc / 4] != 0x44570140) continue;
        for (u32 i = 0; i < NELEM(addrs); i++) for (u32 j = 0; j < NELEM(regs); j++) {
            u8 q[2] = {regs[j], regs[j] >> 8}, d[30]; if (!xfer(&k, addrs[i], q, 2, d, 30)) break; if (d[0] != 30 || d[1] || d[2] || d[3] != 1) continue;
            struct pad *p = kzalloc(sizeof *p); p->c = k; p->addr = addrs[i]; u16 rl = d[4] | d[5] << 8, rr = d[6] | d[7] << 8; p->in = d[8] | d[9] << 8; p->max = MIN(d[10] | d[11] << 8, 1024); p->cmd = d[16] | d[17] << 8; p->data = d[18] | d[19] << 8; p->gpio = gpio + 9;
            u8 on[4] = {p->cmd, p->cmd >> 8, 0, 8}, rst[4] = {p->cmd, p->cmd >> 8, 0, 1}, z[2], rq[2] = {rr, rr >> 8}; xfer(&k, p->addr, on, 4, 0, 0); xfer(&k, p->addr, rst, 4, 0, 0); for (int t = 0; t < 100 && *p->gpio >> 16 & 1; t++) sleep_ns(5000000); xfer(&k, p->addr, 0, 0, z, 2);
            u8 *rep = kmalloc(rl + 1); if (rl > 4096 || !xfer(&k, p->addr, rq, 2, rep, rl)) { kprintf("touchpad: cannot read its description\n"); return; } p->h = hid_parse(rep, rl); kfree(rep); int id = hid_input_mode(p->h);
            if (id >= 0) { u8 m[] = {p->cmd, p->cmd >> 8, 0x30 | id, 3, p->data, p->data >> 8, 4, 0, id, 3}; xfer(&k, p->addr, m, sizeof m, 0, 0); } kprintf("touchpad: %02x%02x:%02x%02x on bus %d address %x%s\n", d[21], d[20], d[23], d[22], c, p->addr, hid_is_touchpad(p->h) ? ", multitouch" : ""); struct thread *t = thread_new("touchpad", worker, p); thread_ready(t); return;
        }
    }
    kprintf("touchpad: none found\n");
}
