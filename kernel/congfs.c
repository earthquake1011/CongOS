// CongFS: see congfs.h for the format. Mounting merges the stored tree into the one unpacked from the boot image.
#include "blk.h"
#include "congfs.h"
#define NB (PAGE)
static struct blk *dev; static struct cfs_super sup; static u64 *used; static u64 nfree, gen, seq, logpos, logbase; static bool ro; static u32 next_id = 2;
static struct node *dirty, **dtail = &dirty; static u32 *dels; static u32 ndel, capdel; static struct { u32 s, n; } *pend; static u32 npend, cappend; static bool busy; static struct waitq busyq; static struct thread *flusher; static u64 dirty_since; static u64 dirtypages, nlive; static bool crowded; u64 tree_gen;         // nlive: items that are stored; crowded: the last snapshot did not fit into a log
static u32 *freeid, nfid, capfid;                                   // ids of deleted nodes, reusable once the deletion is on disk
static void id_free(u32 id) { if (nfid == capfid) freeid = krealloc(freeid, (capfid = capfid ? capfid * 2 : 256) * 4); freeid[nfid++] = id; }
static u32 crc32c(u32 c, const void *p, u64 n) { u64 v = ~c; const u8 *b = p; while (n >= 8) { u64 x; memcpy(&x, b, 8); __asm__("crc32q %1,%0" : "+r"(v) : "r"(x)); b += 8; n -= 8; } u32 w = v; while (n--) __asm__("crc32b %1,%0" : "+r"(w) : "r"(*b++)); return ~w; }
bool fs_names_left(struct node *dir) { return !dev || dir->vol || (!crowded && nlive * 96 < sup.logblocks * PAGE * 7 / 10); }   // may another file be created here?
static void fail(const char *what) { if (!ro) kprintf("congfs: %s; no more changes will be saved\n", what); ro = true; }
const char *fs_name(void) { return dev && !ro ? dev->name : ""; }
bool fs_mounted(void) { return dev && !ro; }
void fs_stat(u64 *total, u64 *avail) { *total = dev ? dev->blocks : 0; *avail = dev ? nfree : 0; }

static bool storable(struct node *n) { u32 t = n->mode & S_MT; return t == S_REG || t == S_DIR || t == S_LNK; }
// --- space
static u64 hint;
static void take(u32 s, u32 n) { for (u32 i = s; i < s + n; i++) { used[i / 64] |= 1ull << (i & 63); } nfree -= n; }
static u32 alloc_run(u32 want, u32 *got) {                          // longest run found quickly, up to want blocks
    u64 end = dev->blocks - 1, best = 0, bl = 0;
    for (int pass = 0; pass < 2 && bl < want; pass++) { u64 i = pass ? sup.data : MAX(hint, sup.data), lim = pass ? MIN(MAX(hint, sup.data) + want, end) : end;
        while (i < lim && bl < want) { if (!(i & 63) && used[i / 64] == ~0ull) { i += 64; continue; } if (used[i / 64] >> (i & 63) & 1) { i++; continue; } u64 s = i; while (i < end && i - s < want && !(used[i / 64] >> (i & 63) & 1)) i++; if (i - s > bl) { bl = i - s; best = s; } } }
    if (!bl) return 0;
    take(best, bl); hint = best + bl; *got = bl; return best;
}
static void release(u32 s, u32 n) { if (npend == cappend) pend = krealloc(pend, (cappend = cappend ? cappend * 2 : 256) * sizeof *pend); pend[npend].s = s; pend[npend++].n = n; }

