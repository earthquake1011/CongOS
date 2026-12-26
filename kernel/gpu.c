// The graphics part (GFX 9) of AMD's Renoir and Lucienne chips. So far only a workbench: /dev/gpulab lets a program of the system's owner try the steps of a driver without a restart for each.
// It exists only in kernels built with GPULAB=1. Registers can be read and written only in the parts listed below. Not among them, on purpose: the screen (the firmware's picture must stay), and
// the processor that sets clocks, voltages and the fan, but for three messages.
#include "pci.h"
bool gpu_busy(void); void gpu_leave(void);
#ifdef GPULAB
static volatile u32 *R; static u64 vram, vramsz, bell, bellsz, owned[256][3]; static int nowned, users; static u64 total;      // owned: address, size, in use
static const struct { u32 from, to; bool write; const char *what; } parts[] = {      // numbers of 32-bit registers; the bases are in Linux's renoir_ip_offset.h
    {0x00d20, 0x00f20, false, "bus, configuration"}, {0x00f20, 0x010a0, true, "host data path"}, {0x010a0, 0x01260, true, "interrupts"}, {0x01260, 0x01600, true, "copy engine"},
    {0x02000, 0x034c0, true, "graphics"}, {0x07e00, 0x08500, true, "video"}, {0x0a000, 0x10000, true, "graphics, second part"}, {0x16040, 0x160c0, true, "security processor, mailbox"}, {0x16240, 0x162c0, false, "power processor, mailbox"}, {0x1a000, 0x1b000, true, "memory"}};
static bool may(u64 r, bool write) { for (u32 i = 0; i < NELEM(parts); i++) if (r >= parts[i].from && r < parts[i].to) return !write || parts[i].write; return false; }
// Of the power processor only its mailbox can be written, and only what kernel/gpu_video.h sends there: which version it is, power for the video part on and off, with nothing added.
static bool may_send(u64 r, u32 v) { return r == 0x16282 ? v == 2 || v == 0xb || v == 0xc : (r == 0x16292 || r == 0x1629a) && !v; }
static int gl_open(struct file *f) { (void)f; if (!has_cap(ns0.user, CAP_SYS_ADMIN)) return -EPERM; if (users || gpu_busy()) return -EBUSY; users++; return 0; }
// Halts every engine and waits until nothing is on its way to memory any more. Also when the program has crashed, and before another kernel starts.
void gpu_stop(void) { gpu_leave(); if (!R || !users) return; R[0x21b6] = 0x15000000; R[0x208d] = 0x50000000; R[0x128a] |= 1; for (int i = 0; i < 100 && R[0x2004] >> 31; i++) udelay(1000); udelay(2000); if (R[0x2004] >> 31) { kprintf("gpulab: still busy, reset\n"); R[0x2008] |= 0x10001; (void)R[0x2008]; udelay(1000); R[0x2008] &= ~0x10001u; (void)R[0x2008]; udelay(1000); } }
static void gl_release(struct file *f) { (void)f; gpu_stop(); for (int i = 0; i < nowned; i++) owned[i][2] = 0; users--; }      // the memory stays ours for good; only the next program that opens this device gets it again
static s64 gl_read(struct file *f, void *b, u64 n, s64 *pos) { (void)f; if (*pos & 3 || n & 3) return -EINVAL; u32 *o = b; for (u64 i = 0; i < n / 4; i++) { u64 r = *pos / 4; if (!may(r, false)) return i ? (s64)(i * 4) : -EACCES; o[i] = R[r]; *pos += 4; } return n; }
static s64 gl_write(struct file *f, const void *b, u64 n, s64 *pos) { (void)f; if (n != 4 || *pos & 3) return -EINVAL; u64 r = *pos / 4; u32 v = *(const u32 *)b; if (!may(r, true) && !may_send(r, v)) return -EACCES; R[r] = v; *pos += 4; return 4; }
// 1: sizes and addresses of the chip's memory window and doorbells; 2: a[0] = order, gives the physical address of that many zeroed pages in a row. They never go back to the system: the chip might still write there.
static s64 gl_ioctl(struct file *f, u32 cmd, u64 arg) {
    (void)f; u64 *a = (void *)arg; if (!user_ok(a, 32, true)) return -EFAULT;
    if (cmd == 1) { a[0] = vram; a[1] = vramsz; a[2] = bell; a[3] = bellsz; return 0; }
    if (cmd == 2) { u64 o = a[0]; for (int i = 0; i < nowned; i++) if (!owned[i][2] && owned[i][1] == PAGE << o) { owned[i][2] = 1; memset(P2V(owned[i][0]), 0, PAGE << o); a[0] = owned[i][0]; return 0; } if (o > 11 || nowned == NELEM(owned) || total + (PAGE << o) > 512ull << 20) return -ENOMEM; void *p = page_zalloc(o); if (!p) return -ENOMEM; owned[nowned][0] = V2P(p); owned[nowned][2] = 1; owned[nowned++][1] = PAGE << o; total += PAGE << o; a[0] = V2P(p); return 0; }
    return -EINVAL; }
// Offsets: the memory window from 0, the doorbells from 1 << 40, memory from ioctl 2 at 1 << 41 plus its address.
static u64 gl_mmap(struct file *f, u64 off, u64 len, u64 *attr) {
    (void)f; if (off + len < off) return 0; if (off + len <= vramsz) { *attr = 1 << 7; return vram + off; }
    if (off >= 1ull << 40 && off < 1ull << 41) { off -= 1ull << 40; if (off + len > bellsz) return 0; *attr = PTE_CD | PTE_WT; return bell + off; }
    if (off >= 1ull << 41) { off -= 1ull << 41; for (int i = 0; i < nowned; i++) if (off >= owned[i][0] && off + len <= owned[i][0] + owned[i][1]) return off; } return 0; }
static const struct fops ops = {.open = gl_open, .release = gl_release, .read = gl_read, .write = gl_write, .ioctl = gl_ioctl, .mmap = gl_mmap};
void gpu_init(void) {
    for (int i = 0; i < npci && !R; i++) { struct pci *p = &pcis[i]; if (p->vendor != 0x1002 || p->cls != 3 || (p->device != 0x1636 && p->device != 0x164c)) continue; u64 a = pci_bar(p, 5, 0); if (!a) continue;
        vram = pci_bar(p, 0, &vramsz); bell = pci_bar(p, 2, &bellsz); R = mmio_map(a, 0x80000, false); pci_enable(p); dev_add("gpulab", &ops, 0)->mode = S_CHR | 0600; kprintf("gpulab: AMD %04x, memory window %lx, %lu MiB, doorbells %lx, %lu KiB\n", p->device, vram, vramsz >> 20, bell, bellsz >> 10); }
}
bool lab_busy(void) { return users; }
#else
void gpu_init(void) {} void gpu_stop(void) { gpu_leave(); } bool lab_busy(void) { return false; }
#endif
