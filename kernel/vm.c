// User address spaces: VMAs, demand paging, copy on write, page-cache mappings.
#include "os.h"
static u64 zero_pa;
struct mm *mm_new(void) {
    struct mm *m = kzalloc(sizeof *m); u64 *t = page_zalloc(0);
    if (!m || !t) { kfree(m); if (t) page_free(t, 0); return 0; }
    memcpy(t + 256, (u64 *)P2V(kernel_cr3) + 256, 2048);
    m->cr3 = V2P(t); m->refs = 1; return m;
}
static void vma_free(struct vma *v) { if (v->node) node_put(v->node); kfree(v); }
static void free_tables(u64 *t, int level, int n) {
    for (int i = 0; i < n; i++) if (t[i] & PTE_P) {
        if (level > 1) free_tables(P2V(t[i] & PTE_ADDR), level - 1, 512); else if (!(t[i] & PTE_DEV)) page_unref(t[i] & PTE_ADDR);
    }
    breathe();                                                      // nobody else can see this address space any more
    page_free(t, 0);
}
void mm_put(struct mm *m) {
    if (--m->refs) return;
    for (struct vma *v = m->vmas, *n; v; v = n) { n = v->next; vma_free(v); }
    free_tables(P2V(m->cr3), 4, 256); kfree(m);
}
void mm_lock(struct mm *m) { while (m->busy) wait_on(&m->busyq, 0); m->busy = true; }
void mm_unlock(struct mm *m) { m->busy = false; wake_one(&m->busyq); }
static struct vma *find(struct mm *m, u64 a) {                      // first VMA that ends above a
    struct vma *v = m->hint && m->hint->start <= a ? m->hint : m->vmas;
    while (v && v->end <= a) v = v->next;
    if (v && v->start <= a) m->hint = v;
    return v;
}
static struct vma **link_of(struct mm *m, u64 a) {                  // link to the first VMA that ends above a
    struct vma **p = m->hint && m->hint->end <= a ? &m->hint->next : &m->vmas;
    while (*p && (*p)->end <= a) p = &(*p)->next;
    return p;
}
static struct vma *split(struct vma *v, u64 a) {                    // [start,a) [a,end); returns the second half
    struct vma *n = kmalloc(sizeof *n); *n = *v; n->start = a; n->off += a - v->start; if (n->phys) n->phys += a - v->start;
    v->end = a; v->next = n; if (n->node) node_get(n->node);
    return n;
}
// Visit present leaf entries in [s,e), skipping holes a table at a time.
static u64 *next_pte(u64 cr3, u64 *a, u64 e) {
    while (*a < e) {
        u64 *t = P2V(cr3); int s = 39;
        for (; s > 12; s -= 9) { u64 x = t[*a >> s & 511]; if (!(x & PTE_P)) break; t = P2V(x & PTE_ADDR); }
        if (s > 12) { *a = (*a | ((1ull << s) - 1)) + 1; continue; }
        for (int i = *a >> 12 & 511; i < 512 && *a < e; i++, *a += PAGE) if (t[i] & PTE_P) return &t[i];
    }
    return 0;
}
static void flush(struct mm *m) { if (read_cr3() == m->cr3) write_cr3(m->cr3); if (m->users > 1 || m->refs > 1) tlb_shootdown(m->cr3); }
static void zap(struct mm *m, u64 s, u64 e) {
    u64 batch[128]; int n = 0; bool dev = false; u64 *p;
    for (u64 a = s; (p = next_pte(m->cr3, &a, e)); a += PAGE) {
        if (*p & PTE_DEV) { *p = 0; dev = true; continue; }
        batch[n++] = *p & PTE_ADDR; *p = 0;
        if (n == 128) { flush(m); m->rss -= n; while (n) page_unref(batch[--n]); breathe(); }
    }
    m->rss -= n; if (n || dev) flush(m); while (n) page_unref(batch[--n]);
}
int vm_unmap(struct mm *m, u64 s, u64 len) {
    u64 e = s + ALIGN_UP(len, PAGE);
    if (s & 0xfff || e > USER_TOP || e <= s) return -EINVAL;
    m->hint = 0; struct vma **p = link_of(m, s);
    while (*p && (*p)->start < e) {
        struct vma *v = *p;
        if (v->start < s) { split(v, s); p = &v->next; continue; }
        if (v->end > e) split(v, e);
        v->dying = true; zap(m, v->start, v->end); for (p = &m->vmas; *p != v; p = &(*p)->next) {} *p = v->next; m->hint = 0; vma_free(v);
    }
    return 0;
}
static u64 pick_addr(struct mm *m, u64 len) {                       // highest gap below the stack area
    u64 top = 0x7fff00000000ull, best = 0, prev = 0x10000;
    for (struct vma *v = m->vmas; v && prev < top; v = v->next) {
        u64 e = MIN(v->start, top); if (e >= prev + len) best = e - len;
        prev = MAX(prev, v->end);
    }
    if (prev < top && top - prev >= len) best = top - len;
    return best;
}
static bool mergeable(struct vma *a, struct vma *b) { return a->end == b->start && !a->node && !b->node && !a->phys && !b->phys && a->prot == b->prot && a->flags == b->flags && !a->dying && !b->dying; }
s64 vm_map(struct mm *m, u64 addr, u64 len, u32 prot, u32 flags, struct file *f, struct node *node, u64 off) {
    len = ALIGN_UP(len, PAGE); if (!len || off & 0xfff) return -EINVAL;
    if (len > USER_TOP) return -ENOMEM;
    if (flags & (MAP_FIXED | MAP_NOREPLACE)) {
        if (addr & 0xfff || addr < 0x1000 || addr + len > USER_TOP || addr + len < addr) return -EINVAL;
        struct vma *v = find(m, addr);
        if (v && v->start < addr + len) { if (flags & MAP_NOREPLACE) return -EEXIST; vm_unmap(m, addr, len); }
    } else {
        addr = ALIGN_DOWN(addr, PAGE); struct vma *v = addr >= 0x10000 && addr + len <= USER_TOP ? find(m, addr) : 0;
        if (addr < 0x10000 || addr + len > USER_TOP || (v && v->start < addr + len)) addr = pick_addr(m, len);
        if (!addr) return -ENOMEM;
    }
    struct vma *v = kzalloc(sizeof *v); if (!v) return -ENOMEM;
    v->start = addr; v->end = addr + len; v->prot = prot & 7; v->flags = flags & (MAP_SHARED | MAP_PRIVATE | MAP_RO); v->off = off;
    if (f && f->ops && f->ops->mmap) {
        v->attr = 0; v->phys = f->ops->mmap(f, off, len, &v->attr);
        if (!v->phys) { kfree(v); return -ENODEV; }
    } else if (node) { node_get(node); v->node = node; }
    else if (flags & MAP_SHARED) v->node = node_new(0, "shm", S_REG | 0600), v->node->size = len, v->node->vol = true, v->off = 0;
    struct vma **p = link_of(m, addr); v->next = *p; *p = v;
    if (v->next && mergeable(v, v->next)) { struct vma *n = v->next; v->end = n->end; v->next = n->next; kfree(n); }
    m->hint = v; return addr;
}
static u64 pte_flags(struct vma *v, bool w) { return PTE_P | PTE_U | (w ? PTE_W : 0) | (v->prot & PROT_EXEC ? 0 : PTE_NX); }
int vm_protect(struct mm *m, u64 s, u64 len, u32 prot) {
    u64 e = s + ALIGN_UP(len, PAGE); if (s & 0xfff || e < s || e > USER_TOP) return -EINVAL;
    m->hint = 0; struct vma *v = *link_of(m, s); bool touched = false; u64 at = s;
    for (; v && v->start < e; v = v->next) {
        if (v->start > at) return -ENOMEM;
        if (prot & PROT_WRITE && v->flags & MAP_RO) { if (touched) flush(m); return -EACCES; }
        if (v->start < s) v = split(v, s);
        if (v->end > e) split(v, e);
        at = v->end; if (v->prot == (prot & 7)) continue;
        v->prot = prot & 7; u64 *p;
        for (u64 a = v->start; (p = next_pte(m->cr3, &a, v->end)); a += PAGE) {
            touched = true;                                         // writes re-fault, which sorts out copy on write
            if (!v->prot) { *p = (*p & ~(PTE_U | PTE_W)); continue; }
            bool w = v->prot & PROT_WRITE && ((v->flags & MAP_SHARED && *p & PTE_W) || v->phys);
            *p = (*p & (PTE_ADDR | PTE_WT | PTE_CD | PTE_DEV | 1 << 7)) | pte_flags(v, w);
        }
    }
    if (touched) flush(m);
    return at < e ? -ENOMEM : 0;
}
int vm_advise(struct mm *m, u64 s, u64 len, int adv) {
    u64 e = s + ALIGN_UP(len, PAGE); if (s & 0xfff || e < s) return -EINVAL;
    if (adv != 4 && adv != 8) return 0;                             // MADV_DONTNEED, MADV_FREE
    while (s < e) { struct vma *v = find(m, s); if (!v || v->start >= e) break; u64 a = MAX(s, v->start), b = MIN(e, v->end); if (!v->phys) zap(m, a, b); s = b; }
    return 0;
}
s64 vm_remap(struct mm *m, u64 old, u64 osz, u64 nsz, u32 flags, u64 naddr) {
    osz = ALIGN_UP(osz, PAGE); nsz = ALIGN_UP(nsz, PAGE); if (old & 0xfff || !nsz || !osz) return -EINVAL;
    struct vma *v = find(m, old); if (!v || v->start > old || v->end < old + osz) return -EFAULT;
    if (!(flags & 2)) {
        if (nsz <= osz) { if (nsz < osz) vm_unmap(m, old + nsz, osz - nsz); return old; }
        if (v->end == old + osz && (!v->next || v->next->start >= old + nsz) && old + nsz < USER_TOP) { v->end = old + nsz; if (v->node && !v->node->parent && v->node->size < v->off + v->end - v->start) v->node->size = v->off + v->end - v->start; return old; }
        if (!(flags & 1)) return -ENOMEM;
    }
    struct vma c = *v; u64 off = c.off + (old - c.start);
    s64 na = vm_map(m, naddr, nsz, c.prot, c.flags | (flags & 2 ? MAP_FIXED : 0) | (c.node ? 0 : MAP_ANON), 0, c.node, c.node ? off : 0);
    if (na < 0) return na;
    u64 *p; u64 end = old + MIN(osz, nsz);
    for (u64 a = old; (p = next_pte(m->cr3, &a, end)); a += PAGE) { *pte_get(P2V(m->cr3), na + a - old, true) = *p; *p = 0; }
    flush(m); vm_unmap(m, old, osz); return na;
}
struct mm *mm_fork(struct mm *m) {
    struct mm *n = mm_new(); if (!n) return 0; struct vma **tail = &n->vmas; int k = 0; n->brk0 = m->brk0; n->brk = m->brk;
    for (struct vma *v = m->vmas; v; v = v->next) {
        struct vma *c = kmalloc(sizeof *c); *c = *v; c->next = 0; if (c->node) node_get(c->node);
        *tail = c; tail = &c->next;
        if (v->node && v->flags & MAP_SHARED) continue;             // refaulted from the page cache
        u64 *p;
        for (u64 a = v->start; (p = next_pte(m->cr3, &a, v->end)); a += PAGE) {
            if (!v->phys) *p &= ~PTE_W;
            u64 *q = pte_get(P2V(n->cr3), a, true); if (!q) { flush(m); mm_put(n); return 0; }
            if (!(*p & PTE_DEV)) { page_ref(*p & PTE_ADDR); n->rss++; } *q = *p; if (!(++k & 127)) breathe();
        }
    }
    flush(m); return n;
}
bool vm_fault(struct mm *m, u64 addr, bool write, bool exec) {
    u64 a = ALIGN_DOWN(addr, PAGE); struct vma *v = find(m, a);
    if (!v || v->start > a || v->dying) return false;
    if (write ? !(v->prot & PROT_WRITE) : exec ? !(v->prot & PROT_EXEC) : !v->prot) return false;
    u64 *p = pte_get(P2V(m->cr3), a, true); if (!p) return false;
    if (v->phys) { *p = (v->phys + a - v->start) | PTE_DEV | v->attr | pte_flags(v, v->prot & PROT_WRITE); return true; }
    if (!zero_pa) { void *z = page_zalloc(0); if (!z) return false; zero_pa = V2P(z); page_pin(zero_pa); }      // shared by all memory that was only read so far
    if (*p & PTE_P) {
        if (!write || *p & PTE_W) { *p |= PTE_U; invlpg(a); return true; }          // another CPU got here first
        u64 pa = *p & PTE_ADDR;
        if (v->flags & MAP_SHARED && v->node) { fs_adopt(v->node); v->node->smap = true; fs_page_dirty(v->node, (v->off + a - v->start) >> 12); }
        if (v->flags & MAP_SHARED || (pa != zero_pa && page_refs(pa) == 1)) { *p = pa | pte_flags(v, true); invlpg(a); return true; }
        void *n = page_alloc(0); if (!n) return false;
        if (pa == zero_pa) memset(n, 0, PAGE); else memcpy(n, P2V(pa), PAGE);
        *p = V2P(n) | pte_flags(v, true); invlpg(a); if (m->users > 1) tlb_shootdown(m->cr3);
        page_unref(pa); return true;
    }
    if (v->node) {
        u64 idx = (v->off + a - v->start) >> 12; struct node *nd = v->node;
        if (nd->nx && !(idx < nd->npages && nd->pages[idx])) {       // must come from disk: this sleeps, so look everything up again afterwards
            node_get(nd); void *got = node_page(nd, idx, false); node_put(nd); m->hint = 0; return got ? vm_fault(m, addr, write, exec) : false;
        }
        void *pg = node_page(nd, idx, false); if (!pg) return false;
        if (write && !(v->flags & MAP_SHARED)) {
            void *n = page_alloc(0); if (!n) return false;
            memcpy(n, pg, PAGE); m->rss++; *p = V2P(n) | pte_flags(v, true); return true;
        }
        bool w = write && v->flags & MAP_SHARED;                    // later writes fault once more, which marks the page dirty
        if (w) { fs_adopt(nd); nd->smap = true; fs_page_dirty(nd, idx); }
        if (w && nd->vol && !nd->nx && !(nd->nops && nd->nops->readpage) && a > v->start && a >> 12 & 511 && p[-1] & PTE_P && mem_free > mem_total / 8) for (u64 i = 1; i < 16 && a + i * PAGE < v->end && idx + i < ALIGN_UP(nd->size, PAGE) >> 12; i++) { if (idx + i < nd->npages && nd->pages[idx + i]) continue; void *z = page_zalloc(0); if (!z) break; if (!node_setpage(nd, idx + i, z)) { page_free(z, 0); break; } }
        page_ref(V2P(pg)); m->rss++; *p = V2P(pg) | pte_flags(v, w);
        for (u64 i = 1, b = a + PAGE; i < 16 && b < v->end && (b >> 12 & 511); i++, b += PAGE) {   // map cached neighbours too
            if (idx + i >= v->node->npages || !v->node->pages[idx + i]) break;
            if (p[i] & PTE_P) continue;
            u64 pa = V2P(v->node->pages[idx + i]); page_ref(pa); m->rss++; p[i] = pa | pte_flags(v, w && nd->vol);      // files in memory need no notes about what has changed
        }
        return true;
    }
    m->rss++; if (!write) { page_ref(zero_pa); *p = zero_pa | pte_flags(v, false); return true; }
    void *n = page_zalloc(0); if (!n) return false;
    *p = V2P(n) | pte_flags(v, true); return true;
}
void vm_wrprotect(struct node *n) {                                  // so that writes after this point mark their pages dirty again
    for (struct proc *q = procs; q; q = q->next) if (q->mm) { bool hit = false; for (struct vma *v = q->mm->vmas; v; v = v->next) if (v->node == n && v->flags & MAP_SHARED) { u64 *p; for (u64 a = v->start; (p = next_pte(q->mm->cr3, &a, v->end)); a += PAGE) if (*p & PTE_W) { *p &= ~PTE_W; hit = true; } } if (hit) { flush(q->mm); if (read_cr3() != q->mm->cr3) tlb_shootdown(q->mm->cr3); } }
}
// New memory that is written from one end to the other comes in runs of 16 pages, and other CPUs may use the kernel while they are cleared.
static bool fresh_run(struct mm *m, u64 a) {
    void *pg[16]; int n = 1, got = 0; struct vma *v = find(m, a); u64 *p;
#define FRESH(v) ((v) && (v)->start <= a && !(v)->dying && !(v)->node && !(v)->phys && (v)->prot & PROT_WRITE)
    if (!FRESH(v) || !(p = pte_get(P2V(m->cr3), a, true)) || *p) return false;
    if (a > v->start && a >> 12 & 511 && p[-1] & PTE_P && mem_free > mem_total / 8) { int most = MIN(MIN(512 - (a >> 12 & 511), (v->end - a) >> 12), 16); while (n < most && !p[n]) n++; }
    while (got < n && (pg[got] = page_alloc(0))) got++;
    if (!got) return false;
    kernel_unlock(); for (int i = 0; i < got; i++) memset(pg[i], 0, PAGE); kernel_lock(!cur->cls);
    v = find(m, a); p = FRESH(v) ? pte_get(P2V(m->cr3), a, true) : 0;  // everything may have changed meanwhile
    for (int i = 0; i < got; i++) if (p && a + i * PAGE < v->end && !p[i]) { p[i] = V2P(pg[i]) | pte_flags(v, true); m->rss++; } else page_free(pg[i], 0);
    return p != 0;
}
bool page_fault(struct regs *r, u64 addr) {
    if (!cur || !PROC || !PROC->mm || addr >= USER_TOP) return false;
    PROC->mm->faults++;
    if (r->cs & 3) { mem_balance(); mem_guard(); if ((r->err & 0x1b) == 2 && fresh_run(PROC->mm, ALIGN_DOWN(addr, PAGE))) return true; }      // only where nothing in the kernel is half done
    if (vm_fault(PROC->mm, addr, r->err & 2, r->err & 16)) return true;
    if (r->cs & 3) return false;
    kprintf("%s[%d]: bad address %lx in a system call, rip %lx\n", PROC->name, PROC->pid, addr, r->rip);
    do_exit(SIGSEGV, true);
}
bool vm_shared(struct mm *m, u64 a, u64 *obj, u64 *off) { struct vma *v = find(m, a); if (!v || v->start > a) return false; if (v->flags & MAP_SHARED && v->node) { *obj = (u64)v->node; *off = v->off + a - v->start; } return true; }   // identity of a word in shared memory
bool vm_mapped(struct mm *m, u64 a) { struct vma *v = find(m, a); return v && v->start <= a; }
bool user_ok(const void *ptr, u64 len, bool write) {
    u64 a = (u64)ptr, e = a + len; if (!len) return true;
    if (a < 0x1000 || e > USER_TOP || e < a) return false;
    for (struct vma *v = find(PROC->mm, a); v && v->start <= a; v = v->next) {
        if (!(v->prot & (write ? PROT_WRITE : 7))) return false;
        if (v->end >= e) return true;
        a = v->end;
    }
    return false;
}
s64 user_str(const char *p, char *b, u64 cap) {
    for (u64 i = 0; i < cap; i++) {
        if ((!i || !((u64)(p + i) & 0xfff)) && !user_ok(p + i, 1, false)) return -EFAULT;
        if (!(b[i] = p[i])) return i;
    }
    return -ENAMETOOLONG;
}