// --- node state
static bool persists(struct node *n) { return dev && !n->vol && n->parent && storable(n); }
static void count(struct node *n, int d) { if (n->counted != (d > 0) && (d < 0 || (!n->sys && storable(n)))) { n->counted = d > 0; nlive += d; } }
void fs_dirty(struct node *n) {
    tree_gen++; if (!persists(n) || n->sys) return;
    count(n, 1); if (n->indirty) return;
    n->indirty = true; n->dnext = 0; node_get(n); *dtail = n; dtail = &n->dnext; if (!dirty_since) { dirty_since = now_ns(); if (flusher) thread_wake(flusher); }
}
void fs_page_dirty(struct node *n, u64 i) {
    if (n->vol || n->sys || !dev) return;
    if (i >= n->dcap) { u64 c = MAX(ALIGN_UP(i + 1, 512), n->dcap * 2); u64 *d = kzalloc(c / 8); memcpy(d, n->dbits, n->dcap / 8); kfree(n->dbits); n->dbits = d; n->dcap = c; }
    if (!(n->dbits[i / 64] >> (i & 63) & 1)) { n->dbits[i / 64] |= 1ull << (i & 63); dirtypages++; } fs_dirty(n);
}
static void clean(struct node *n, u64 i) { if (i < n->dcap && n->dbits[i / 64] >> (i & 63) & 1) { n->dbits[i / 64] &= ~(1ull << (i & 63)); dirtypages--; } }
void fs_adopt(struct node *n) {                                     // a file from the boot image is being changed: under /etc and /root the change is kept
    if (!n->sys || (n->mode & S_MT) == S_DIR) return;
    struct node *t = n; while (t->parent && t->parent->parent) t = t->parent; if (strcmp(t->name, "etc") && strcmp(t->name, "root")) return;
    n->sys = false; for (u64 i = 0; i < ALIGN_UP(n->size, PAGE) >> 12; i++) fs_page_dirty(n, i); fs_dirty(n);
}
static void forget(struct node *n) { count(n, -1); if (n->did) { if (ndel == capdel) dels = krealloc(dels, (capdel = capdel ? capdel * 2 : 64) * 4); dels[ndel++] = n->did; n->did = 0; if (!dirty_since) { dirty_since = now_ns(); if (flusher) thread_wake(flusher); } } for (struct node *c = n->child; c; c = c->next) forget(c); }
void fs_unlinked(struct node *n) { tree_gen++; if (dev) forget(n); }
static void revol(struct node *n, bool v) { bool was = n->vol; n->vol = v; if (was && !v) { for (u64 i = 0; i < n->npages; i++) if (n->pages[i]) fs_page_dirty(n, i); } fs_dirty(n); for (struct node *c = n->child; c; c = c->next) revol(c, v); }
void fs_moved(struct node *n) { tree_gen++; if (!dev) { n->vol = n->parent->vol; return; } if (n->parent->vol && !n->vol) { for (u64 i = 0; i < ALIGN_UP(n->size, PAGE) >> 12 && n->nx; i++) node_page(n, i, false); forget(n); revol(n, true); return; } if (n->sys) fs_adopt(n); if (n->vol != n->parent->vol) revol(n, n->parent->vol); else fs_dirty(n); }
void fs_evict(struct node *n) { for (u32 i = 0; i < n->nx; i++) release(n->x[i].db, n->x[i].n); kfree(n->x); n->x = 0; n->nx = 0; for (u64 i = 0; i < n->dcap; i += 64) if (n->dbits[i / 64]) dirtypages -= __builtin_popcountll(n->dbits[i / 64]); kfree(n->dbits); n->dbits = 0; n->dcap = 0; }
void fs_shrunk(struct node *n, u64 blocks) {                        // contents from this file block on are gone
    for (u64 i = blocks; i < n->dcap; i++) { if (!(i & 63) && !n->dbits[i / 64]) { i += 63; continue; } clean(n, i); }
    while (n->nx) { struct cfs_ext *e = &n->x[n->nx - 1]; if (e->fb + e->n <= blocks) break; if (e->fb >= blocks) { release(e->db, e->n); n->nx--; continue; } u32 keep = blocks - e->fb; release(e->db + keep, e->n - keep); e->n = keep; }
}
static struct cfs_ext *xfind(struct node *n, u64 b) { int lo = 0, hi = (int)n->nx - 1; while (lo <= hi) { int k = (lo + hi) / 2; struct cfs_ext *e = &n->x[k]; if (b < e->fb) hi = k - 1; else if (b >= (u64)e->fb + e->n) lo = k + 1; else return e; } return 0; }
static void xadd(struct node *n, u32 fb, u32 db, u32 c) {
    u32 i = n->nx; while (i && n->x[i - 1].fb > fb) i--;
    if (i && n->x[i - 1].fb + n->x[i - 1].n == fb && n->x[i - 1].db + n->x[i - 1].n == db) { n->x[i - 1].n += c; if (i < n->nx && n->x[i].fb == fb + c && n->x[i].db == db + c) { n->x[i - 1].n += n->x[i].n; memmove(&n->x[i], &n->x[i + 1], (n->nx - i - 1) * sizeof *n->x); n->nx--; } return; }
    n->x = krealloc(n->x, (n->nx + 1) * sizeof *n->x); memmove(&n->x[i + 1], &n->x[i], (n->nx - i) * sizeof *n->x); n->x[i] = (struct cfs_ext){fb, db, c}; n->nx++;
}

