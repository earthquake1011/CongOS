#include "pci.h"
struct pci pcis[128]; int npci;
static u32 addr(struct pci *p, int o) { return 1u << 31 | p->bus << 16 | p->dev << 11 | p->fn << 8 | (o & 0xfc); }
u32 pci_r32(struct pci *p, int o) { u64 f = irq_save(); outl(0xcf8, addr(p, o)); u32 v = inl(0xcfc); irq_restore(f); return v; }
void pci_w32(struct pci *p, int o, u32 v) { u64 f = irq_save(); outl(0xcf8, addr(p, o)); outl(0xcfc, v); irq_restore(f); }
u64 pci_bar(struct pci *p, int i, u64 *size) {
    int o = 0x10 + i * 4; u32 v = pci_r32(p, o); if (v & 1) return 0; bool w = (v & 6) == 4; u64 a = v & ~15u; if (w) a |= (u64)pci_r32(p, o + 4) << 32;
    if (size) { u16 c = pci_r16(p, 4); pci_w16(p, 4, c & ~3); pci_w32(p, o, ~0u); u64 m = pci_r32(p, o) & ~15u; pci_w32(p, o, v); if (w) { u32 h = a >> 32; pci_w32(p, o + 4, ~0u); m |= (u64)pci_r32(p, o + 4) << 32; pci_w32(p, o + 4, h); } else m |= 0xffffffffull << 32; pci_w16(p, 4, c); *size = m ? ~m + 1 : 0; }
    return a;
}
volatile void *pci_map(struct pci *p, int i) { u64 s, a = pci_bar(p, i, &s); return a && s ? mmio_map(a, s, false) : 0; }
void pci_enable(struct pci *p) { pci_w16(p, 4, (pci_r16(p, 4) | 6) & ~0x400); }
int pci_cap(struct pci *p, int id) { if (!(pci_r16(p, 6) & 16)) return 0; for (int o = pci_r32(p, 0x34) & 0xfc, n = 0; o && n < 48; n++) { u32 v = pci_r32(p, o); if ((v & 255) == (u32)id) return o; o = v >> 8 & 0xfc; } return 0; }
bool pci_irq(struct pci *p, irq_fn fn, void *arg, bool msix) {
    int c = msix ? pci_cap(p, 0x11) : 0, vec; u32 msg = 0xfee00000 | cpus[0].lapic << 12;
    if (c) {
        vec = irq_alloc(fn, arg); u32 t = pci_r32(p, c + 4); u64 b = pci_bar(p, t & 7, 0); if (b) { volatile u32 *e = mmio_map(b + (t & ~7u), 16, false); u16 ctl = pci_r16(p, c + 2); pci_w16(p, c + 2, ctl | 0xc000); e[0] = msg; e[1] = 0; e[2] = vec; e[3] = 0; pci_w16(p, c + 2, (ctl | 0x8000) & ~0x4000); return true; }
    }
    if (!(c = pci_cap(p, 5))) return false;
    vec = irq_alloc(fn, arg); u16 ctl = pci_r16(p, c + 2); pci_w32(p, c + 4, msg); if (ctl & 0x80) { pci_w32(p, c + 8, 0); pci_w16(p, c + 12, vec); } else pci_w16(p, c + 8, vec); pci_w16(p, c + 2, (ctl & ~0x70) | 1); return true;
}
void pci_init(void) {
    for (int b = 0; b < 256; b++) for (int d = 0; d < 32; d++) for (int f = 0; f < 8; f++) {
        struct pci p = {.bus = b, .dev = d, .fn = f}; u32 id = pci_r32(&p, 0); if ((id & 0xffff) == 0xffff) { if (!f) break; continue; }
        p.vendor = id; p.device = id >> 16; u32 c = pci_r32(&p, 8); p.cls = c >> 24; p.sub = c >> 16; p.prog = c >> 8; if (npci < 128) pcis[npci++] = p;
        if (!f && !(pci_r32(&p, 12) >> 16 & 0x80)) break;
    }
    kprintf("pci: %d devices\n", npci);
}
