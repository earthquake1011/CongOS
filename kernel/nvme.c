// NVMe: one admin queue, one I/O queue pair with 64 entries, one interrupt.
#include "pci.h"
#include "blk.h"
struct blk *blks; u64 disk_in, disk_out;
void blk_add(struct blk *b) { struct blk **p = &blks; while (*p) p = &(*p)->next; *p = b; }
void part_done(struct bio *, int err);
void bio_done(struct bio *b, int err) { if (b->own) { part_done(b, err); return; } struct biow *w = b->w; if (err) w->err = err; if (!--w->pending && w->t) thread_wake(w->t); }
void bio_submit(struct bio *b, struct biow *w) { b->w = w; w->pending++; if (!b->own) *(b->write ? &disk_out : &disk_in) += (u64)b->n << 12; if (b->block + b->n > b->b->blocks || !b->n || b->n > BIO_MAX) { bio_done(b, EIO); return; } b->b->submit(b->b, b); }
int bio_wait(struct biow *w) { u64 f = irq_save(); w->t = cur; while (w->pending) wait_on(0, 0); w->t = 0; irq_restore(f); return -w->err; }
int blk_rw(struct blk *b, u64 block, u32 n, void *buf, bool write) {
    struct bio *q = kzalloc(sizeof *q); struct biow w = {0}; int r = 0;
    for (u32 o = 0; o < n && !r; o += BIO_MAX) { *q = (struct bio){.b = b, .block = block + o, .n = MIN(n - o, BIO_MAX), .write = write}; for (u32 i = 0; i < q->n; i++) q->pa[i] = V2P(buf) + (o + i) * PAGE; w = (struct biow){0}; bio_submit(q, &w); r = bio_wait(&w); }
    kfree(q); return r;
}
#define QD 64u
struct sqe { u32 cdw0, nsid; u64 rsv, mptr, prp1, prp2; u32 c10, c11, c12, c13, c14, c15; }; struct cqe { u32 dw0, rsv; u16 sqhd, sqid, cid, st; };
struct queue { struct sqe *sq; struct cqe *cq; volatile u32 *sdb, *cdb; u32 tail, head; u8 phase; };
struct nvme { struct blk b; volatile u8 *r; struct queue adm, io; struct bio *bios[QD]; u64 *prps[QD]; u64 used; struct waitq room; struct biow *fl[QD]; int shift; u32 maxpg; bool dead; struct range { u64 s, n; } *ok; u32 nok, capok; struct thread *th; };
static struct nvme *all[4]; static int nall;
static void push(struct queue *q, struct sqe *e) { q->sq[q->tail] = *e; q->tail = (q->tail + 1) % QD; __atomic_thread_fence(__ATOMIC_SEQ_CST); *q->sdb = q->tail; }
static bool pop(struct queue *q, struct cqe *o) { volatile struct cqe *c = &q->cq[q->head]; if ((c->st & 1) != q->phase) return false; __atomic_thread_fence(__ATOMIC_ACQUIRE); o->dw0 = c->dw0; o->cid = c->cid; o->st = c->st >> 1; if (++q->head == QD) { q->head = 0; q->phase ^= 1; } return true; }
static int admin(struct nvme *n, struct sqe *e, u32 *res) { e->cdw0 |= 1 << 16; push(&n->adm, e); struct cqe c; u64 end = now_ns() + 5000000000ull; while (!pop(&n->adm, &c)) { if (now_ns() > end) return -1; udelay(5); } *n->adm.cdb = n->adm.head; if (res) *res = c.dw0; return c.st & 0x7ff; }
static void reap(struct nvme *n) {
    struct cqe c; bool any = false;
    while (pop(&n->io, &c)) { any = true; u32 i = c.cid; if (i >= QD || !(n->used >> i & 1)) continue; int e = c.st & 0x7ff ? EIO : 0; if (e) kprintf("nvme: command failed, status %x\n", c.st); struct bio *b = n->bios[i]; struct biow *f = n->fl[i]; n->bios[i] = 0; n->fl[i] = 0; n->used &= ~(1ull << i); if (b) bio_done(b, e); if (f) { if (e) f->err = e; if (!--f->pending && f->t) thread_wake(f->t); } }
    if (any) { *n->io.cdb = n->io.head; wake_all(&n->room); }
}
static void irq(void *a) { reap(a); }
static int slot(struct nvme *n) { while ((n->used | 1ull << 63) == ~0ull) { reap(n); if ((n->used | 1ull << 63) == ~0ull) wait_on(&n->room, now_ns() + 100000000); } int i = __builtin_ctzll(~n->used); n->used |= 1ull << i; return i; }
void nvme_allow(struct blk *b, u64 s, u64 c) {                       // kept sorted, so that every write can be checked quickly however scattered the image is
    struct nvme *n = b->priv; if (n->nok == n->capok) { struct range *r = krealloc(n->ok, (n->capok = n->capok ? n->capok * 2 : 64) * sizeof *r); if (!r) return; n->ok = r; }
    u32 i = n->nok++; while (i && n->ok[i - 1].s > s) { n->ok[i] = n->ok[i - 1]; i--; } n->ok[i] = (struct range){s, c};
}
static bool allowed(struct nvme *n, u64 s, u64 c) { u32 lo = 0, hi = n->nok; while (lo < hi) { u32 m = (lo + hi) / 2; if (n->ok[m].s <= s) lo = m + 1; else hi = m; } return lo && s + c <= n->ok[lo - 1].s + n->ok[lo - 1].n; }
static void submit(struct blk *b, struct bio *q) {
    struct nvme *n = b->priv;
    if (q->write) { if (!allowed(n, q->block, q->n)) { kprintf("nvme: BLOCKED write to %lu+%u, outside the CongOS area\n", q->block, q->n); bio_done(q, EPERM); return; } }
    if (n->dead) { bio_done(q, EIO); return; }
    u64 f = irq_save(); int i = slot(n); struct sqe e = {.cdw0 = (q->write ? 1 : 2) | i << 16, .nsid = 1, .prp1 = q->pa[0]}; u64 lba = q->block << (12 - n->shift);
    if (q->n == 2) e.prp2 = q->pa[1]; else if (q->n > 2) { for (u32 k = 1; k < q->n; k++) n->prps[i][k - 1] = q->pa[k]; e.prp2 = V2P(n->prps[i]); }
    e.c10 = lba; e.c11 = lba >> 32; e.c12 = (q->n << (12 - n->shift)) - 1; n->bios[i] = q; push(&n->io, &e); irq_restore(f);
}
static int flush(struct blk *b) { struct nvme *n = b->priv; if (n->dead) return -EIO; struct biow w = {.pending = 1}; u64 f = irq_save(); int i = slot(n); n->fl[i] = &w; struct sqe e = {.cdw0 = i << 16, .nsid = 1}; push(&n->io, &e); irq_restore(f); return bio_wait(&w); }
static void watch(void *a) {                                        // completes requests even if an interrupt is lost, and gives up on a hung device
    struct nvme *n = a; u32 last = 0; int stuck = 0;
    for (;;) { u64 f = irq_save(); wait_on(0, now_ns() + (n->used ? 20000000 : 500000000)); reap(n); if (n->used && n->io.head == last) { if (++stuck == 750) { kprintf("nvme: device stopped responding\n"); n->dead = true; for (u32 i = 0; i < QD; i++) if (n->used >> i & 1) { if (n->bios[i]) bio_done(n->bios[i], EIO); if (n->fl[i]) { n->fl[i]->err = EIO; if (!--n->fl[i]->pending && n->fl[i]->t) thread_wake(n->fl[i]->t); } } n->used = 0; } } else stuck = 0; last = n->io.head; irq_restore(f); }
}
static void start(struct pci *p) {
    static int num; pci_enable(p); struct nvme *n = kzalloc(sizeof *n); n->r = pci_map(p, 0); if (!n->r) return; volatile u32 *r = (void *)n->r; u64 cap = *(volatile u64 *)n->r; u32 st = 4u << (cap >> 32 & 15), to = (cap >> 24 & 255) * 500; if ((cap >> 48 & 15) != 0 || (cap & 0xffff) + 1 < QD) { kprintf("nvme: unsupported controller\n"); return; }
    if (r[5] & 1) { r[5] &= ~1u; for (u32 i = 0; i < to * 10 && r[7] & 1; i++) udelay(100); }
    struct queue *q[2] = {&n->adm, &n->io}; for (int i = 0; i < 2; i++) { q[i]->sq = page_alloc_dma32(0); q[i]->cq = page_alloc_dma32(0); q[i]->phase = 1; q[i]->sdb = (void *)(n->r + 0x1000 + 2 * i * st); q[i]->cdb = (void *)(n->r + 0x1000 + (2 * i + 1) * st); }
    r[9] = (QD - 1) << 16 | (QD - 1); *(volatile u64 *)(n->r + 0x28) = V2P(n->adm.sq); *(volatile u64 *)(n->r + 0x30) = V2P(n->adm.cq); r[5] = 4 << 20 | 6 << 16 | 1; for (u32 i = 0; i < to * 100 && !(r[7] & 3); i++) udelay(10); if ((r[7] & 3) != 1) { kprintf("nvme: controller did not start\n"); return; }
    u8 *id = page_alloc_dma32(0); struct sqe e = {.cdw0 = 6, .prp1 = V2P(id), .c10 = 1}; if (admin(n, &e, 0)) return; char model[41] = {0}; memcpy(model, id + 24, 40); for (int i = 39; i >= 0 && model[i] == ' '; i--) model[i] = 0; n->maxpg = id[77] ? 1u << MIN(id[77], 6) : BIO_MAX;
    e = (struct sqe){.cdw0 = 6, .nsid = 1, .prp1 = V2P(id)}; if (admin(n, &e, 0)) return; n->shift = id[128 + (id[26] & 15) * 4 + 2]; u64 sz = *(u64 *)id; if (n->shift < 9 || n->shift > 12 || *(u16 *)(id + 128 + (id[26] & 15) * 4)) { kprintf("nvme: unsupported sector format\n"); return; } n->b.blocks = sz >> (12 - n->shift);
    bool ir = pci_irq(p, irq, n, true); e = (struct sqe){.cdw0 = 5, .prp1 = V2P(n->io.cq), .c10 = (QD - 1) << 16 | 1, .c11 = 1 | (ir ? 2 : 0)}; if (admin(n, &e, 0)) return; e = (struct sqe){.cdw0 = 1, .prp1 = V2P(n->io.sq), .c10 = (QD - 1) << 16 | 1, .c11 = 1 << 16 | 1}; if (admin(n, &e, 0)) return;
    for (u32 i = 0; i < QD; i++) n->prps[i] = page_alloc_dma32(0);
    page_free(id, 0); snprintf(n->b.name, sizeof n->b.name, "nvme%d", num++); n->b.submit = submit; n->b.flush = flush; n->b.priv = n; if (n->maxpg < BIO_MAX) { kprintf("nvme: transfer limit %u pages is too small\n", n->maxpg); return; } blk_add(&n->b); if (nall < 4) all[nall++] = n; n->th = thread_new("nvme", watch, n); thread_ready(n->th);
    kprintf("%s: %s, %lu MiB, %u-byte sectors\n", n->b.name, model, n->b.blocks >> 8, 1u << n->shift);
}
void nvme_init(void) { for (int i = 0; i < npci; i++) if (pcis[i].cls == 1 && pcis[i].sub == 8 && pcis[i].prog == 2) start(&pcis[i]); }
// Before the power goes: the drive is told to put its own memory in order and answers when it has. Nothing can be read or written afterwards.
void nvme_stop(void) { for (int i = 0; i < nall; i++) { struct nvme *n = all[i]; volatile u32 *cc = (volatile u32 *)(n->r + 0x14), *st = (volatile u32 *)(n->r + 0x1c); n->dead = true; *cc = (*cc & ~(3u << 14)) | 1u << 14; u64 t = now_ns(); while ((*st >> 2 & 3) != 2 && now_ns() - t < 5000000000ull) sleep_ns(1000000); kprintf("nvme: %s after %lu ms\n", (*st >> 2 & 3) == 2 ? "at rest" : "gave no answer", (now_ns() - t) / 1000000); } }
