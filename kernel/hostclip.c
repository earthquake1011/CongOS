// /dev/hostclip: copied text leaves CongOS through a virtio console, for whoever runs the virtual machine (docker/start.sh). One way only: nothing is ever received here.
// One write is one text. On the line: "CLIP", length, sum of the bytes, text. A text that is too long is announced by its length alone.
#include "pci.h"
#define MAXC (128u << 10)
volatile u8 *virtio_cap(struct pci *p, int type, u32 *mult);
struct vd { u64 a; u32 len; u16 fl, next; }; static struct vd *ring; static volatile u16 *av, *us, *bell; static u8 *out; static u16 idx;
static s64 clip_write(struct file *f, const void *b, u64 n, s64 *pos) {
    for (int i = 0; us[1] != idx; i++) { if (i == 100 || sig_pending()) return -EAGAIN; sleep_ns(1000000); }     // the previous text is still on its way
    u32 len = MIN(n, 1u << 30), s = 0, k = len > MAXC ? 0 : len; memcpy(out + 12, b, k); for (u32 i = 0; i < k; i++) s += out[12 + i]; memcpy(out, "CLIP", 4); memcpy(out + 4, &len, 4); memcpy(out + 8, &s, 4);
    ring->len = 12 + k; av[2 + idx % 2] = 0; idx++; __atomic_store_n(&av[1], idx, __ATOMIC_RELEASE); __atomic_thread_fence(__ATOMIC_SEQ_CST); *bell = 1; return n;
}
static const struct fops ops = {.write = clip_write};
static void start(struct pci *p) {
    u32 mult = 0; pci_enable(p); volatile u8 *c = virtio_cap(p, 1, 0), *nt = virtio_cap(p, 2, &mult); if (!c || !nt) return;
    c[20] = 0; while (c[20]) udelay(10); c[20] = 1; c[20] = 3; *(volatile u32 *)(c + 8) = 0; *(volatile u32 *)(c + 12) = 0; *(volatile u32 *)(c + 8) = 1; *(volatile u32 *)(c + 12) = 1; c[20] = 11; if (!(c[20] & 8)) return;
    u8 *m = page_alloc_dma32(0); out = page_alloc_dma32(6); if (!m || !out) return; memset(m, 0, PAGE); ring = (void *)m; av = (void *)(m + 1024); us = (void *)(m + 2048); av[0] = 1; ring->a = V2P(out);   // no interrupts
    *(volatile u16 *)(c + 22) = 1; *(volatile u16 *)(c + 24) = 2; *(volatile u64 *)(c + 32) = V2P(ring); *(volatile u64 *)(c + 40) = V2P(av); *(volatile u64 *)(c + 48) = V2P(us); *(volatile u16 *)(c + 26) = 0xffff; bell = (void *)(nt + *(volatile u16 *)(c + 30) * mult); *(volatile u16 *)(c + 28) = 1; c[20] = 15; dev_add("hostclip", &ops, 0); kprintf("hostclip: ready\n");
}
void hostclip_init(void) { for (int i = 0; i < npci && !out; i++) if (pcis[i].vendor == 0x1af4 && (pcis[i].device == 0x1043 || pcis[i].device == 0x1003)) start(&pcis[i]); }
