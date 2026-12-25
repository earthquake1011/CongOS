// Finds one file inside an ext4 partition and exposes its blocks as a block device. Never writes any ext4 structure.
#include "blk.h"
struct e4 { struct blk *d; u64 base, blocks; u32 per, isz, gdsz, first; u64 gdt; };
struct ext { u64 log, phys, n; }; struct img { struct blk b; struct blk *d; struct ext *x; int nx; };
static u8 *rd(struct e4 *e, u64 b) { u8 *p = b < e->blocks ? page_alloc(0) : 0; if (p && blk_rw(e->d, e->base + b, 1, p, false)) { page_free(p, 0); p = 0; } return p; }
static bool inode(struct e4 *e, u32 ino, u8 *out) {                 // copies the first 128 bytes
    u32 g = (ino - 1) / e->per, i = (ino - 1) % e->per; u8 *p = rd(e, e->gdt + g * e->gdsz / PAGE); if (!p) return false; u8 *d = p + g * e->gdsz % PAGE; u64 t = *(u32 *)(d + 8) | (e->gdsz >= 64 ? (u64)*(u32 *)(d + 0x28) << 32 : 0); page_free(p, 0);
    p = rd(e, t + (u64)i * e->isz / PAGE); if (!p) return false; memcpy(out, p + (u64)i * e->isz % PAGE, 128); page_free(p, 0); return true;
}
static bool walk(struct e4 *e, u8 *h, struct ext **x, int *nx, int depth, bool *unwritten) {
    if (*(u16 *)h != 0xf30a || depth > 5) return false; int n = *(u16 *)(h + 2), dep = *(u16 *)(h + 6); if (n > 340) return false;
    for (int i = 0; i < n; i++) { u8 *t = h + 12 + i * 12;
        if (dep) { u8 *p = rd(e, *(u32 *)(t + 4) | (u64)*(u16 *)(t + 8) << 32); if (!p) return false; bool ok = *(u16 *)(p + 6) == dep - 1 && walk(e, p, x, nx, depth + 1, unwritten); page_free(p, 0); if (!ok) return false; continue; }
        u32 len = *(u16 *)(t + 4); if (len > 32768) { *unwritten = true; len -= 32768; } u64 ph = *(u32 *)(t + 8) | (u64)*(u16 *)(t + 6) << 32; if (!len || ph + len > e->blocks) return false;
        if (*nx % 64 == 0) *x = krealloc(*x, (*nx + 64) * sizeof(struct ext)); (*x)[(*nx)++] = (struct ext){*(u32 *)t, ph, len}; }
    return true;
}
static u32 lookup(struct e4 *e, u32 dir, const char *name) {
    u8 in[128]; struct ext *x = 0; int nx = 0; bool u = false; u32 r = 0; if (!inode(e, dir, in) || (*(u16 *)in & 0xf000) != 0x4000 || !walk(e, in + 40, &x, &nx, 0, &u)) return 0; u32 nl = strlen(name);
    for (int i = 0; i < nx && !r; i++) for (u64 k = 0; k < x[i].n && !r; k++) { u8 *p = rd(e, x[i].phys + k); if (!p) break; for (u32 o = 0; o + 8 <= PAGE;) { u32 l = *(u16 *)(p + o + 4); if (l < 8 || o + l > PAGE) break; if (*(u32 *)(p + o) && p[o + 6] == nl && !memcmp(p + o + 8, name, nl)) { r = *(u32 *)(p + o); break; } o += l; } page_free(p, 0); }
    kfree(x); return r;
}
static struct ext *find(struct img *m, u64 b) { int lo = 0, hi = m->nx - 1; while (lo < hi) { int k = (lo + hi + 1) / 2; if (m->x[k].log <= b) lo = k; else hi = k - 1; } struct ext *x = &m->x[lo]; return b >= x->log && b < x->log + x->n ? x : 0; }
struct part { struct bio q; struct biow *all; };
void part_done(struct bio *b, int err) { struct part *p = b->own; struct biow *w = p->all; kfree(p); if (err) w->err = err; if (--w->pending) return; struct bio *u = w->up; int e = w->err; kfree(w); bio_done(u, e); }
static void img_submit(struct blk *b, struct bio *q) {
    struct img *m = b->priv; struct ext *x = find(m, q->block);
    if (x && q->block + q->n <= x->log + x->n) { u64 o = q->block; q->b = m->d; q->block = x->phys + o - x->log; m->d->submit(m->d, q); return; }
    // The request crosses into another piece of the image: send the parts on their own, all at once.
    struct biow *w = kzalloc(sizeof *w); w->up = q; w->pending = 1;
    for (u32 i = 0; i < q->n;) { x = find(m, q->block + i); if (!x) { w->err = EIO; break; } u32 c = MIN(q->n - i, x->log + x->n - q->block - i); struct part *p = kzalloc(sizeof *p); p->q = (struct bio){.b = m->d, .block = x->phys + q->block + i - x->log, .n = c, .write = q->write}; memcpy(p->q.pa, q->pa + i, c * 8); p->all = w; w->pending++; p->q.own = p; m->d->submit(m->d, &p->q); i += c; }
    if (!--w->pending) { int e = w->err; kfree(w); bio_done(q, e); }
}
static int img_flush(struct blk *b) { struct img *m = b->priv; return m->d->flush(m->d); }
struct blk *ext4_image(struct blk *d, u64 start, u64 blocks, const char *dir, const char *file, char *why, int wc) {
    struct e4 e = {.d = d, .base = start, .blocks = blocks}; u8 *s = rd(&e, 0); if (!s) return 0; u8 *sb = s + 1024; struct ext *x = 0; int nx = 0; bool unw = false; u8 in[128]; struct img *m = 0;
    if (*(u16 *)(sb + 0x38) != 0xef53) goto out;
    u32 inc = *(u32 *)(sb + 0x60); if (*(u32 *)(sb + 0x18) != 2 || inc & ~(0x2 | 0x4 | 0x40 | 0x80 | 0x200 | 0x2000 | 0x4000) || !(inc & 0x40)) { snprintf(why, wc, "ext4 partition uses features this driver does not know (%x)", inc); goto out; }
    e.per = *(u32 *)(sb + 0x28); e.isz = *(u16 *)(sb + 0x58); e.gdsz = inc & 0x80 ? *(u16 *)(sb + 0xfe) : 32; e.gdt = 1; if (!e.per || e.isz < 128 || e.isz > PAGE || e.gdsz < 32 || e.gdsz > 1024) goto out;
    u32 di = lookup(&e, 2, dir), fi = di ? lookup(&e, di, file) : 0; if (!fi) goto out;
    if (inc & 4) { snprintf(why, wc, "/%s/%s found, but its partition was not shut down cleanly; start and shut down Linux once", dir, file); goto out; }   // the journal may hold newer block maps
    if (!inode(&e, fi, in) || (*(u16 *)in & 0xf000) != 0x8000 || !(*(u32 *)(in + 32) & 0x80000)) goto out; u64 size = *(u32 *)(in + 4) | (u64)*(u32 *)(in + 108) << 32;
    if (!walk(&e, in + 40, &x, &nx, 0, &unw) || !nx) { snprintf(why, wc, "/%s/%s: cannot read its block map", dir, file); goto out; }
    u64 at = 0; for (int i = 0; i < nx; i++) { if (x[i].log != at) { unw = true; break; } at += x[i].n; } if (unw || at != size / PAGE || size % PAGE) { snprintf(why, wc, "/%s/%s is sparse or preallocated; it must be fully written", dir, file); goto out; }
    m = kzalloc(sizeof *m); m->d = d; m->x = x; m->nx = nx; x = 0; for (int i = 0; i < nx; i++) m->x[i].phys += start; m->b.blocks = at; m->b.submit = img_submit; m->b.flush = img_flush; m->b.priv = m; snprintf(m->b.name, sizeof m->b.name, "%s:%s", d->name, file);
    kprintf("%s: %lu MiB in %d piece%s\n", m->b.name, at >> 8, nx, nx == 1 ? "" : "s");
out: kfree(x); page_free(s, 0); return m ? &m->b : 0;
}
void ext4_allow(struct blk *b) { struct img *m = b->priv; for (int i = 0; i < m->nx; i++) nvme_allow(m->d, m->x[i].phys, m->x[i].n); }
bool ext4_is(struct blk *b) { return b->submit == img_submit; }
