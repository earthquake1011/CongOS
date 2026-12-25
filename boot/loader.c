// CongOS UEFI loader. The kernel ELF and the initrd are embedded in this one file, so a
// single .efi can be signed for Secure Boot and chainloaded from any boot manager.
#include "efi.h"
#include "bootinfo.h"
extern u8 kernel_start[], kernel_end[], initrd_start[], initrd_end[];
typedef struct { u8 id[16]; u16 type, mach; u32 ver; u64 entry, phoff, shoff; u32 flags; u16 ehsz, phsz, phnum; } ehdr;
typedef struct { u32 type, flags; u64 off, va, pa, filesz, memsz, align; } phdr;
// Read by shim, which starts nothing without it when Secure Boot is on: name and security generation of this program.
__attribute__((section(".sbat"), used)) const char sbat[] = "sbat,1,SBAT Version,sbat,1,https://github.com/rhboot/shim/blob/main/SBAT.md\ncongos,1,CongOS,congos,1,https://github.com/earthquake1011/CongOS\n";
__attribute__((used)) int filled = 1;       // shim refuses a data section without contents, which is what the two variables below would make
static efi_system *st;
static efi_boot *bs;
void *memset(void *d, int c, u64 n) { u8 *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, u64 n) { __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n)::"memory"); return d; }
static _Noreturn void die(const u16 *m) {
    st->out->puts(st->out, u"CongOS loader: "); st->out->puts(st->out, m); st->out->puts(st->out, u"\r\n");
    bs->stall(10000000);
    for (;;) __asm__("hlt");
}
static u64 pages(u64 n) {
    u64 a = 0;
    if (bs->alloc_pages(0, 2, n, &a)) die(u"out of memory");
    memset((void *)a, 0, n * 4096);
    return a;
}
static u64 *next(u64 *t, u32 i) { if (!(t[i] & 1)) t[i] = pages(1) | 3; return (u64 *)(t[i] & ~0xfffull); }
static void map2m(u64 *pml4, u64 va, u64 pa) {
    u64 *pd = next(next(pml4, va >> 39 & 511), va >> 30 & 511);
    pd[va >> 21 & 511] = pa | 0x83;
}
static int guideq(efi_guid *a, efi_guid *b) { u64 *x = (u64 *)a, *y = (u64 *)b; return x[0] == y[0] && x[1] == y[1]; }

efi_status efi_main(efi_handle img, efi_system *sys) {
    st = sys; bs = sys->bs;
    bs->set_watchdog(0, 0, 0, 0);
    struct bootinfo *bi = (void *)pages(1);
    bi->magic = BOOT_MAGIC;

    efi_guid gop_id = {0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
    efi_gop *gop = 0;
    if (!bs->locate_protocol(&gop_id, 0, (void **)&gop) && gop && gop->mode->info->fmt < 2) {
        efi_gop_info *i = gop->mode->info;
        bi->fb_phys = gop->mode->fb; bi->fb_size = gop->mode->fb_size;
        bi->fb_w = i->w; bi->fb_h = i->h; bi->fb_pitch = i->ppsl; bi->fb_bgr = i->fmt == 1;
    }
    efi_guid acpi2 = {0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81}};
    for (u64 i = 0; i < st->nconf; i++) if (guideq(&st->conf[i].guid, &acpi2)) bi->rsdp = (u64)st->conf[i].table;
    bi->initrd = (u64)initrd_start; bi->initrd_size = initrd_end - initrd_start;

    ehdr *eh = (void *)kernel_start; phdr *ph = (void *)(kernel_start + eh->phoff);
    u64 top = 0;
    for (int i = 0; i < eh->phnum; i++) if (ph[i].type == 1 && ph[i].va + ph[i].memsz - KERNEL_VMA > top) top = ph[i].va + ph[i].memsz - KERNEL_VMA;
    top = (top + 0x1fffff) & ~0x1fffffull;
    u64 kp = (pages(top / 4096 + 512) + 0x1fffff) & ~0x1fffffull;
    for (int i = 0; i < eh->phnum; i++) if (ph[i].type == 1) memcpy((void *)(kp + ph[i].va - KERNEL_VMA), kernel_start + ph[i].off, ph[i].filesz);
    bi->kphys = kp; bi->ksize = top;

    // Size the direct map: all RAM, at least 4 GiB so that low MMIO is reachable.
    u64 cap = 64 * 4096, size = cap, key, desc; u32 ver;
    u64 mm = pages(64);
    if (bs->get_memory_map(&size, (void *)mm, &key, &desc, &ver)) die(u"memory map");
    u64 ram = 0x100000000ull;
    for (u64 o = 0; o < size; o += desc) {
        efi_memdesc *d = (void *)(mm + o); u64 e = d->phys + d->pages * 4096;
        if (d->type != 11 && d->type != 12 && d->type != 0 && e > ram) ram = e;
    }
    ram = (ram + 0x3fffffff) & ~0x3fffffffull;
    bi->map_top = ram;
    u64 *pml4 = (void *)pages(1);
    for (u64 a = 0; a < ram; a += 0x200000) map2m(pml4, DIRECT_MAP + a, a);
    pml4[0] = pml4[256];                       // temporary identity map; the kernel drops it
    for (u64 a = 0; a < top; a += 0x200000) map2m(pml4, KERNEL_VMA + a, kp + a);

    for (int tries = 0;; tries++) {
        size = cap;
        if (bs->get_memory_map(&size, (void *)mm, &key, &desc, &ver)) die(u"memory map");
        if (!bs->exit_boot_services(img, key)) break;
        if (tries > 4) die(u"ExitBootServices");
    }
    bi->mmap = mm; bi->mmap_size = size; bi->mmap_desc = desc;
    __asm__ volatile("cli; mov %0, %%cr3; mov %1, %%rdi; jmp *%2" :: "r"(pml4), "r"((u64)bi + DIRECT_MAP), "a"(eh->entry) : "rdi");
    __builtin_unreachable();
}
