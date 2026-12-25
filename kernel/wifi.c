// MediaTek MT7921 Wi-Fi. Register layout and start sequence follow the mt76 driver:
//   Copyright (C) 2020 MediaTek Inc., SPDX-License-Identifier: BSD-3-Clause-Clear, https://github.com/openwrt/mt76
// So far: take the chip over from its own firmware and read its identity.
#include "pci.h"
static volatile u32 *R;
static u32 rr(u32 a) { return R[a / 4]; }
static void wr(u32 a, u32 v) { R[a / 4] = v; }
static u32 far(u32 addr) { u32 a = 0xfe24c; wr(a, (rr(a) & ~0xffffu) | addr >> 16); (void)rr(a); return rr(0x40000 + (addr & 0xffff)); }   // chip addresses outside the window go through a movable page
static bool own(void) { for (int k = 0; k < 10; k++) { wr(0xe0010, 2); for (int i = 0; i < 50; i++) { udelay(1000); if (!(rr(0xe0010) & 4)) return true; } } return false; }
void wifi_init(void) {
    struct pci *p = 0; for (int i = 0; i < npci && !p; i++) if (pcis[i].vendor == 0x14c3 && (pcis[i].device == 0x7961 || pcis[i].device == 0x0608 || pcis[i].device == 0x7922)) p = &pcis[i]; if (!p) return;
    u64 sz = 0, b = pci_bar(p, 0, &sz); if (!b || sz < 0x100000) { kprintf("wifi: unexpected register window\n"); return; } pci_enable(p); R = mmio_map(b, sz, false);
    bool ok = own(); kprintf("wifi: MediaTek %04x, driver owns the chip: %s, chip id %x, revision %x\n", p->device, ok ? "yes" : "no", far(0x70010200), far(0x70010204));
}