// --- reading file contents, with read-ahead. Returns 0, or -EIO. The page may still be absent when it is a hole.
int fs_load(struct node *n, u64 i) {
    struct cfs_ext *e = xfind(n, i); if (!e) return 0;
    static struct node *ln; static u64 li, lw; u64 win = n == ln && i == li ? MIN(lw * 2, 512) : 16; ln = n; lw = win;            // the window doubles while reading sequentially
    u64 c = MIN(win, e->fb + e->n - i), db = e->db + i - e->fb; li = i + c; struct bio *q[8]; u64 at[8]; int nq = 0;                          // at: disk block, kept here because lower layers rewrite the request
    struct biow w = {0}; u64 k = 0;
    while (k < c && nq < 8) {
        struct bio *b = kzalloc(sizeof *b); if (!b) break; b->b = dev; b->block = db + k;
        while (k < c && b->n < BIO_MAX && !(i + k < n->npages && n->pages[i + k])) { void *p = page_alloc(0); if (!p) break; b->pa[b->n++] = V2P(p); k++; }
        if (!b->n) { kfree(b); break; } at[nq] = b->block; q[nq++] = b; bool stop = b->n < BIO_MAX; bio_submit(b, &w); if (stop) break;
    }
    if (!nq) return -EIO;
    int r = bio_wait(&w);
    for (int j = 0; j < nq; j++) { u64 f = i + at[j] - db; for (u32 m = 0; m < q[j]->n; m++) { void *p = P2V(q[j]->pa[m]); struct cfs_ext *x = xfind(n, f + m); if (r || !x || x->db + f + m - x->fb != at[j] + m || !node_setpage(n, f + m, p)) page_free(p, 0); } kfree(q[j]); }   // the file may have changed while we slept
    return r;
}

