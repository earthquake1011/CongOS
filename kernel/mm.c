// Physical page allocator (buddy, split below/above 4 GiB for 32-bit DMA devices),
// size-class heap on top of it, and kernel page tables.
#include "k.h"
#define MAX_ORDER 13
enum { PG_RESERVED = 0, PG_USED = 1, PG_FREE = 2, PG_SLAB = 3 };
struct pg { u32 ref : 26, order : 4, state : 2; };                // 16 bits were too few: one page can be mapped more than 65535 times
struct block { struct block *next, *prev; };
static struct pg *pg; static u64 npages;
static struct block freel[2][MAX_ORDER + 1];
u64 mem_total, mem_free, kernel_cr3, low_page;
static u64 mmio_next = 0xffffc00000000000ull;
#define PFN(p) (V2P(p) >> 12)
#define ZONE(pfn) ((pfn) >= (1ull << 20))

static void push(u64 pfn, int o) {
    struct block *b = P2V(pfn << 12), *h = &freel[ZONE(pfn)][o];
    b->next = h->next; b->prev = h; h->next->prev = b; h->next = b;
    pg[pfn].order = o; pg[pfn].state = PG_FREE;
}
static void unlink(struct block *b) { b->prev->next = b->next; b->next->prev = b->prev; }
static void release(u64 pfn, int o) {
    mem_free += PAGE << o;
    while (o < MAX_ORDER) {
        u64 bud = pfn ^ (1ull << o);
        if (bud >= npages || pg[bud].state != PG_FREE || pg[bud].order != o) break;
        unlink(P2V(bud << 12)); pg[bud].state = PG_USED;
        pfn &= ~(1ull << o); o++;
    }
    push(pfn, o);
}
static void *alloc_zone(int z, int order) {
    int o = order;
    while (o <= MAX_ORDER && freel[z][o].next == &freel[z][o]) o++;
    if (o > MAX_ORDER) return 0;
    struct block *b = freel[z][o].next; unlink(b);
    u64 pfn = PFN(b);
    while (o > order) { o--; push(pfn + (1ull << o), o); }
    pg[pfn] = (struct pg){.ref = 1, .order = order, .state = PG_USED};
    mem_free -= PAGE << order;
    return b;
}
void *page_alloc(int order) {
    u64 f = irq_save(); void *p = alloc_zone(1, order);
    if (!p) p = alloc_zone(0, order);
    irq_restore(f); return p;
}
void *page_alloc_dma32(int order) { u64 f = irq_save(); void *p = alloc_zone(0, order); irq_restore(f); if (p) memset(p, 0, PAGE << order); return p; }
void *page_zalloc(int order) { void *p = page_alloc(order); if (p) memset(p, 0, PAGE << order); return p; }
void page_free(void *p, int order) {
    u64 f = irq_save(), pfn = PFN(p);
    if (pg[pfn].state != PG_USED) panic("page_free: bad page %p state %d", p, pg[pfn].state);
    release(pfn, order); irq_restore(f);
}
void page_ref(u64 pa) { u64 n = pa >> 12; if (n < npages && pg[n].state == PG_USED) pg[n].ref++; }
void page_unref(u64 pa) {
    u64 n = pa >> 12;
    if (n >= npages || pg[n].state != PG_USED) return;    // device memory or reserved
    u64 f = irq_save();
    if (!--pg[n].ref) release(n, pg[n].order);
    irq_restore(f);
}
void page_pin(u64 pa) { pg[pa >> 12].state = PG_RESERVED; }      // never counted and never freed again
u32 page_refs(u64 pa) { u64 n = pa >> 12; return n < npages && pg[n].state == PG_USED ? pg[n].ref : ~0u; }

