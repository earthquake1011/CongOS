// virtio 1.x network device: the fast path in virtual machines and in the Docker image.
#include "pci.h"
#include "net.h"
#define N 256u
struct vd { u64 a; u32 len; u16 fl, next; }; struct vq { struct vd *d; volatile u16 *av; volatile u16 *us; u16 last, idx; volatile u16 *notify; u8 *buf[N]; };
struct vn { struct netif n; volatile u8 *com, *dev, *ntf; u32 mult; struct vq rx, tx; struct thread *th; volatile bool ev; };
volatile u8 *virtio_cap(struct pci *p, int type, u32 *mult) { for (int o = pci_r32(p, 0x34) & 0xfc, i = 0; o && i < 48; i++) { u32 v = pci_r32(p, o); if ((v & 255) == 9 && v >> 24 == (u32)type) { int b = pci_r32(p, o + 4) & 255; u32 off = pci_r32(p, o + 8), len = pci_r32(p, o + 12); if (mult) *mult = pci_r32(p, o + 16); return mmio_map(pci_bar(p, b, 0) + off, len, false); } o = v >> 8 & 0xfc; } return 0; }
static void queue(struct vn *v, struct vq *q, int i, bool rx) {
    *(volatile u16 *)(v->com + 22) = i; *(volatile u16 *)(v->com + 24) = N; q->d = page_alloc_dma32(0); u8 *a = page_alloc_dma32(0), *u = page_alloc_dma32(0); q->av = (void *)a; q->us = (void *)u;
    for (u32 k = 0; k < N; k++) { if (!(k & 1)) q->buf[k] = page_alloc_dma32(0); else q->buf[k] = q->buf[k - 1] + 2048; q->d[k].a = V2P(q->buf[k]); q->d[k].len = 2048; q->d[k].fl = rx ? 2 : 0; if (rx) q->av[2 + k] = k; } if (rx) { q->av[1] = N; q->idx = N; } else q->av[0] = 1;      // no transmit interrupts
    *(volatile u64 *)(v->com + 32) = V2P(q->d); *(volatile u64 *)(v->com + 40) = V2P(a); *(volatile u64 *)(v->com + 48) = V2P(u); *(volatile u16 *)(v->com + 26) = rx ? 0 : 0xffff; q->notify = (void *)(v->ntf + *(volatile u16 *)(v->com + 30) * v->mult); *(volatile u16 *)(v->com + 28) = 1;
}
static void send(struct netif *n, const void *f, u32 len) { struct vn *v = n->priv; struct vq *q = &v->tx; if (len > 2036 || (u16)(q->idx - q->us[1]) >= N) return; u32 i = q->idx % N; memset(q->buf[i], 0, 12); memcpy(q->buf[i] + 12, f, len); q->d[i].len = len + 12; q->av[2 + i] = i; __atomic_store_n(&q->av[1], ++q->idx, __ATOMIC_RELEASE); __atomic_thread_fence(__ATOMIC_SEQ_CST); if (!(q->us[0] & 1)) *q->notify = 1; }
static void irq(void *a) { struct vn *v = a; v->ev = true; thread_wake(v->th); }
static void worker(void *a) {
    struct vn *v = a; struct vq *q = &v->rx; net_link(&v->n, true);
    for (;;) {
        q->av[0] = 1; v->ev = false; bool any = false;               // no interrupts while draining
        for (;;) { u16 u = __atomic_load_n(&q->us[1], __ATOMIC_ACQUIRE); if (u == q->last) break; for (int k = 0; u != q->last && k < 64; k++) { volatile u32 *e = (volatile u32 *)(q->us + 2) + (q->last % N) * 2; u32 i = e[0], len = e[1]; if (i < N && len > 12) net_rx(&v->n, q->buf[i] + 12, len - 12); q->av[2 + q->idx % N] = i; q->idx++; q->last++; any = true; } __atomic_store_n(&q->av[1], q->idx, __ATOMIC_RELEASE); }
        if (any) { __atomic_thread_fence(__ATOMIC_SEQ_CST); if (!(q->us[0] & 1)) *q->notify = 0; }
        q->av[0] = 0; __atomic_thread_fence(__ATOMIC_SEQ_CST); u64 f = irq_save(); if (!v->ev && q->us[1] == q->last) wait_on(0, 0); irq_restore(f);
    }
}
static void start(struct pci *p) {
    pci_enable(p); struct vn *v = kzalloc(sizeof *v); v->com = virtio_cap(p, 1, 0); v->ntf = virtio_cap(p, 2, &v->mult); v->dev = virtio_cap(p, 4, 0); if (!v->com || !v->ntf || !v->dev) return;
    volatile u8 *c = v->com; c[20] = 0; while (c[20]) udelay(10); c[20] = 1; c[20] = 3; *(volatile u32 *)(c + 8) = 0; *(volatile u32 *)(c + 12) = 1 << 5; *(volatile u32 *)(c + 8) = 1; *(volatile u32 *)(c + 12) = 1; c[20] = 11; if (!(c[20] & 8)) { kprintf("virtio-net: features refused\n"); return; }
    for (int i = 0; i < 6; i++) v->n.mac[i] = v->dev[i]; strlcpy(v->n.name, "eth0", 8); v->n.send = send; v->n.priv = v; v->th = thread_new("eth0", worker, v); if (!pci_irq(p, irq, v, true)) { kprintf("virtio-net: no MSI-X\n"); return; }
    queue(v, &v->rx, 0, true); queue(v, &v->tx, 1, false); c[20] = 15; *v->rx.notify = 0; net_register(&v->n); thread_ready(v->th); kprintf("eth0: virtio\n");
}
void virtio_init(void) { for (int i = 0; i < npci; i++) if (pcis[i].vendor == 0x1af4 && (pcis[i].device == 0x1041 || pcis[i].device == 0x1000)) start(&pcis[i]); }
