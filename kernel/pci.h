#pragma once
#include "os.h"
struct pci { u8 bus, dev, fn; u16 vendor, device; u8 cls, sub, prog; u8 msi, msix; };
extern struct pci pcis[128]; extern int npci;
void pci_init(void); u32 pci_r32(struct pci *, int off); void pci_w32(struct pci *, int off, u32 v);
static inline u16 pci_r16(struct pci *p, int o) { return pci_r32(p, o & ~3) >> (o & 2) * 8; }
static inline void pci_w16(struct pci *p, int o, u16 v) { u32 x = pci_r32(p, o & ~3), s = (o & 2) * 8; pci_w32(p, o & ~3, (x & ~(0xffffu << s)) | (u32)v << s); }
u64 pci_bar(struct pci *, int i, u64 *size); volatile void *pci_map(struct pci *, int i); void pci_enable(struct pci *); int pci_cap(struct pci *, int id);
bool pci_irq(struct pci *, irq_fn, void *, bool msix);              // MSI-X entry 0 if allowed, else MSI; false when the device has neither
// HID
struct hid; struct hid *hid_parse(const u8 *desc, int len); void hid_report(struct hid *, const u8 *data, int len); void hid_free(struct hid *); bool hid_is_touchpad(struct hid *); int hid_input_mode(struct hid *);   // report id of the "input mode" feature, or -1
void input_event(int type, int code, int val);