// --- log
static bool put_txn(const void *rec, u32 len, u32 flags) {
    u32 tot = ALIGN_UP(sizeof(struct cfs_txn) + len, NB) / NB; if (logpos + tot > sup.logblocks) return false;
    int o = 0; while ((PAGE << o) < tot * NB) o++; u8 *b = page_zalloc(o); if (!b) return false;
    struct cfs_txn *t = (void *)b; *t = (struct cfs_txn){CFS_TXN, len, gen, seq, flags, 0}; memcpy(b + sizeof *t, rec, len); t->crc = crc32c(0, b, sizeof *t + len);
    int r = blk_rw(dev, logbase + logpos, tot, b, true); page_free(b, o); if (r) { fail("log write error"); return false; } logpos += tot; seq++; return true;
}
struct buf { u8 *p; u64 n, cap; };
static u8 *room(struct buf *b, u64 n) { if (b->n + n > b->cap) { u64 c = MAX(b->cap * 2, ALIGN_UP(b->n + n, 65536)); u8 *q = krealloc(b->p, c); if (!q) return 0; b->p = q; b->cap = c; } u8 *r = b->p + b->n; memset(r, 0, n); b->n += n; return r; }
static u32 idof(struct node *n) { if (n == root) return 1; if (!n->did) n->did = nfid ? freeid[--nfid] : next_id++; return n->did; }
static bool rec_node(struct buf *b, struct node *n) {
    u32 nl = strlen(n->name), ll = n->link ? strlen(n->link) : 0; u64 sz = ALIGN_UP(sizeof(struct cfs_rec) + nl + ll, 8) + ALIGN_UP(n->nx * sizeof(struct cfs_ext), 8); u8 *p = room(b, sz); if (!p) return false;
    *(struct cfs_rec *)p = (struct cfs_rec){CFS_NODE, nl, idof(n), idof(n->parent), n->mode, n->size, n->mtime, ll, sz}; memcpy(p + sizeof(struct cfs_rec), n->name, nl); memcpy(p + sizeof(struct cfs_rec) + nl, n->link, ll); memcpy(p + ALIGN_UP(sizeof(struct cfs_rec) + nl + ll, 8), n->x, n->nx * sizeof(struct cfs_ext)); return true;
}
static bool wanted(struct node *n) { for (struct node *p = n; p != root; p = p->parent) if (!p || p->vol) return false; return true; }   // still reachable and not in a memory-only directory
static bool parents(struct buf *b, struct node *n) { struct node *p = n->parent; if (p == root || p->did) return true; return parents(b, p) && rec_node(b, p); }
#define CHUNK (1u << 20)
static bool snap(struct buf **b, int *nb, struct node *d) {         // fills a list of buffers; must not sleep, so that the picture is consistent
    for (struct node *c = d->child; c; c = c->next) {
        if (c->vol || !storable(c)) continue;
        if ((*b)[*nb - 1].n > CHUNK) { *b = krealloc(*b, (*nb + 1) * sizeof **b); (*b)[(*nb)++] = (struct buf){0}; }
        if ((!c->sys || c->did) && !rec_node(&(*b)[*nb - 1], c)) return false;
        if (!snap(b, nb, c)) return false;
    }
    return true;
}
static bool checkpoint(void) {                                      // write everything into the other log, then switch to it
    u64 ob = logbase, op = logpos, og = gen; logbase = logbase == sup.loga ? sup.logb : sup.loga; logpos = 0; gen++; int nb = 1; struct buf *b = kzalloc(sizeof *b);
    bool ok = snap(&b, &nb, root); u64 need = 0; for (int i = 0; i < nb; i++) need += ALIGN_UP(sizeof(struct cfs_txn) + b[i].n, NB) / NB; crowded = need > sup.logblocks; ok = ok && !crowded;
    for (int i = 0; i < nb; i++) { ok = ok && put_txn(b[i].p ? b[i].p : (u8 *)"", b[i].n, (i ? 0 : 1) | (i == nb - 1 ? 2 : 0)); kfree(b[i].p); } kfree(b);
    if (!ok) { logbase = ob; logpos = op; gen = og; } return ok;
}
void vm_wrprotect(struct node *);
// Contents are written with many requests in flight; blocks that end up next to each other on disk share one request, also across files.
static struct { struct biow w; struct bio *q[32]; int n; } wq;
static void wq_drain(void) {
    if (!wq.n) return;
    if (wq.q[wq.n - 1]->n && !wq.q[wq.n - 1]->w) bio_submit(wq.q[wq.n - 1], &wq.w);
    if (bio_wait(&wq.w)) fail("write error");
    wq.w = (struct biow){0}; for (int i = 0; i < wq.n; i++) { for (u32 j = 0; j < wq.q[i]->n; j++) page_unref(wq.q[i]->pa[j]); kfree(wq.q[i]); } wq.n = 0;
}
static u64 wq_next;                                                 // disk block that would extend the last request
static void wq_page(u64 block, u64 pa) {                            // does not sleep unless the queue is full
    struct bio *b = wq.n ? wq.q[wq.n - 1] : 0;
    if (!b || b->w || b->n == BIO_MAX || block != wq_next) { if (b && !b->w) bio_submit(b, &wq.w); if (wq.n == 32) wq_drain(); b = kzalloc(sizeof *b); b->b = dev; b->block = block; b->write = true; wq.q[wq.n++] = b; }
    b->pa[b->n++] = pa; wq_next = block + 1;
}
static void write_pages(struct node *n) {                           // phase 1: contents
    if (n->smap) vm_wrprotect(n);
    for (u64 i = 0; i < n->dcap;) {
        if (!(i & 63) && !n->dbits[i / 64]) { i += 64; continue; } if (!(n->dbits[i / 64] >> (i & 63) & 1)) { i++; continue; }
        if (i >= n->npages || !n->pages[i]) { clean(n, i); i++; continue; }
        struct cfs_ext *e = xfind(n, i); u32 run = 0, db; u64 c = 1; while (c < 4096 && i + c < n->dcap && n->dbits[(i + c) / 64] >> ((i + c) & 63) & 1 && i + c < n->npages && n->pages[i + c] && (e ? i + c < e->fb + e->n : !xfind(n, i + c))) c++;
        if (e) { db = e->db + i - e->fb; run = c; } else { db = alloc_run(c, &run); if (!db) { static bool told; if (!told) kprintf("congfs: the disk is full\n"); told = true; fs_dirty(n); return; } xadd(n, i, db, run); }   // the pages stay dirty and are retried
        u32 m = MIN(run, BIO_MAX); u64 pas[BIO_MAX]; for (u32 k = 0; k < m; k++) { pas[k] = V2P(n->pages[i + k]); page_ref(pas[k]); clean(n, i + k); }
        for (u32 k = 0; k < m; k++) wq_page(db + k, pas[k]);
        if (ro) return;
        i += m;                                                     // the file may have changed if we slept, so nothing is carried over
    }
}
int fs_sync(void) {
    if (!dev) return 0;
    while (busy) wait_on(&busyq, 0);
    if (ro) return -EIO;
    if (!dirty && !ndel) return 0;
    busy = true; struct node *list = dirty, *n; dirty = 0; dtail = &dirty; dirty_since = 0; for (n = list; n; n = n->dnext) n->indirty = false; int cnt = 0; for (n = list; n; n = n->dnext) cnt++;
    struct node **v = kmalloc((cnt + 1) * 8); cnt = 0; for (n = list; n; n = n->dnext) v[cnt++] = n;
    for (int i = 0; i < cnt && !ro; i++) { if (wanted(v[i])) write_pages(v[i]); breathe(); }
    wq_drain();
    if (!ro && dev->flush(dev)) fail("flush error");
    u32 np = npend, nd = ndel; struct buf b = {0}; bool ok = !ro;     // from here to put_txn nothing sleeps, so the records are one consistent state
    for (int i = 0; i < cnt && ok; i++) if (wanted(v[i]) && !v[i]->sys) ok = parents(&b, v[i]) && rec_node(&b, v[i]);
    for (u32 i = 0; i < nd && ok; i++) { struct cfs_rec *r = (void *)room(&b, sizeof *r); if (r) *r = (struct cfs_rec){.type = CFS_DEL, .id = dels[i], .next = sizeof *r}; else ok = false; }
    if (ok && b.n) { if (b.n > CHUNK || !put_txn(b.p, b.n, 0)) ok = !ro && checkpoint(); if (ok && dev->flush(dev)) ok = false; }
    kfree(b.p); if (!ok && !crowded) fail("could not commit");
    if (!ok && crowded) { static bool told; if (!told) kprintf("congfs: too many files for this disk image; delete some to save changes\n"); told = true; for (int i = 0; i < cnt; i++) fs_dirty(v[i]); }   // the last good state stays on disk and everything newer is retried
    if (ok) { for (u32 i = 0; i < np; i++) { for (u32 k = pend[i].s; k < pend[i].s + pend[i].n; k++) used[k / 64] &= ~(1ull << (k & 63)); nfree += pend[i].n; } for (u32 i = 0; i < nd; i++) id_free(dels[i]); memmove(pend, pend + np, (npend - np) * sizeof *pend); npend -= np; memmove(dels, dels + nd, (ndel - nd) * 4); ndel -= nd; }
    for (int i = 0; i < cnt; i++) node_put(v[i]); kfree(v); busy = false; wake_all(&busyq); return ok ? 0 : -EIO;
}
bool fs_room(struct node *n, u64 i) {                                // may one more page of this file be written?
    if (!dev || ro || n->vol || n->sys || nfree > dirtypages + 256 || xfind(n, i)) return true;
    fs_sync(); return nfree > dirtypages + 256;
}
void fs_throttle(void) { if (dev && !ro && dirtypages * PAGE > mem_total / 5) fs_sync(); }
static void reclaim(struct node *d) { for (struct node *c = d->child; c; c = c->next) { if (c->nx && !c->vol) for (u64 i = 0; i < c->npages; i++) if (c->pages[i] && page_refs(V2P(c->pages[i])) == 1 && !(i < c->dcap && c->dbits[i / 64] >> (i & 63) & 1) && xfind(c, i)) { page_unref(V2P(c->pages[i])); c->pages[i] = 0; } if (mem_free > mem_total / 4) return; reclaim(c); } }
// Called before memory is taken for user pages or file contents: drops cached file pages that can be read back, and writes dirty ones out if that is not enough. May sleep.
void mem_balance(void) {
    static u64 again; if (mem_free > mem_total / 10 || !dev || ro || now_ns() < again) return;
    u64 f = mem_free; reclaim(root); if (mem_free < mem_total / 10 && dirtypages && !busy) { fs_sync(); reclaim(root); }
    if (mem_free < f + mem_total / 100) again = now_ns() + 50000000;    // little to gain: do not walk the tree on every fault
}
static void worker(void *a) { for (;;) { u64 now = now_ns(), at = dirty_since ? dirty_since + 3000000000ull : 0; if (at && at <= now) { fs_sync(); continue; } u64 f = irq_save(); wait_on(0, at ? at : now + 1000000000); irq_restore(f); } }

