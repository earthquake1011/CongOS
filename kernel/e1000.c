// Intel PRO/1000 family (82540EM, 82545EM, 82574L): legacy descriptors, 256 receive and 256 transmit buffers.
#include "pci.h"
#include "net.h"
#define N 256u
struct rd { u64 a; u16 len, csum; u8 st, err; u16 sp; }; struct td { u64 a; u16 len; u8 cso, cmd, st, css; u16 sp; };
struct nic { struct netif n; volatile u32 *r; struct rd *rx; struct td *tx; u8 *rb[N], *tb[N]; u32 ri, ti; struct thread *th; volatile bool ev; };
static void send(struct netif *n, const void *f, u32 len) { struct nic *c = n->priv; struct td *t = &c->tx[c->ti]; if (len > 2048 || !(t->st & 1)) return; memcpy(c->tb[c->ti], f, len); t->len = MAX(len, 60); if (len < 60) memset(c->tb[c->ti] + len, 0, 60 - len); t->st = 0; __atomic_store_n(&t->cmd, 0x0b, __ATOMIC_RELEASE); c->ti = (c->ti + 1) % N; c->r[0x3818 / 4] = c->ti; }
static void irq(void *a) { struct nic *c = a; (void)c->r[0xc0 / 4]; c->r[0xd8 / 4] = ~0u; c->ev = true; thread_wake(c->th); }
static void worker(void *a) {
    struct nic *c = a; for (;;) { c->ev = false; net_link(&c->n, c->r[2] >> 1 & 1); int k = 0; while (__atomic_load_n(&c->rx[c->ri].st, __ATOMIC_ACQUIRE) & 1) { struct rd *d = &c->rx[c->ri]; if (d->st & 2 && !d->err && d->len > 4) net_rx(&c->n, c->rb[c->ri], d->len); d->st = 0; u32 o = c->ri; c->ri = (c->ri + 1) % N; if (++k % 32 == 0 || !(c->rx[c->ri].st & 1)) c->r[0x2818 / 4] = o; } c->r[0xd0 / 4] = 0x9d; u64 f = irq_save(); if (!c->ev && !(c->rx[c->ri].st & 1)) wait_on(0, now_ns() + 2000000); irq_restore(f); }
}
static bool start(struct pci *p) {
    pci_enable(p); struct nic *c = kzalloc(sizeof *c); c->r = pci_map(p, 0); if (!c->r) return false; volatile u32 *r = c->r; r[0xd8 / 4] = ~0u; r[0] |= 1 << 26; udelay(10000); r[0xd8 / 4] = ~0u; (void)r[0xc0 / 4]; r[0] = (r[0] | 1 << 6 | 1 << 5) & ~(1u << 31 | 1 << 3); 
    u32 lo = r[0x5400 / 4], hi = r[0x5404 / 4]; memcpy(c->n.mac, &lo, 4); memcpy(c->n.mac + 4, &hi, 2); for (int i = 0; i < 128; i++) r[0x5200 / 4 + i] = 0;
    c->rx = page_alloc_dma32(0); c->tx = page_alloc_dma32(0); for (u32 i = 0; i < N; i += 2) { u8 *a = page_alloc_dma32(0), *b = page_alloc_dma32(0); c->rb[i] = a; c->rb[i + 1] = a + 2048; c->tb[i] = b; c->tb[i + 1] = b + 2048; } for (u32 i = 0; i < N; i++) { c->rx[i].a = V2P(c->rb[i]); c->tx[i].a = V2P(c->tb[i]); c->tx[i].st = 1; }
    r[0x2800 / 4] = V2P(c->rx); r[0x2804 / 4] = 0; r[0x2808 / 4] = N * 16; r[0x2810 / 4] = 0; r[0x2818 / 4] = N - 1; r[0x3800 / 4] = V2P(c->tx); r[0x3804 / 4] = 0; r[0x3808 / 4] = N * 16; r[0x3810 / 4] = r[0x3818 / 4] = 0; r[0x410 / 4] = 0x602006; r[0x400 / 4] = 0x4010a; r[0x100 / 4] = 1 << 1 | 1 << 15 | 1 << 26;
    strlcpy(c->n.name, "eth0", 8); c->n.send = send; c->n.priv = c; net_register(&c->n); c->th = thread_new("eth0", worker, c); pci_irq(p, irq, c, false);              // interrupts only shorten the 2 ms polling interval
    r[0xc4 / 4] = 0; r[0xe0 / 4] = ~0u; r[0x18 / 4] |= 1 << 27;   // reading ICR clears and masks; the worker unmasks once the ring is empty
    thread_ready(c->th); kprintf("eth0: Intel %04x\n", p->device); return true;
}
void e1000_init(void) { for (int i = 0; i < npci; i++) if (pcis[i].vendor == 0x8086 && (pcis[i].device == 0x100e || pcis[i].device == 0x100f || pcis[i].device == 0x10d3) && start(&pcis[i])) return; }