static void *slab[8];                                     // 16 .. 2048 bytes
void *kmalloc(size_t n) {
    if (n > 2048) { int o = 0; while ((PAGE << o) < n) o++; return page_alloc(o); }
    int c = 0; while ((16ul << c) < n) c++;
    u64 f = irq_save();
    if (!slab[c]) {
        u8 *p = page_alloc(0);
        if (!p) { irq_restore(f); return 0; }
        pg[PFN(p)].state = PG_SLAB; pg[PFN(p)].order = c;
        for (u32 o = 0; o < PAGE; o += 16u << c) { *(void **)(p + o) = slab[c]; slab[c] = p + o; }
    }
    void *r = slab[c]; slab[c] = *(void **)r;
    irq_restore(f); return r;
}
void *kzalloc(size_t n) { void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }
static size_t ksize(void *p) { struct pg *g = &pg[PFN(p)]; return g->state == PG_SLAB ? 16ul << g->order : PAGE << g->order; }
void kfree(void *p) {
    if (!p) return;
    struct pg *g = &pg[PFN(p)];
    if (g->state != PG_SLAB) { page_free(p, g->order); return; }
    u64 f = irq_save(); *(void **)p = slab[g->order]; slab[g->order] = p; irq_restore(f);
}
void *krealloc(void *p, size_t n) {
    if (!p) return kmalloc(n);
    size_t o = ksize(p); if (n <= o) return p;
    void *q = kmalloc(n); if (q) { memcpy(q, p, o); kfree(p); }
    return q;
}

u64 *pte_get(u64 *t, u64 va, bool create) {
    for (int s = 39; s > 12; s -= 9) {
        u64 *e = &t[va >> s & 511];
        if (!(*e & PTE_P)) {
            if (!create) return 0;
            void *n = page_zalloc(0); if (!n) return 0;
            *e = V2P(n) | PTE_P | PTE_W | PTE_U;
        }
        t = P2V(*e & PTE_ADDR);
    }
    return &t[va >> 12 & 511];
}
void *mmio_map(u64 phys, u64 size, bool wc) {
    u64 off = phys & 0xfff, end = ALIGN_UP(phys + size, PAGE), va = mmio_next;
    phys -= off;
    for (u64 a = phys; a < end; a += PAGE)
        *pte_get(P2V(kernel_cr3), va + a - phys, true) = a | PTE_P | PTE_W | PTE_NX | (wc ? 1 << 7 : PTE_CD | PTE_WT);
    mmio_next += end - phys + PAGE;                       // unmapped guard page between mappings
    return (void *)(va + off);
}
void mm_init(struct bootinfo *bi) {
    for (int z = 0; z < 2; z++) for (int o = 0; o <= MAX_ORDER; o++) freel[z][o].next = freel[z][o].prev = &freel[z][o];
    wrmsr(0xc0000080, rdmsr(0xc0000080) | 1 << 11);       // EFER.NXE
    wrmsr(0x277, 0x0007040100070406ull);                  // PAT entry 4 = write combining
    kernel_cr3 = read_cr3();
    npages = bi->map_top >> 12;
    u64 need = ALIGN_UP(npages * sizeof *pg, PAGE), meta = 0;
#define EACH(d) for (u64 o_ = 0; o_ < bi->mmap_size; o_ += bi->mmap_desc) for (struct { u32 type, pad; u64 phys, virt, pages, attr; } *d = P2V(bi->mmap + o_); d; d = 0) if (d->type == 3 || d->type == 4 || d->type == 7)
    EACH(d) { u64 s = MAX(d->phys, 0x100000ull); if (!meta && d->phys + d->pages * PAGE >= s + need) meta = s; }
    if (!meta) panic("no room for page metadata");
    pg = P2V(meta); memset(pg, 0, need);
    EACH(d) {
        u64 s = MAX(d->phys, 0x100000ull) >> 12, e = (d->phys >> 12) + d->pages;
        mem_total += d->pages * PAGE;
        if (d->type == 7 && !low_page && d->phys + d->pages * PAGE <= 0xa0000 && d->pages > 1) low_page = d->phys ? d->phys : PAGE;
        while (s < e) {
            if (s >= meta >> 12 && s < (meta + need) >> 12) { s = (meta + need) >> 12; continue; }
            u64 lim = s < meta >> 12 ? MIN(e, meta >> 12) : e;
            int o = 0; while (o < MAX_ORDER && !(s & (1ull << o)) && s + (2ull << o) <= lim) o++;
            release(s, o); s += 1ull << o;
        }
    }
    u64 *pml4 = P2V(kernel_cr3);
    pml4[0] = 0;                                          // drop the loader's identity map
    for (int i = 256; i < 512; i++) if (!(pml4[i] & 1) && i == 384) pml4[i] = V2P(page_zalloc(0)) | 3;
    write_cr3(kernel_cr3);
}
