// Starts another CongOS kernel from this one, without the firmware: the way an improved system is tried. The kernel in the signed boot file
// always starts first and hands over; if the new one does not prove itself, init stops choosing it (see user/bin/init.c).
#include "pci.h"
#include "../boot/bootinfo.h"
enum { SPAN = 11 };                                                  // room for a kernel: 8 MiB in one piece
static struct bootinfo *boot; int generation;                         // 0: started by the loader, 1: by another kernel
void handover_init(struct bootinfo *b) { boot = b; generation = b->gen; }
struct area { u32 type, pad; u64 phys, virt, pages, attr; };
static u64 slurp(struct file *f, int *order) {                        // the whole file in one piece; its physical address, 0 when it does not fit
    u64 n = f->node ? f->node->size : 0; if (!n || (f->node->mode & S_MT) != S_REG || n > PAGE << 13) return 0; int o = 0; while (PAGE << o < n) o++; u8 *p = page_zalloc(o); if (!p) return 0;
    for (u64 at = 0; at < n;) { s64 r = node_read(f->node, p + at, MIN(n - at, 65536), at); if (r <= 0) { page_free(p, o); return 0; } at += r; breathe(); } *order = o; return V2P(p);
}
static bool keep(u64 map, u64 *size, u64 cap, u64 desc, u64 from, u64 n) {     // takes n pages out of the free memory the next kernel sees; they may lie in several neighbouring entries
    u64 to = from + n * PAGE; for (u64 at = 0, end = *size; at < end; at += desc) { struct area *a = P2V(map + at); u64 lo = a->phys, hi = lo + a->pages * PAGE; if ((a->type != 7 && a->type != 3 && a->type != 4) || hi <= from || lo >= to) continue;
        a->pages = from > lo ? (from - lo) / PAGE : 0; if (hi > to) { if (*size + desc > cap) return false; struct area *r = P2V(map + *size); memset(r, 0, desc); *r = *a; r->phys = to; r->pages = (hi - to) / PAGE; *size += desc; } }
    return true;
}
struct __attribute__((packed)) elf { u8 id[16]; u16 type, mach; u32 ver; u64 entry, phoff, shoff; u32 flags; u16 ehsz, phsz, phnum; }; struct seg { u32 type, flags; u64 off, va, pa, filesz, memsz, align; };
s64 sys_handover(int kfd, int ifd) {                                 // returns only when something is wrong with the files
    struct file *kf = fd_get(kfd), *rf = fd_get(ifd); if (!kf || !rf) return -EBADF; if (!kf->node || !rf->node) return -EINVAL; int ko = 0, ro = 0; u64 rn = rf->node->size, kn = kf->node->size, ki = slurp(kf, &ko), rd = slurp(rf, &ro); s64 e = -ENOMEM; u8 *img = 0, *work = 0; if (!ki || !rd) goto out;
    struct elf *h = P2V(ki); e = -ENOEXEC; if (kn < sizeof *h || memcmp(h->id, "\177ELF\2\1", 6) || h->mach != 62 || h->phsz != sizeof(struct seg) || h->phoff > kn || h->phnum > 32 || h->phoff + h->phnum * sizeof(struct seg) > kn) goto out;
    struct seg *s = (void *)((u8 *)h + h->phoff); u64 span = PAGE << SPAN; bool entry = false; for (int i = 0; i < h->phnum; i++) if (s[i].type == 1) { if (s[i].va < KERNEL_VMA || s[i].filesz > s[i].memsz || s[i].off > kn || s[i].filesz > kn - s[i].off || s[i].memsz > span || s[i].va - KERNEL_VMA > span - s[i].memsz) goto out; if (h->entry >= s[i].va && h->entry < s[i].va + s[i].filesz) entry = true; } if (!entry) goto out;
    e = -ENOMEM; img = page_zalloc(SPAN); work = page_zalloc(5); if (!img || !work || V2P(img) & 0x1fffff) goto out;             // work: boot information, page tables, the jump, and from page 8 on the memory map
    for (int i = 0; i < h->phnum; i++) if (s[i].type == 1) memcpy(img + s[i].va - KERNEL_VMA, (u8 *)h + s[i].off, s[i].filesz);
    struct bootinfo *b = (void *)work; *b = *boot; u64 cap = 24 * PAGE, map = V2P(work) + 8 * PAGE; if (b->mmap_size > cap / 2) goto out; memcpy(P2V(map), P2V(boot->mmap), boot->mmap_size); u64 used = b->mmap_size; b->mmap = map; b->initrd = rd; b->initrd_size = rn; b->kphys = V2P(img); b->ksize = span; b->gen = 1;
    if (!keep(map, &used, cap, b->mmap_desc, V2P(img), 1ull << SPAN) || !keep(map, &used, cap, b->mmap_desc, V2P(work), 32) || !keep(map, &used, cap, b->mmap_desc, rd, 1ull << ro)) goto out; b->mmap_size = used;
    u64 *top = (u64 *)(work + PAGE), *mid = (u64 *)(work + 2 * PAGE), *low = (u64 *)(work + 3 * PAGE); top[256] = top[0] = ((u64 *)P2V(kernel_cr3))[256]; top[KERNEL_VMA >> 39 & 511] = V2P(mid) | 3; mid[KERNEL_VMA >> 30 & 511] = V2P(low) | 3; for (u64 a = 0; a < span; a += 0x200000) low[a >> 21] = (V2P(img) + a) | 0x83;
    static const u8 jump[] = { 0x0f, 0x22, 0xd9, 0xff, 0xe0 }; memcpy(work + 4 * PAGE, jump, sizeof jump);                               // mov %rcx, %cr3; jmp *%rax: runs from the direct map, which both kernels share
    cur->pin = 0; while (this_cpu()->id) sleep_ns(1000000); swirl_again(); void devices_stop(void); devices_stop(); kprintf("handover: %lu KiB kernel, %lu KiB system\n", kn >> 10, rn >> 10);
    __asm__ volatile("cli"); for (int i = 0; i < npci; i++) if (pcis[i].cls != 6) pci_w16(&pcis[i], 4, (pci_r16(&pcis[i], 4) & ~4) | 0x400);      // no device may write to memory or interrupt from here on
    for (u32 i = 1; i < ncpu; i++) if (cpus[i].online) lapic_ipi(cpus[i].lapic, 0x4500); udelay(20000); u32 id[4]; cpuid(1, 0, id); if (id[2] >> 24 & 1) wrmsr(0x6e0, 0); kprintf("handover: devices and processors stopped, jumping to %lx\n", h->entry);             // the other processors wait to be started again; the deadline timer is missing on some (AMD Zen 2), where touching it is a fault
    __asm__ volatile("jmp *%%rdx" :: "d"(work + 4 * PAGE), "a"(h->entry), "c"(V2P(top)), "D"(b)); __builtin_unreachable();
out: if (ki) page_free(P2V(ki), ko); if (rd) page_free(P2V(rd), ro); if (img) page_free(img, SPAN); if (work) page_free(work, 5); return e;
}