// --- Keeping memory for the desktop. There is no swap, so running low can never turn into endless disk traffic.
int nprocs; static struct evq noteq; static char notes[8][120]; static u32 nr_, nw_; static int listeners;
void notice(const char *kind, struct proc *p, u64 pages) { if (nw_ - nr_ == 8) nr_++; snprintf(notes[nw_++ % 8], 120, "%s %d %lu %s\n", kind, p->pid, pages >> 8, p->name); ev_wake(&noteq); kprintf("memory: %s %s[%d], %lu MiB\n", kind, p->name, p->pid, pages >> 8); }
static s64 note_read(struct file *f, void *b, u64 n, s64 *pos) { if (nr_ == nw_) return -EAGAIN; char *s = notes[nr_++ % 8]; u64 l = MIN(strlen(s), n); memcpy(b, s, l); return l; }
static int note_poll(struct file *f, struct pollent *e) { ev_add(&noteq, e); return nr_ != nw_ ? POLLIN : 0; }
static int note_open(struct file *f) { listeners++; return 0; } static void note_release(struct file *f) { listeners--; }
static const struct fops note_ops = {.read = note_read, .poll = note_poll, .open = note_open, .release = note_release};
void guard_init(void) { dev_add("notice", &note_ops, 0); }
bool mem_tight(int cls) { return cls && mem_free < mem_total / (cls == 1 ? 48 : 24) + (8 << 20); }                    // the last 2 to 4 percent belong to the desktop and the kernel
static bool leaving(void) { for (struct proc *p = procs; p; p = p->next) if (p->mm && (p->exiting || p->sigpend & 1ull << (SIGKILL - 1))) return true; return false; }   // memory is already on its way back
static struct proc *biggest(void) { struct proc *b = 0; for (struct proc *p = procs; p; p = p->next) if (p->cls && p->mm && !p->exiting && !p->stopped && (!b || p->mm->rss > b->mm->rss)) b = p; return b; }
void mem_guard(void) {                                              // on page faults of programs, before they get more memory
    struct proc *p = PROC; if (!p->cls || mem_free > mem_total / 10) return;
    if (listeners && !p->mayeat && !p->frozen) { struct proc *b = biggest(); if (b == p && p->mm->rss > mem_total / PAGE / 8) { p->frozen = p->stopped = true; notice("paused", p, p->mm->rss); return; } }   // ask the user first; user_return() holds the program
    for (int i = 0; mem_tight(p->cls) && i < 400 && !p->exiting; i++) { struct proc *b = biggest(); if (b && !(i % 40) && !leaving()) { notice("closed", b, b->mm->rss); sig_send(b, SIGKILL); if (b == p) return; } if (sig_pending()) return; wait_on(0, now_ns() + 2000000); }
}
