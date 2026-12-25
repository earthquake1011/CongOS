// xHCI host controller with HID devices, directly attached or behind hubs. One kernel thread per controller does all the work.
#include "pci.h"
struct trb { u64 p; u32 s, c; };
struct ring { struct trb *t; u32 i; u8 cyc; };
#define RN 256u
struct dev { u8 slot, speed, port, depth, parent, pport, mps0; u32 route; bool hub; int nports; struct ring ep0; u64 *out; u8 *in; struct { struct hid *h; struct ring r; u8 *buf; u16 len; u8 dci; bool boothub; } ep[4]; int nep; struct dev *kids[16]; };
struct xhci { volatile u8 *cap, *op, *rt; volatile u32 *db; int ports, slots, csz; u64 *dcbaa; struct ring cmd, ev; struct thread *th; struct dev *dev[256]; bool irq, change; struct trb done; bool got; u32 want; u8 *ctl; struct dev *root[64]; volatile u32 pend; };
static volatile u32 *R(volatile u8 *b, u32 o) { return (volatile u32 *)(b + o); }
static void ring_init(struct ring *r) { r->t = page_alloc_dma32(0); r->i = 0; r->cyc = 1; r->t[RN - 1] = (struct trb){V2P(r->t), 0, 6 << 10 | 2}; }
static u64 push(struct ring *r, u64 p, u32 s, u32 c) { struct trb *t = &r->t[r->i]; t->p = p; t->s = s; __atomic_store_n(&t->c, c | r->cyc, __ATOMIC_RELEASE); u64 a = V2P(t); if (++r->i == RN - 1) { r->t[RN - 1].c = (r->t[RN - 1].c & ~1u) | r->cyc; r->i = 0; r->cyc ^= 1; } return a; }
static void irq(void *a) { struct xhci *x = a; *R(x->op, 4) = 8; *R(x->rt, 0x20) |= 1; x->pend++; thread_wake(x->th); }
static void event(struct xhci *x, struct trb *e) {
    u32 type = e->c >> 10 & 63, slot = e->c >> 24, ep = e->c >> 16 & 31, cc = e->s >> 24;
    if (type == 33 || (type == 32 && ep == 1)) { x->done = *e; x->got = true; return; }
    if (type == 34) { x->change = true; return; }
    if (type != 32 || !x->dev[slot]) return;
    struct dev *d = x->dev[slot];
    for (int i = 0; i < d->nep; i++) if (d->ep[i].dci == ep) {
        int n = d->ep[i].len - (e->s & 0xffffff); if (cc == 1 || cc == 13) { if (d->ep[i].boothub) x->change = true; else if (n > 0) hid_report(d->ep[i].h, d->ep[i].buf, n); } else if (cc != 1) { return; }
        push(&d->ep[i].r, V2P(d->ep[i].buf), d->ep[i].len, 1 << 10 | 1 << 5 | 4); x->db[slot] = ep;
    }
}
static void poll_events(struct xhci *x) {
    bool any = false; for (;;) { struct trb *t = &x->ev.t[x->ev.i]; if ((__atomic_load_n(&t->c, __ATOMIC_ACQUIRE) & 1) != x->ev.cyc) break; struct trb e = *t; if (++x->ev.i == RN) { x->ev.i = 0; x->ev.cyc ^= 1; } any = true; event(x, &e); }
    if (any) *(volatile u64 *)(x->rt + 0x38) = V2P(&x->ev.t[x->ev.i]) | 8;
}
static int wait_done(struct xhci *x, int ms) { u64 end = now_ns() + ms * 1000000ull; while (now_ns() < end) { poll_events(x); if (x->got) { x->got = false; return x->done.s >> 24; } u64 f = irq_save(); wait_on(0, now_ns() + 1000000); irq_restore(f); } return -1; }
static int command(struct xhci *x, u64 p, u32 c) { x->got = false; push(&x->cmd, p, 0, c); x->db[0] = 0; return wait_done(x, 500); }
static int control(struct xhci *x, struct dev *d, u8 rt, u8 rq, u16 val, u16 idx, u16 len) {      // data goes through x->ctl; returns bytes or -1
    x->got = false; bool in = rt & 0x80; push(&d->ep0, rt | rq << 8 | (u64)val << 16 | (u64)idx << 32 | (u64)len << 48, 8, 2 << 10 | 1 << 6 | (len ? in ? 3 << 16 : 2 << 16 : 0));
    if (len) push(&d->ep0, V2P(x->ctl), len, 3 << 10 | in << 16 | 1 << 2);
    push(&d->ep0, 0, 0, 4 << 10 | (len && in ? 0 : 1 << 16) | 1 << 5); x->db[d->slot] = 1; 
    int cc = wait_done(x, 1000); if (cc == 13) { cc = wait_done(x, 100); if (cc < 0) cc = 1; } if (cc == 1) return len;
    if (cc == 6 || cc == 4) { command(x, 0, 14 << 10 | 1 << 16 | (u32)d->slot << 24); command(x, V2P(&d->ep0.t[d->ep0.i]) | d->ep0.cyc, 16 << 10 | 1 << 16 | (u32)d->slot << 24); } return -1;
}
static u32 *ctx(struct xhci *x, void *b, int i) { return (u32 *)((u8 *)b + i * x->csz); }
static void drop(struct xhci *x, struct dev *d) { if (!d) return; for (int i = 0; i < 16; i++) drop(x, d->kids[i]); command(x, 0, 10 << 10 | (u32)d->slot << 24); x->dev[d->slot] = 0; x->dcbaa[d->slot] = 0; for (int i = 0; i < d->nep; i++) { if (d->ep[i].h) hid_free(d->ep[i].h); page_free(d->ep[i].r.t, 0); page_free(d->ep[i].buf, 0); } page_free(d->ep0.t, 0); page_free(d->out, 0); page_free(d->in, 0); kfree(d); }
static struct dev *attach(struct xhci *x, struct dev *parent, int port, int speed) {
    if (command(x, 0, 9 << 10) != 1) return 0;
    int slot = x->done.c >> 24; struct dev *d = kzalloc(sizeof *d); d->slot = slot; d->speed = speed; x->dev[slot] = d; ring_init(&d->ep0); d->out = page_alloc_dma32(0); d->in = page_alloc_dma32(0); x->dcbaa[slot] = V2P(d->out);
    if (parent) { d->port = parent->port; d->depth = parent->depth + 1; d->route = parent->route | (u32)MIN(port, 15) << (parent->depth * 4); d->parent = parent->slot; d->pport = port; } else d->port = port;
    ctx(x, d->in, 0)[1] = 3; u32 *s = ctx(x, d->in, 1), *e = ctx(x, d->in, 2); s[0] = d->route | speed << 20 | 1 << 27; s[1] = d->port << 16; if (parent && speed < 3) { struct dev *t = parent; while (t->speed != 3 && t->parent) t = x->dev[t->parent]; if (t->speed == 3) s[2] = t->slot | (t == parent ? port : d->pport) << 8; }
    int mps = speed == 4 || speed == 5 ? 512 : speed == 3 ? 64 : 8; e[1] = 3 << 1 | 4 << 3 | mps << 16; e[2] = V2P(d->ep0.t) | 1; e[4] = 8;
    int cc = command(x, V2P(d->in), 11 << 10 | (u32)slot << 24); if (cc != 1) { kprintf("usb: port %d: address failed (%d)\n", port, cc); drop(x, d); return 0; }
    sleep_ns(10000000); if (control(x, d, 0x80, 6, 0x100, 0, 8) < 0) { drop(x, d); return 0; }
    if (speed == 1 && x->ctl[7] != 8) { ctx(x, d->in, 0)[0] = 0; ctx(x, d->in, 0)[1] = 2; e[1] = (e[1] & 0xffff) | x->ctl[7] << 16; command(x, V2P(d->in), 13 << 10 | (u32)slot << 24); }
    if (control(x, d, 0x80, 6, 0x100, 0, 18) < 0) { drop(x, d); return 0; } u16 vid = *(u16 *)(x->ctl + 8), pid = *(u16 *)(x->ctl + 10); u8 cls = x->ctl[4];
    if (control(x, d, 0x80, 6, 0x200, 0, 9) < 0) { drop(x, d); return 0; } u16 tot = MIN(*(u16 *)(x->ctl + 2), 2048); if (control(x, d, 0x80, 6, 0x200, 0, tot) < 0) { drop(x, d); return 0; }
    u8 *cf = kmalloc(tot); memcpy(cf, x->ctl, tot); u8 cv = cf[5]; ctx(x, d->in, 0)[0] = 0; ctx(x, d->in, 0)[1] = 1; int maxdci = 1, iface = -1, rlen = 0; bool hidif = false, boot = false;
    struct { int iface, rlen; bool boot; } ifs[4] = {0};
    for (int o = 0; o + 2 <= tot && cf[o]; o += cf[o]) {
        u8 *p = cf + o; if (p[1] == 4) { iface = p[2]; hidif = p[5] == 3 && !p[3]; boot = p[6] == 1; rlen = 0; if (p[5] == 9) d->hub = true; } if (p[1] == 0x21 && hidif) rlen = p[7] | p[8] << 8;
        if (p[1] == 5 && (p[2] & 0x80) && (p[3] & 3) == 3 && (hidif || cls == 9) && d->nep < 4) {
            int k = d->nep++, dci = (p[2] & 15) * 2 + 1, m = (p[4] | p[5] << 8) & 0x7ff, iv = p[6]; if (speed < 3) { int b = 0; while ((2 << b) <= iv) b++; iv = b + 3; } else iv = MAX(iv - 1, 0); ring_init(&d->ep[k].r); d->ep[k].buf = page_alloc_dma32(0); d->ep[k].len = MIN(m, 1024); d->ep[k].dci = dci; d->ep[k].boothub = !hidif; ifs[k].iface = iface; ifs[k].rlen = rlen; ifs[k].boot = boot;
            u32 *q = ctx(x, d->in, dci + 1); q[0] = iv << 16; q[1] = 3 << 1 | 7 << 3 | m << 16; q[2] = V2P(d->ep[k].r.t) | 1; q[4] = m | m << 16; ctx(x, d->in, 0)[1] |= 1 << dci; maxdci = MAX(maxdci, dci);
        }
    }
    kfree(cf); if (!d->nep) { kprintf("usb: %04x:%04x on port %d (no driver)\n", vid, pid, port); return d; }
    if (d->hub) { control(x, d, 0xa0, 6, speed >= 4 ? 0x2a00 : 0x2900, 0, 8); d->nports = MIN(x->ctl[2], 15); }
    s[0] = d->route | speed << 20 | (u32)maxdci << 27 | (d->hub ? 1 << 26 : 0); if (d->hub) s[1] |= (u32)d->nports << 24;
    if ((cc = command(x, V2P(d->in), 12 << 10 | (u32)slot << 24)) != 1 || control(x, d, 0, 9, cv, 0, 0) < 0) { kprintf("usb: %04x:%04x: configure failed (%d)\n", vid, pid, cc); return d; }
    kprintf("usb: %04x:%04x on port %d%s\n", vid, pid, port, d->hub ? " hub" : " input");
    if (d->hub) { if (speed >= 4) control(x, d, 0x20, 12, d->depth, 0, 0); for (int i = 1; i <= d->nports; i++) control(x, d, 0x23, 3, 8, i, 0); sleep_ns(100000000); x->change = true; }
    for (int k = 0; k < d->nep; k++) { if (!d->ep[k].boothub) { control(x, d, 0x21, 10, 0, ifs[k].iface, 0); if (ifs[k].boot) control(x, d, 0x21, 11, 1, ifs[k].iface, 0); int l = MIN(ifs[k].rlen, 2048); if (!l || control(x, d, 0x81, 6, 0x2200, ifs[k].iface, l) < 0) { l = 0; } d->ep[k].h = hid_parse(x->ctl, l); } push(&d->ep[k].r, V2P(d->ep[k].buf), d->ep[k].len, 1 << 10 | 1 << 5 | 4); x->db[slot] = d->ep[k].dci; }
    return d;
}
static void hub_scan(struct xhci *x, struct dev *d) {
    for (int i = 1; i <= d->nports; i++) {
        if (control(x, d, 0xa3, 0, 0, i, 4) < 0) continue; u32 st = *(u32 *)x->ctl; if (st >> 16 & 1) control(x, d, 0x23, 1, 16, i, 0);
        if (!(st & 1)) { if (d->kids[i - 1]) { drop(x, d->kids[i - 1]); d->kids[i - 1] = 0; } continue; } if (d->kids[i - 1]) { hub_scan(x, d->kids[i - 1]); continue; }
        control(x, d, 0x23, 3, 4, i, 0); for (int k = 0; k < 20; k++) { sleep_ns(20000000); if (control(x, d, 0xa3, 0, 0, i, 4) >= 0 && (st = *(u32 *)x->ctl) >> 20 & 1) break; } control(x, d, 0x23, 1, 20, i, 0); if (!(st & 2)) continue; sleep_ns(20000000); d->kids[i - 1] = attach(x, d, i, d->speed >= 4 ? d->speed : st >> 9 & 1 ? 2 : st >> 10 & 1 ? 3 : 1);
    }
}
static void scan(struct xhci *x) {
    for (int i = 0; i < x->ports && i < 64; i++) {
        volatile u32 *p = R(x->op, 0x400 + i * 16); u32 v = *p, keep = v & 0x0e00c200; if (v & 0xfe0000) *p = keep | (v & 0xfe0000);
        if (!(v & 1)) { if (x->root[i]) { drop(x, x->root[i]); x->root[i] = 0; } continue; }
        if (x->root[i]) { if (x->root[i]->hub) hub_scan(x, x->root[i]); continue; }
        if (!(v & 2)) { *p = keep | 1 << 4; for (int k = 0; k < 50 && !(*p & 1 << 21); k++) sleep_ns(4000000); v = *p; *p = (v & 0x0e00c200) | (v & 0xfe0000); if (!(v & 2)) continue; }
        sleep_ns(20000000); x->root[i] = attach(x, 0, i + 1, *p >> 10 & 15);
    }
}
static void worker(void *a) {
    struct xhci *x = a; sleep_ns(100000000); x->change = true;
    for (;;) { poll_events(x); if (x->change) { x->change = false; scan(x); continue; } u64 f = irq_save(); u32 p = x->pend; struct trb *t = &x->ev.t[x->ev.i]; if ((t->c & 1) != x->ev.cyc && p == x->pend) wait_on(0, x->irq ? 0 : now_ns() + 4000000); irq_restore(f); }
}
static struct xhci *all[8]; static int nall;
static void halt(struct xhci *x) { *R(x->op, 0) &= ~1u; for (int i = 0; i < 100 && !(*R(x->op, 4) & 1); i++) udelay(1000); }
void usb_stop(void) { for (int i = 0; i < nall; i++) halt(all[i]); }     // no mouse or keyboard may write to memory that is about to belong to another kernel
static void start(struct pci *p) {
    pci_w16(p, 4, (pci_r16(p, 4) | 2) & ~4); struct xhci *x = kzalloc(sizeof *x); x->cap = pci_map(p, 0); if (!x->cap) return; u32 h1 = *R(x->cap, 4), h2 = *R(x->cap, 8), h3 = *R(x->cap, 16); x->op = x->cap + (*x->cap); x->rt = x->cap + (*R(x->cap, 24) & ~31u); x->db = R(x->cap, *R(x->cap, 20) & ~3u); x->ports = h1 >> 24; x->slots = h1 & 255; x->csz = h3 & 4 ? 64 : 32;
    for (u32 o = (h3 >> 16) * 4, n = 0; o && n < 32; n++) { u32 v = *R(x->cap, o); if ((v & 255) == 1) { *R(x->cap, o) = v | 1 << 24; for (int i = 0; i < 1000 && *R(x->cap, o) & 1 << 16; i++) udelay(1000); *R(x->cap, o + 4) = (*R(x->cap, o + 4) & 0x1f1fee) | 0xe0000000; } if (!(v >> 8 & 255)) break; o += (v >> 8 & 255) * 4; }   // take over from the firmware
    halt(x); *R(x->op, 0) = 2; for (int i = 0; i < 1000 && (*R(x->op, 0) & 2 || *R(x->op, 4) & 1 << 11); i++) udelay(1000);
    if (*R(x->op, 4) & 1 << 11) { kprintf("usb: controller did not reset\n"); return; } pci_enable(p); if (nall < 8) all[nall++] = x;      // it may reach memory only now: until the reset it still knows the addresses of whoever used it before
    x->dcbaa = page_alloc_dma32(0); int sp = (h2 >> 27 & 31) | (h2 >> 21 & 31) << 5; if (sp) { u64 *a = page_alloc_dma32(0); for (int i = 0; i < sp && i < 512; i++) a[i] = V2P(page_alloc_dma32(0)); x->dcbaa[0] = V2P(a); }
    ring_init(&x->cmd); x->ev.t = page_alloc_dma32(0); x->ev.cyc = 1; u64 *erst = page_alloc_dma32(0); erst[0] = V2P(x->ev.t); erst[1] = RN; x->ctl = page_alloc_dma32(0);
    *R(x->op, 0x38) = x->slots; *(volatile u64 *)(x->op + 0x30) = V2P(x->dcbaa); *(volatile u64 *)(x->op + 0x18) = V2P(x->cmd.t) | 1; *R(x->rt, 0x28) = 1; *(volatile u64 *)(x->rt + 0x38) = V2P(x->ev.t); *(volatile u64 *)(x->rt + 0x30) = V2P(erst); *R(x->rt, 0x24) = 500;
    x->th = thread_new("xhci", worker, x); x->irq = pci_irq(p, irq, x, true); *R(x->rt, 0x20) = 2; *R(x->op, 0) = 1 | (x->irq ? 4 : 0); for (int i = 0; i < 100 && *R(x->op, 4) & 1; i++) udelay(1000);
    kprintf("usb: xHCI %04x:%04x, %d ports%s\n", p->vendor, p->device, x->ports, x->irq ? "" : ", polled"); thread_ready(x->th);
}
void hid_init(void);
void usb_init(void) { hid_init(); for (int i = 0; i < npci; i++) if (pcis[i].cls == 12 && pcis[i].sub == 3 && pcis[i].prog == 0x30) start(&pcis[i]); }