// --- mount
static bool good(struct cfs_super *s, u64 blocks) { u32 c = s->crc; struct cfs_super t = *s; t.crc = 0; return s->magic == CFS_MAGIC && s->version == 1 && s->blocks == blocks && blocks < 1ull << 32 && s->logblocks >= 16 && s->loga >= 1 && s->logb >= s->loga + s->logblocks && s->data >= s->logb + s->logblocks && s->data < blocks - 1 && c == crc32c(0, &t, sizeof t); }
static u8 *txn_read(u64 base, u64 pos, u64 g, u64 sq, struct cfs_txn *h) {     // NULL when there is no valid transaction here
    u8 *p = page_alloc(0); if (!p) return 0; if (pos >= sup.logblocks || blk_rw(dev, base + pos, 1, p, false)) { page_free(p, 0); return 0; } *h = *(struct cfs_txn *)p; u64 tot = ALIGN_UP(sizeof *h + (u64)h->len, NB) / NB; if (h->magic != CFS_TXN || (g && h->gen != g) || h->seq != sq || pos + tot > sup.logblocks || h->len > 24 << 20) { page_free(p, 0); return 0; }
    int o = 0; while ((1ull << o) < tot) o++; u8 *b = page_alloc(o); if (!b) { page_free(p, 0); return 0; } memcpy(b, p, PAGE); page_free(p, 0); if (tot > 1 && blk_rw(dev, base + pos + 1, tot - 1, b + PAGE, false)) { page_free(b, o); return 0; } struct cfs_txn *t = (void *)b; u32 c = t->crc; t->crc = 0; if (crc32c(0, b, sizeof *t + t->len) != c) { page_free(b, o); return 0; } return b;
}
static void txn_free(u8 *b, u32 len) { int o = 0; while ((1ull << o) < ALIGN_UP(sizeof(struct cfs_txn) + len, NB) / NB) o++; page_free(b, o); }
struct ent { struct cfs_rec r; char *name; struct cfs_ext *x; u32 nx; struct node *n; bool have, busy; };
static struct ent *ents; static u32 nent;
static bool apply(u8 *p, u32 len) {
    for (u32 o = 0; o + sizeof(struct cfs_rec) <= len;) { struct cfs_rec *r = (void *)(p + o); if (r->next < sizeof *r || o + r->next > len || r->id < 2 || r->id > 1u << 26) return false;
        if (r->id >= nent) { u32 c = MAX(r->id + 1024, nent * 2); struct ent *e = kzalloc(c * sizeof *e); if (!e) return false; memcpy(e, ents, nent * sizeof *e); kfree(ents); ents = e; nent = c; } struct ent *e = &ents[r->id]; kfree(e->name); kfree(e->x); memset(e, 0, sizeof *e); next_id = MAX(next_id, r->id + 1);
        if (r->type == CFS_NODE) { u64 xo = ALIGN_UP(sizeof *r + (u64)r->namelen + r->linklen, 8); if (!r->namelen || r->namelen > 255 || xo > r->next) return false; e->r = *r; e->name = kmalloc(r->namelen + r->linklen + 2); memcpy(e->name, p + o + sizeof *r, r->namelen); e->name[r->namelen] = 0; memcpy(e->name + r->namelen + 1, p + o + sizeof *r + r->namelen, r->linklen); e->name[r->namelen + 1 + r->linklen] = 0;
            e->nx = (r->next - xo) / sizeof(struct cfs_ext); struct cfs_ext *x = (void *)(p + o + xo); while (e->nx && !x[e->nx - 1].n) e->nx--; e->x = kmalloc(e->nx * sizeof *x + 1); memcpy(e->x, x, e->nx * sizeof *x); e->have = true; }
        o += r->next; }
    return true;
}
static struct node *build(u32 id) {                                 // creates the node and its parents
    if (id == 1) return root; if (id >= nent || !ents[id].have || ents[id].busy) return 0; struct ent *e = &ents[id]; if (e->n) return e->n;
    e->busy = true; struct node *d = build(e->r.parent); e->busy = false; if (!d || (d->mode & S_MT) != S_DIR || d->vol) return 0; struct node *o = node_find(d, e->name), *n; bool dir = (e->r.mode & S_MT) == S_DIR;
    if (o) { node_put(o); struct node *t = o; while (t->parent && t->parent->parent) t = t->parent; bool mine = !strcmp(t->name, "etc") || !strcmp(t->name, "root"); if (dir && (o->mode & S_MT) == S_DIR) { e->n = o; o->did = id; o->mode = e->r.mode; return o; } if (!mine) return 0; vfs_unlink(o); }   // elsewhere the boot image wins, so an update always takes effect
    for (u32 i = 0; i < e->nx; i++) { struct cfs_ext *x = &e->x[i]; if (x->db < sup.data || (u64)x->db + x->n > sup.blocks - 1) { kprintf("congfs: %s: bad block map, skipped\n", e->name); return 0; } for (u32 k = x->db; k < x->db + x->n; k++) if (used[k / 64] >> (k & 63) & 1) { kprintf("congfs: %s: block %u used twice, skipped\n", e->name, k); return 0; } }
    n = node_new(d, e->name, e->r.mode); node_put(n); for (u32 i = 0; i < e->nx; i++) take(e->x[i].db, e->x[i].n); n->did = id; n->size = e->r.size; n->mtime = e->r.mtime; n->x = e->x; n->nx = e->nx; e->x = 0; if (e->r.linklen) { n->link = kmalloc(e->r.linklen + 1); memcpy(n->link, e->name + e->r.namelen + 1, e->r.linklen + 1); } e->n = n; return n;
}
static bool probe(struct blk *b) { u8 *p = page_alloc(0); bool ok = false; if (b->blocks > 64 && !blk_rw(b, 0, 1, p, false) && good((void *)p, b->blocks)) { sup = *(struct cfs_super *)p; ok = !blk_rw(b, b->blocks - 1, 1, p, false) && !memcmp(p, &sup, sizeof sup); if (!ok) kprintf("congfs: %s: the two superblocks differ, not using it\n", b->name); } page_free(p, 0); return ok; }
void ext4_allow(struct blk *); bool ext4_is(struct blk *);
// A partition of its own. Requests are moved to its place on the disk and can never leave it; writes are allowed there only once a CongFS was recognised.
struct part_dev { struct blk *d; u64 at; };
static void part_submit(struct blk *b, struct bio *q) { struct part_dev *p = b->priv; if (q->block >= b->blocks || q->n > b->blocks - q->block) { bio_done(q, EIO); return; } q->b = p->d; q->block += p->at; p->d->submit(p->d, q); }
static int part_flush(struct blk *b) { struct part_dev *p = b->priv; return p->d->flush(p->d); }
static struct blk *partition(struct blk *d, u64 at, u64 blocks, u32 n) {
    if (at >= d->blocks || blocks > d->blocks - at) return 0; struct blk *b = kzalloc(sizeof *b); struct part_dev *p = kzalloc(sizeof *p); if (!b || !p) return 0; *p = (struct part_dev){d, at}; b->blocks = blocks; b->submit = part_submit; b->flush = part_flush; b->priv = p; snprintf(b->name, sizeof b->name, "%s partition %u", d->name, n);
    if (probe(b)) { nvme_allow(d, at, blocks); return b; } kfree(p); kfree(b); return 0;
}
static struct blk *locate(void) {
    static char why[200];
    for (struct blk *d = blks; d; d = d->next) {
        if (probe(d)) { nvme_allow(d, 0, d->blocks); return d; }
        u8 *p = page_alloc(0), *t = page_alloc(2); if (!blk_rw(d, 0, 1, p, false) && !blk_rw(d, 0, 4, t, false)) for (int ss = 512; ss <= 4096; ss *= 8) { u8 *h = t + ss; if (memcmp(h, "EFI PART", 8)) continue; u64 lba = *(u64 *)(h + 72); u32 n = MIN(*(u32 *)(h + 80), 128), sz = *(u32 *)(h + 84); if (sz != 128 || lba * ss != 2ull * ss) break; u8 *tab = page_alloc(3); if (!blk_rw(d, 0, 8, tab, false)) for (u32 i = 0; i < n && 2 * ss + (i + 1) * 128 <= 32768; i++) { u64 *e = (void *)(tab + 2 * ss + i * 128); if (!e[0] || e[4] * ss % PAGE || e[5] < e[4]) continue; struct blk *own = partition(d, e[4] * ss / PAGE, (e[5] - e[4] + 1) * ss / PAGE, i + 1); if (own) { page_free(tab, 3); page_free(p, 0); page_free(t, 2); return own; } struct blk *m = ext4_image(d, e[4] * ss / PAGE, (e[5] - e[4] + 1) * ss / PAGE, "congos", "congos.img", why, sizeof why); if (m && probe(m)) { ext4_allow(m); page_free(tab, 3); page_free(p, 0); page_free(t, 2); return m; } } page_free(tab, 3); break; }
        page_free(p, 0); page_free(t, 2);
    }
    if (*why) kprintf("congfs: %s\n", why);
    return 0;
}
void fs_init(void) {
    u64 t0 = now_ns(); dev = locate(); if (!dev) { kprintf("congfs: no disk image; files are kept in memory only\n"); return; }
    struct blk *d = dev; used = page_zalloc(0); { int o = 0; while ((PAGE << o) * 8 < d->blocks + 64) o++; page_free(used, 0); used = page_zalloc(o); } nfree = d->blocks; take(0, sup.data); take(d->blocks - 1, 1);
    u64 best = 0, bb = 0, bseq = 0; for (int k = 0; k < 2; k++) { u64 base = k ? sup.logb : sup.loga, pos = 0, g = 0, sq = 0; struct cfs_txn h; u8 *p = page_alloc(0); if (blk_rw(d, base, 1, p, false)) { page_free(p, 0); continue; } h = *(struct cfs_txn *)p; page_free(p, 0); if (h.magic != CFS_TXN || !(h.flags & 1)) continue; g = h.gen; sq = bseq = h.seq; bool full = false; while (!full) { u8 *b = txn_read(base, pos, g, sq, &h); if (!b) break; full = h.flags & 2; pos += ALIGN_UP(sizeof h + (u64)h.len, NB) / NB; sq++; txn_free(b, h.len); } if (full && g > best) { best = g; bb = base; } }
    if (!best) { kprintf("congfs: %s: no valid log, not using it\n", d->name); dev = 0; return; }
    gen = best; logbase = bb; logpos = 0; { struct cfs_txn h; u8 *p = page_alloc(0); blk_rw(d, bb, 1, p, false); seq = ((struct cfs_txn *)p)->seq; page_free(p, 0); bool okk = true; while (okk) { u8 *b = txn_read(logbase, logpos, gen, seq, &h); if (!b) break; okk = apply(b + sizeof h, h.len); if (okk) { logpos += ALIGN_UP(sizeof h + (u64)h.len, NB) / NB; seq++; } txn_free(b, h.len); } if (!okk) { kprintf("congfs: damaged record in the log\n"); ro = true; } }
    dev = 0; u32 files = 0, lost = 0; for (u32 i = 2; i < next_id; i++) if (!ents[i].have) id_free(i); else { struct node *n = build(i); if (n) { files++; count(n, 1); } else lost++; }
    dev = d;                                                        // changes are tracked from here on
    for (u32 i = 0; i < nent; i++) { kfree(ents[i].name); kfree(ents[i].x); } kfree(ents); ents = 0;
    kprintf("congfs: %s: %u items, %lu MiB free of %lu, mounted in %lu us%s\n", d->name, files, nfree >> 8, d->blocks >> 8, (now_ns() - t0) / 1000, ro ? ", read only" : ""); if (lost) kprintf("congfs: %u items hidden by newer system files or damaged\n", lost);
    flusher = thread_new("congfs", worker, 0); flusher->cls = 1; thread_ready(flusher);
}
