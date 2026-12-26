// System call table: Linux x86-64 numbers and semantics, implemented from the documented ABI.
#include "os.h"
struct iov { u8 *base; u64 len; };
struct pollfd; struct epev;
s64 do_poll(struct pollfd *, u64, u64); s64 do_select(int, u64 *, u64 *, u64 *, u64);
s64 ep_create(u32); s64 ep_ctl(int, int, int, struct epev *); s64 ep_wait(int, struct epev *, int, u64);
s64 evfd_create(u32, u32); s64 tfd_create(int, u32); s64 tfd_time(int, bool, int, u64 *, u64 *); void timers_kick(void);
extern const struct fops us_ops;
s64 us_create(int); s64 us_pair(int, int *); s64 us_bind(struct file *, const char *); s64 us_listen(struct file *); s64 us_connect(struct file *, const char *); s64 us_accept(struct file *, u32); s64 us_shutdown(struct file *, int); int us_peerpid(struct file *);
s64 us_send(struct file *, const struct iov *, int, struct file **, int, int); s64 us_recv(struct file *, const struct iov *, int, struct file **, int *, bool, bool);
void vfs_unlink(struct node *); void vfs_attach(struct node *, struct node *, const char *); void vfs_detach(struct node *);
s64 inet_syscall(int nr, struct regs *r, struct file *f);
s64 inotify_create(u32); s64 inotify_add(int, const char *, u32); s64 inotify_rm(int, int);
s64 sys_seccomp(u32, u32, u64); s64 sys_prctl(int, u64, u64, u64, u64); s64 sys_capget(u32 *, u32 *); s64 sys_capset(u32 *, u32 *); s64 sys_unshare(u64);
void power_off(void); void power_reset(void); s64 power_sleep(void);

u64 ts_ns(const u64 *t) { return (s64)t[0] < 0 ? 0 : MIN(t[0], 1ull << 33) * 1000000000 + t[1]; }
static void ns_ts(u64 ns, u64 *t) { t[0] = ns / 1000000000; t[1] = ns % 1000000000; }
static u64 deadline_ms(int ms) { return ms < 0 ? 0 : ms == 0 ? 1 : now_ns() + ms * 1000000ull; }
#define U(p, n, w) if (!user_ok((void *)(p), n, w)) return -EFAULT
#define PATH(var, ptr) char var[1024]; { s64 l_ = user_str((void *)(ptr), var, sizeof var); if (l_ < 0) return l_; }
static struct node *base_of(int fd, const char *p, s64 *e) {        // directory for *at() calls
    *e = 0; if (*p == '/' || fd == -100) return PROC->fs->cwd;
    struct file *f = fd_get(fd); if (!f) { *e = -EBADF; return 0; }
    if (!f->node || (*p && (f->node->mode & S_MT) != S_DIR)) { *e = -ENOTDIR; return 0; }
    return f->node;
}
struct kstat { u64 dev, ino, nlink; u32 mode, uid, gid, pad; u64 rdev, size, blksize, blocks, at, atn, mt, mtn, ct, ctn, un[3]; };
static void fill_stat(struct node *n, struct file *f, struct kstat *s) {
    memset(s, 0, sizeof *s); s->dev = 1; s->blksize = 4096;
    if (!n) { s->mode = f->ops == &us_ops ? S_SOCK | 0777 : S_FIFO | 0600; s->ino = (u64)f->priv >> 4; s->nlink = 1; return; }
    s->uid = PROC->ns.user->id[0].in; s->gid = PROC->ns.user->id[1].in; s->ino = n->ino; s->nlink = (n->mode & S_MT) == S_DIR ? 2 : n->nlink; s->mode = n->mode; s->rdev = (n->mode & S_MT) == S_REG ? 0 : n->rdev; s->size = (n->mode & S_MT) == S_LNK ? strlen(n->link) : n->size;
    s->blocks = (n->size + 511) / 512; ns_ts(n->mtime, &s->mt); s->at = s->ct = s->mt; s->atn = s->ctn = s->mtn;
}
static s64 sys_stat(int dfd, const char *up, void *out, int flags, int statx) {
    PATH(path, up); struct kstat s; s64 e; U(out, statx ? 256 : sizeof s, true);
    if (!*path) { if (!(flags & 0x1000)) return -ENOENT; if (dfd == -100) fill_stat(PROC->fs->cwd, 0, &s); else { struct file *f = fd_get(dfd); if (!f) return -EBADF; fill_stat(f->node, f, &s); } }
    else { struct node *b = base_of(dfd, path, &e); if (!b) return e; struct node *n = path_lookup(b, path, !(flags & 0x100)); if (IS_ERR(n)) return (s64)n; fill_stat(n, 0, &s); node_put(n); }
    if (!statx) { memcpy(out, &s, sizeof s); return 0; }
    u32 *x = out; memset(x, 0, 256); x[0] = 0x17ff; x[1] = 4096; x[4] = s.nlink; x[5] = s.uid; x[6] = s.gid; *(u16 *)&x[7] = s.mode;
    *(u64 *)&x[8] = s.ino; *(u64 *)&x[10] = s.size; *(u64 *)&x[12] = s.blocks;
    for (int i = 0; i < 4; i++) { *(u64 *)&x[16 + i * 4] = s.mt; x[18 + i * 4] = s.mtn; }
    x[32] = s.rdev >> 8 & 0xfff; x[33] = s.rdev & 0xff; x[35] = 1; return 0;
}
static s64 rw(struct file *f, u8 *b, u64 n, s64 *pos, bool wr) {
    if (!f) return -EBADF;
    if ((f->flags & 3) == (wr ? 0 : O_WRONLY) || f->flags & O_PATH) return -EBADF;
    n = MIN(n, 0x7ffff000ull); U(b, n, !wr);
    if (wr ? !f->ops->write : !f->ops->read) return f->node && (f->node->mode & S_MT) == S_DIR ? -EISDIR : -EINVAL;
    file_get(f); s64 r = wr ? f->ops->write(f, b, n, pos) : f->ops->read(f, b, n, pos); file_put(f); return r;
}
// Programs can change their memory while the kernel looks at it. Whatever contains pointers is copied first, then checked; checking it in place would let a second thread swap in a kernel address.
struct iov *iov_copy(u64 from, u64 n, struct iov *few) {            // few: room for 8 on the caller's stack
    if (n > 1024) return ERR(EMSGSIZE);
    if (!user_ok((void *)from, n * 16, false)) return ERR(EFAULT);
    struct iov *v = n > 8 ? kmalloc(n * 16) : few; if (!v) return ERR(ENOMEM);
    for (u64 i = 0; i < n * 2; i++) ((u64 *)v)[i] = ((volatile u64 *)from)[i];                    // whole words, so that no address is half old and half new
    return v;
}
void iov_free(struct iov *v, struct iov *few) { if (v != few) kfree(v); }
static s64 rwv1(struct file *f, struct iov *v, int n, s64 *pos, bool wr) {
    if (f->ops == &us_ops) { for (int i = 0; i < n; i++) U(v[i].base, v[i].len, !wr); return wr ? us_send(f, v, n, 0, 0, false) : us_recv(f, v, n, 0, 0, false, false); }
    s64 t = 0;
    for (int i = 0; i < n; i++) if (v[i].len) { s64 r = rw(f, v[i].base, v[i].len, pos, wr); if (r < 0) return t ? t : r; t += r; if ((u64)r < v[i].len) break; }
    return t;
}
static s64 rwv(struct file *f, u64 from, int n, s64 *pos, bool wr) {
    if (!f) return -EBADF;
    if (n < 0 || n > 1024) return -EINVAL;
    struct iov few[8], *v = iov_copy(from, n, few); if (IS_ERR(v)) return (s64)v;
    s64 r = rwv1(f, v, n, pos, wr); iov_free(v, few); return r;
}
static s64 sys_getdents(struct file *f, u8 *b, u64 cap) {
    if (!f) return -EBADF;
    if (!f->node || (f->node->mode & S_MT) != S_DIR) return -ENOTDIR;
    U(b, cap, true); struct node *d = f->node; if (d->nops && d->nops->readdir && !f->pos) d->nops->readdir(d);
    u64 o = 0; s64 i = 0; struct node *c = d->child;
    while (c && i < f->pos - 2) c = c->next, i++;
    for (;;) {
        const char *nm = f->pos == 0 ? "." : f->pos == 1 ? ".." : c ? c->name : 0; if (!nm) break;
        struct node *n = f->pos == 0 ? d : f->pos == 1 ? (d->parent ? d->parent : d) : c;
        u64 l = strlen(nm), r = ALIGN_UP(19 + l + 1, 8); if (o + r > cap) return o ? (s64)o : -EINVAL;
        *(u64 *)(b + o) = n->ino; *(s64 *)(b + o + 8) = f->pos + 1; *(u16 *)(b + o + 16) = r; b[o + 18] = (n->mode & S_MT) >> 12; memcpy(b + o + 19, nm, l + 1);
        o += r; if (f->pos >= 2) c = c->next; f->pos++;
    }
    return o;
}
static s64 sys_make(int dfd, const char *up, u32 mode, const char *link) {
    PATH(p, up); char last[256]; s64 e; struct node *b = base_of(dfd, p, &e); if (!b) return e;
    struct node *d = path_parent(b, p, last); if (IS_ERR(d)) return (s64)d;
    struct node *o = !strcmp(last, ".") || !strcmp(last, "..") ? d : node_find(d, last); if (o) { if (o != d) node_put(o); node_put(d); return -EEXIST; }
    if (d->nops || !fs_names_left(d)) { bool r = d->nops; node_put(d); return r ? -EROFS : -ENOSPC; }
    struct node *n = node_new(d, last, mode); if (link) { n->link = kmalloc(strlen(link) + 1); strlcpy(n->link, link, strlen(link) + 1); fs_dirty(n); }
    node_put(n); node_put(d); return 0;
}
static s64 sys_unlink(int dfd, const char *up, bool dir) {
    PATH(p, up); s64 e; struct node *b = base_of(dfd, p, &e); if (!b) return e;
    struct node *n = path_lookup(b, p, false); if (IS_ERR(n)) return (s64)n;
    bool isdir = (n->mode & S_MT) == S_DIR; e = !n->parent ? -EBUSY : n->unlinked ? -ENOENT : dir && !isdir ? -ENOTDIR : !dir && isdir ? -EISDIR : isdir && n->child ? -ENOTEMPTY : n->parent->nops ? -EROFS : 0;
    if (!e) vfs_unlink(n);
    node_put(n); return e;
}
static s64 sys_rename(int d1, const char *u1, int d2, const char *u2, u32 fl) {
    PATH(a, u1); PATH(z, u2); char last[256]; s64 e; struct node *b = base_of(d1, a, &e); if (!b) return e;
    struct node *n = path_lookup(b, a, false); if (IS_ERR(n)) return (s64)n;
    b = base_of(d2, z, &e); struct node *d = b ? path_parent(b, z, last) : ERR(ENOENT); if (IS_ERR(d)) { node_put(n); return (s64)d; }
    e = 0; for (struct node *x = d; x; x = x->parent) if (x == n) e = -EINVAL;
    if (!n->parent) e = -EBUSY; else if (n->unlinked) e = -ENOENT; else if (n->parent->nops || d->nops) e = -EROFS;
    struct node *o = e ? 0 : node_find(d, last);
    if (o == n) { node_put(o); node_put(d); node_put(n); return 0; }
    if (o) { bool od = (o->mode & S_MT) == S_DIR, nd = (n->mode & S_MT) == S_DIR; if (fl & 1) e = -EEXIST; else if (od && !nd) e = -EISDIR; else if (!od && nd) e = -ENOTDIR; else if (od && o->child) e = -ENOTEMPTY; if (!e) vfs_unlink(o); node_put(o); }
    if (!e) { vfs_detach(n); vfs_attach(n, d, last); }
    node_put(d); node_put(n); return e;
}
// Only the time of the last change is kept. stamp: the wanted time in ns, or an error; LEAVE means as it was. unit: ns in the second number, 0 for whole seconds
#define LEAVE (1ll << 62)
static s64 stamp(u64 at, u32 unit) {
    if (!at) return wall_ns(); if (!user_ok((void *)at, unit ? 32 : 16, false)) return -EFAULT; s64 s = ((s64 *)at)[unit ? 2 : 1], k = unit ? ((s64 *)at)[3] : 0; if (unit == 1 && k == 0x3fffffff) return wall_ns(); if (unit == 1 && k == 0x3ffffffe) return LEAVE;
    if (k < 0 || k * unit > 999999999 || k > 999999999) return -EINVAL; return (s < 0 ? 0 : MIN(s, 4600000000ll)) * 1000000000 + k * unit;
}
static s64 sys_utime(int dir, const char *path, s64 t, u32 fl) {
    struct node *n; s64 x; if (t < 0) return t; if (!path) { struct file *q = fd_get(dir); if (!q) return -EBADF; if (!(n = q->node)) return 0; node_get(n); }
    else { PATH(s, path); n = base_of(dir, s, &x); if (!n) return x; if (!*s && !(fl & 0x1000)) return -ENOENT; n = *s ? path_lookup(n, s, !(fl & 0x100)) : (node_get(n), n); if (IS_ERR(n)) return (s64)n; }
    if (t != LEAVE) { fs_adopt(n); n->mtime = t; fs_dirty(n); fs_event_file(n, 4); } node_put(n); return 0;
}
static s64 sys_readlink(int dfd, const char *up, char *b, s64 cap) {
    PATH(p, up); s64 e; struct node *bs = base_of(dfd, p, &e); if (!bs) return e; if (cap <= 0) return -EINVAL; U(b, cap, true); char t[1024];
    { struct node *n = path_lookup(bs, p, false); if (IS_ERR(n)) return (s64)n; e = (n->mode & S_MT) == S_LNK ? 0 : -EINVAL; if (!e) strlcpy(t, n->link, sizeof t); node_put(n); if (e) return e; }
    s64 l = MIN((s64)strlen(t), cap); memcpy(b, t, l); return l;
}
// A memfd is a file without a place in the tree. Its rdev holds the seals: 1 no more seals, 2 no shrinking, 4 no growing, 8 and 16 no writing.
#define MEMFD (1u << 31)
static u32 seals(struct node *n) { return n && (n->mode & S_MT) == S_REG && n->rdev & MEMFD ? n->rdev & 0x1f : 0; }
static s64 add_seals(struct file *f, u32 a) {
    struct node *n = f->node; if (!n || (n->mode & S_MT) != S_REG || !(n->rdev & MEMFD) || a & ~0x1fu) return -EINVAL;
    if (!(f->flags & 3) || n->rdev & 1) return -EPERM;
    if (a & 8) for (struct proc *p = procs; p; p = p->next) if (p->mm) for (struct vma *v = p->mm->vmas; v; v = v->next) if (v->node == n && v->flags & MAP_SHARED && !(v->flags & MAP_RO)) return -EBUSY;
    n->rdev |= a; return 0;
}
static s64 resize(struct file *f, u64 size) {
    struct node *n = f->node; if (!n || (n->mode & S_MT) != S_REG || !(f->flags & 3) || f->flags & O_PATH || (s64)size < 0) return -EINVAL;
    if (seals(n) & (size < n->size ? 2 : size > n->size ? 4 : 0)) return -EPERM;
    node_truncate(n, size); return 0;
}
static s64 sys_fcntl(int fd, int c, u64 a) {
    struct file *f = fd_get(fd); if (!f) return -EBADF;
    switch (c) {
    case 0: case 1030: file_get(f); return fd_install(f, c != 0, a);
    case 1: return PROC->cloexec[fd];
    case 2: PROC->cloexec[fd] = a & 1; return 0;
    case 3: return f->flags;
    case 4: f->flags = (f->flags & ~(O_NONBLOCK | O_APPEND)) | (a & (O_NONBLOCK | O_APPEND)); return 0;
    case 5: case 36: U(a, 32, true); *(u16 *)a = 2; return 0;       // locks always succeed: advisory only
    case 6: case 7: case 37: case 38: return 0;
    case 1031: case 1032: return 65536;
    case 1033: return add_seals(f, a);
    case 1034: return f->node && (f->node->mode & S_MT) == S_REG && f->node->rdev & MEMFD ? (s64)seals(f->node) : -EINVAL;
    }
    return -EINVAL;
}
static s64 sys_dup2(int a, int b, u32 fl) {
    struct file *f = fd_get(a); if (!f || b < 0 || b >= 65536) return -EBADF;
    if (a == b) return b;
    if (fd_get(b)) fd_close(b);
    file_get(f); return fd_install(f, fl & O_CLOEXEC, b);
}
static s64 sys_mmap(u64 a, u64 len, u32 prot, u32 fl, int fd, u64 off) {
    struct file *f = 0; fl &= ~MAP_RO; if (!(fl & MAP_ANON)) { f = fd_get(fd); if (!f || f->flags & O_PATH) return -EBADF; if (!f->ops->mmap && !f->ops->backing && (!f->node || (f->node->mode & S_MT) != S_REG)) return -ENODEV; if ((f->flags & 3) == O_WRONLY || (fl & MAP_SHARED && prot & PROT_WRITE && !(f->flags & 3))) return -EACCES;
        if (fl & MAP_SHARED && (!(f->flags & 3) || seals(f->node) & 0x18)) { if (prot & PROT_WRITE) return -EPERM; fl |= MAP_RO; } }     // mprotect() must not make it writable later
    struct node *n = f && !f->ops->mmap ? f->node : 0; if (f && f->ops->backing && !(n = f->ops->backing(f, &off, ALIGN_UP(len, PAGE)))) return -EINVAL;
    return vm_map(PROC->mm, a, len, prot, (fl & 3) == 3 ? (fl & ~2u) : fl, f, n, f ? off : 0);
}
static s64 sys_brk(u64 a) {
    struct mm *m = PROC->mm; if (a < m->brk0) return m->brk;
    u64 o = ALIGN_UP(m->brk, PAGE), n = ALIGN_UP(a, PAGE);
    if (n > o) { if (vm_map(m, o, n - o, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NOREPLACE, 0, 0, 0) < 0) return m->brk; } else if (n < o) vm_unmap(m, n, o - n);
    return m->brk = a;
}
struct msghdr { void *name; u32 namelen, p0; struct iov *iov; u64 iovlen; u8 *ctl; u64 ctllen; int flags, p1; };
static s64 sys_sendmsg(struct file *f, u64 um, int fl) {
    U(um, sizeof(struct msghdr), false); struct msghdr mc = *(struct msghdr *)um, *m = &mc;
    struct file *fds[16]; int nf = 0;
    if (m->ctl && m->ctllen) { U(m->ctl, m->ctllen, false); for (u64 o = 0; o + 16 <= m->ctllen;) { u64 l = *(u64 *)(m->ctl + o); int *h = (int *)(m->ctl + o + 8); if (l < 16 || l > m->ctllen - o) break; if (h[0] == 1 && h[1] == 1) for (u64 k = 0; k < (l - 16) / 4 && nf < 16; k++) { if (!(fds[nf] = fd_get(h[2 + k]))) return -EBADF; nf++; } o += ALIGN_UP(l, 8); } }
    struct iov few[8], *v = iov_copy((u64)m->iov, m->iovlen, few); if (IS_ERR(v)) return (s64)v;
    s64 r = 0; for (u64 i = 0; i < m->iovlen; i++) if (!user_ok(v[i].base, v[i].len, false)) r = -EFAULT;
    if (!r) r = us_send(f, v, m->iovlen, fds, nf, fl);
    iov_free(v, few); return r;
}
static s64 sys_recvmsg(struct file *f, struct msghdr *um, int fl) {
    U(um, sizeof *um, true); struct msghdr mc = *um, *m = &mc;
    struct file *fds[16]; int nf = m->ctl && m->ctllen >= 20 ? MIN(16, (int)((m->ctllen - 16) / 4)) : 0; if (nf) U(m->ctl, m->ctllen, true);
    struct iov few[8], *v = iov_copy((u64)m->iov, m->iovlen, few); if (IS_ERR(v)) return (s64)v;
    s64 r = 0; for (u64 i = 0; i < m->iovlen; i++) if (!user_ok(v[i].base, v[i].len, true)) r = -EFAULT;
    if (!r) r = us_recv(f, v, m->iovlen, fds, &nf, fl & 0x40, fl & 2);
    iov_free(v, few); if (r < 0) return r;
    um->flags = 0; um->namelen = 0;
    if (nf) { *(u64 *)m->ctl = 16 + nf * 4; int *h = (int *)(m->ctl + 8); h[0] = h[1] = 1; for (int i = 0; i < nf; i++) h[2 + i] = fd_install(fds[i], fl & 0x40000000, 0); um->ctllen = 16 + nf * 4; } else um->ctllen = 0;
    return r;
}
static s64 unix_path(void *a, u32 len, char *out) { U(a, len, false); if (len < 4 || *(u16 *)a != 1) return -EINVAL; u32 l = MIN(len - 2, 107); memcpy(out, (u8 *)a + 2, l); out[l] = 0; return 0; }
static s64 sys_socket(int nr, struct regs *r);
static s64 sys_mmsg(struct regs *r) {                               // recvmmsg and sendmmsg: several messages in one call. An error counts only when nothing went before it
    bool in = r->rax == 299; u64 n = MIN((u32)r->rdx, 1024u), done = 0; u32 fl = r->r10; struct regs one = *r;
    for (; done < n; done++) { u64 at = r->rsi + done * 64; if (!user_ok((void *)at, 64, true)) return done ? (s64)done : -EFAULT; one.rsi = at; one.rdx = (fl & ~0x10000u) | (in && done && fl & 0x10000 ? 0x40 : 0); s64 e = sys_socket(in ? 47 : 46, &one); if (e < 0) return done ? (s64)done : e; *(u32 *)(at + 56) = e; breathe(); }     // 0x10000: wait for the first only
    return done;
}
static s64 sys_socket(int nr, struct regs *r) {
    u64 a = r->rdi, b = r->rsi, c = r->rdx, d = r->r10;
    if (nr == 41) return a == 1 ? us_create(b) : inet_syscall(nr, r, 0);
    if (nr == 53) { U(d, 8, true); return a == 1 ? us_pair(b, (int *)d) : -EAFNOSUPPORT; }
    struct file *f = fd_get(a); if (!f) return -EBADF;
    if (f->ops != &us_ops) return inet_syscall(nr, r, f);
    char p[108]; s64 e;
    switch (nr) {
    case 42: return (e = unix_path((void *)b, c, p)) ? e : us_connect(f, p);
    case 49: return (e = unix_path((void *)b, c, p)) ? e : us_bind(f, p);
    case 50: return us_listen(f);
    case 43: case 288: if (b) { U(b, 2, true); U(c, 4, true); *(u16 *)b = 1; *(u32 *)c = 2; } return us_accept(f, nr == 288 ? d : 0);
    case 44: { U(b, c, false); struct iov v = {(u8 *)b, c}; return us_send(f, &v, 1, 0, 0, d); }
    case 45: { U(b, c, true); struct iov v = {(u8 *)b, c}; return us_recv(f, &v, 1, 0, 0, d & 0x40, d & 2); }
    case 46: return sys_sendmsg(f, b, c);
    case 47: return sys_recvmsg(f, (void *)b, c);
    case 48: return us_shutdown(f, b);
    case 51: case 52: U(c, 4, true); U(b, 2, true); *(u16 *)b = 1; *(u32 *)c = 2; return 0;
    case 54: return 0;
    case 55: { U(r->r8, 4, true); u32 *o = (u32 *)d, l = *(volatile u32 *)r->r8; U(d, l, true); if (c == 17 && l >= 12) { o[0] = us_peerpid(f); o[1] = PROC->ns.user->id[0].in; o[2] = PROC->ns.user->id[1].in; *(u32 *)r->r8 = 12; } else if (l >= 4) { *o = c == 3 ? 1 : c == 7 || c == 8 ? 262144 : 0; *(u32 *)r->r8 = 4; } return 0; }
    }
    return -EOPNOTSUPP;
}
static s64 sys_uname(char *u) {
    U(u, 390, true); memset(u, 0, 390); struct node *h = path_lookup(root, "etc/hostname", true); char hn[65] = "congos";
    if (!IS_ERR(h)) { s64 l = node_read(h, hn, 64, 0); if (l > 0) { hn[l] = 0; char *nl = strchr(hn, '\n'); if (nl) *nl = 0; } node_put(h); }
    strlcpy(u, "Linux", 65); strlcpy(u + 65, hn, 65); strlcpy(u + 130, "6.6.0-congos", 65); strlcpy(u + 195, "CongOS", 65); strlcpy(u + 260, "x86_64", 65); return 0;   // programs test for the ABI name
}
static bool shielded(struct proc *p, int s) { return p == p->ns.pid->init && p->ns.pid == PROC->ns.pid && (s == SIGKILL || s == SIGSTOP); }   // nobody inside a namespace can stop its first process
static s64 sys_kill(int pid, int s) {
    if (s < 0 || s > 64) return -EINVAL;
    int n = 0, g = pid < -1 ? pid_real(-pid) : PROC->pgid;
    for (struct proc *p = procs; p; p = p->next) if (pid_seen(p) && (pid > 0 ? p->pid == pid_real(pid) : pid == -1 ? pid_seen(p) != 1 && p != PROC : p->pgid == g)) { n++; if (s && !shielded(p, s)) sig_send(p, s); }
    return n ? 0 : -ESRCH;
}
static s64 sleep_until(u64 dl, u64 *rem) {
    while (now_ns() < dl) { if (sig_pending()) { if (rem && user_ok(rem, 16, true)) { u64 n = now_ns(); ns_ts(dl > n ? dl - n : 0, rem); } return -EINTR; } wait_on(0, dl); }
    return 0;
}
static u64 thread_time(void) { u64 t = PROC->utime; for (struct thread *k = PROC->threads; k; k = k->sibling) t += k->utime; return t + now_ns() - cur->ran; }
static s64 sys_clock(int id, u64 *t) { U(t, 16, true); ns_ts(id == 0 || id == 5 ? wall_ns() : id == 2 || id == 3 ? thread_time() : now_ns(), t); return 0; }

static s64 sys(struct regs *r) {
    mem_balance();
    u64 a = r->rdi, b = r->rsi, c = r->rdx, d = r->r10, e = r->r8, f = r->r9; struct proc *p = PROC; struct thread *t = cur; s64 x;
    switch (r->rax) {
    case 0: { struct file *q = fd_get(a); return rw(q, (void *)b, c, q ? &q->pos : 0, false); }
    case 1: { struct file *q = fd_get(a); return rw(q, (void *)b, c, q ? &q->pos : 0, true); }
    case 2: d = c; c = b; b = a; a = -100; // fallthrough
    case 257: { PATH(s, b); struct node *n = base_of(a, s, &x); if (!n) return x; struct file *q = file_open(n, s, c, d & ~p->fs->umask); return IS_ERR(q) ? (s64)q : fd_install(q, c & O_CLOEXEC, 0); }
    case 3: return fd_close(a);
    case 4: return sys_stat(-100, (void *)a, (void *)b, 0, 0);
    case 5: { struct file *q = fd_get(a); if (!q) return -EBADF; U(b, sizeof(struct kstat), true); fill_stat(q->node, q, (void *)b); return 0; }
    case 6: return sys_stat(-100, (void *)a, (void *)b, 0x100, 0);
    case 262: return sys_stat(a, (void *)b, (void *)c, d, 0);
    case 332: return sys_stat(a, (void *)b, (void *)e, c, 1);
    case 7: U(a, b * 8, true); return do_poll((void *)a, b, deadline_ms(c));
    case 271: case 281: case 441: {                                           // ppoll, epoll_pwait: temporary signal mask
        u64 dl, sm = r->rax == 271 ? d : e; if (r->rax == 271) { U(a, b * 8, true); dl = 0; if (c) { U(c, 16, false); dl = ts_ns((u64 *)c); dl = dl ? now_ns() + dl : 1; } } else if (r->rax == 441) { dl = 0; if (d) { U(d, 16, false); dl = ts_ns((u64 *)d); dl = dl ? now_ns() + dl : 1; } } else dl = deadline_ms(d);
        if (sm) { U(sm, 8, false); t->saved_mask = t->sigmask; t->restore_mask = true; t->sigmask = *(u64 *)sm; }
        return r->rax == 271 ? do_poll((void *)a, b, dl) : ep_wait(a, (void *)b, c, dl);
    }
    case 23: case 270: { u64 dl = 0; if (r->rax == 270 && f) { U(f, 16, false); u64 sm = *(volatile u64 *)f; if (sm) { U(sm, 8, false); t->saved_mask = t->sigmask; t->restore_mask = true; t->sigmask = *(u64 *)sm; } }      // the signals to let in while waiting
        if (e) { U(e, 16, r->rax == 23); dl = r->rax == 23 ? ((u64 *)e)[0] * 1000000000 + ((u64 *)e)[1] * 1000 : ts_ns((u64 *)e); dl = dl ? now_ns() + dl : 1; } return do_select(a, (void *)b, (void *)c, (void *)d, dl); }
    case 8: { struct file *q = fd_get(a); if (!q) return -EBADF; if (!q->node || (q->node->mode & S_MT) == S_CHR) return -ESPIPE; s64 o = b + (c == 1 ? q->pos : c == 2 ? (s64)q->node->size : 0); if (c > 2 || o < 0) return -EINVAL; return q->pos = o; }
    case 9: mm_lock(p->mm); x = sys_mmap(a, b, c, d, e, f); mm_unlock(p->mm); return x;
    case 10: mm_lock(p->mm); x = vm_protect(p->mm, a, b, c); mm_unlock(p->mm); return x;
    case 11: mm_lock(p->mm); x = vm_unmap(p->mm, a, b); mm_unlock(p->mm); return x;
    case 12: mm_lock(p->mm); x = sys_brk(a); mm_unlock(p->mm); return x;
    case 25: mm_lock(p->mm); x = vm_remap(p->mm, a, b, c, d, e); mm_unlock(p->mm); return x;
    case 26: case 149: case 150: case 151: case 152: case 325: return 0;
    case 27: { if (a & 0xfff || a >= USER_TOP || b > USER_TOP - a) return -EINVAL; u64 k = ALIGN_UP(b, PAGE) >> 12; U(c, k, true); for (u64 i = 0; i < k; i++) { if (!user_ok((void *)(a + i * PAGE), 1, false) && !vm_mapped(p->mm, a + i * PAGE)) return -ENOMEM; u64 *t_ = pte_get(P2V(p->mm->cr3), a + i * PAGE, false); ((u8 *)c)[i] = t_ && *t_ & PTE_P; } return 0; }
    case 28: mm_lock(p->mm); x = vm_advise(p->mm, a, b, c); mm_unlock(p->mm); return x;
    case 13: if (a < 1 || a > 64 || (b && (a == SIGKILL || a == SIGSTOP))) return -EINVAL; if (c) { U(c, 32, true); } struct sigact old = p->sig[a - 1]; if (b) { U(b, 32, false); p->sig[a - 1] = *(struct sigact *)b; } if (c) *(struct sigact *)c = old; return 0;
    case 14: { u64 o = t->sigmask; if (b) { U(b, 8, false); u64 m = *(u64 *)b; t->sigmask = a == 0 ? o | m : a == 1 ? o & ~m : m; } if (c) { U(c, 8, true); *(u64 *)c = o; } return 0; }
    case 15: return sig_return(r);
    case 127: U(a, 8, true); *(u64 *)a = (t->sigpend | p->sigpend) & t->sigmask; return 0;
    case 130: U(a, 8, false); t->saved_mask = t->sigmask; t->restore_mask = true; t->sigmask = *(u64 *)a; while (!sig_pending()) wait_on(0, 0); return -EINTR;
    case 128: {                                                     // rt_sigtimedwait
        U(a, 8, false); u64 set = *(u64 *)a, dl = 0; if (c) { U(c, 16, false); dl = now_ns() + ts_ns((u64 *)c); }
        for (;;) { u64 h = (t->sigpend | p->sigpend) & set; if (h) { int s = __builtin_ctzll(h) + 1; t->sigpend &= ~(1ull << (s - 1)); p->sigpend &= ~(1ull << (s - 1)); if (b) { U(b, 128, true); memset((void *)b, 0, 128); *(int *)b = s; } return s; } if (dl && now_ns() >= dl) return -EAGAIN; if (sig_pending()) return -EINTR; u64 om = t->sigmask; t->sigmask &= ~set; wait_on(0, dl); t->sigmask = om; }
    }
    case 131: if (b) { U(b, 24, true); ((u64 *)b)[0] = t->alt_sp; ((u64 *)b)[1] = t->alt_flags; ((u64 *)b)[2] = t->alt_size; } if (a) { U(a, 24, false); t->alt_sp = ((u64 *)a)[0]; t->alt_flags = ((u32 *)a)[2] & 2; t->alt_size = t->alt_flags & 2 ? 0 : ((u64 *)a)[2]; } return 0;
    case 16: { struct file *q = fd_get(a); if (!q) return -EBADF; if (b == 0x5421) { U(c, 4, false); q->flags = *(int *)c ? q->flags | O_NONBLOCK : q->flags & ~O_NONBLOCK; return 0; } if (b == 0x5451 || b == 0x5450) { p->cloexec[a] = b == 0x5451; return 0; } return q->ops->ioctl ? q->ops->ioctl(q, b, c) : -ENOTTY; }
    case 17: case 18: { struct file *q = fd_get(a); s64 o = d; if (!q) return -EBADF; if (!q->node) return -ESPIPE; return rw(q, (void *)b, c, &o, r->rax == 18); }
    case 19: case 20: { struct file *q = fd_get(a); return rwv(q, b, c, q ? &q->pos : 0, r->rax == 20); }
    case 295: case 296: case 327: case 328: { s64 o = d; struct file *q = fd_get(a); return rwv(q, b, c, o == -1 && q ? &q->pos : &o, r->rax == 296 || r->rax == 328); }
    case 21: d = b; b = a; a = -100; c = d; d = 0; // fallthrough
    case 269: case 439: { PATH(s, b); struct node *n = base_of(a, s, &x); if (!n) return x; n = path_lookup(n, s, true); if (IS_ERR(n)) return (s64)n; x = c & 1 && !(n->mode & 0111) ? -EACCES : 0; node_put(n); return x; }
    case 22: U(a, 8, true); return pipe_create((int *)a, 0);
    case 293: U(a, 8, true); return pipe_create((int *)a, b);
    case 24: this_cpu()->need_resched = true; return 0;
    case 32: { struct file *q = fd_get(a); if (!q) return -EBADF; file_get(q); return fd_install(q, false, 0); }
    case 33: return sys_dup2(a, b, 0);
    case 292: return a == b ? -EINVAL : sys_dup2(a, b, c);
    case 34: while (!sig_pending()) wait_on(0, 0); return -EINTR;
    case 35: U(a, 16, false); return sleep_until(now_ns() + ts_ns((u64 *)a), (void *)b);
    case 230: U(c, 16, false); return sleep_until(b & 1 ? (a == 0 ? ts_ns((u64 *)c) - (wall_ns() - now_ns()) : ts_ns((u64 *)c)) : now_ns() + ts_ns((u64 *)c), b & 1 ? 0 : (void *)d);
    case 37: { u64 n = now_ns(), l = p->alarm_at > n ? (p->alarm_at - n + 999999999) / 1000000000 : 0; p->alarm_at = a ? n + a * 1000000000 : 0; p->alarm_every = 0; timers_kick(); return l; }
    case 38: if (a) return -EINVAL; U(b, 32, false); if (c) { U(c, 32, true); memset((void *)c, 0, 32); } { u64 *v = (void *)b, w = v[2] * 1000000000 + v[3] * 1000; p->alarm_at = w ? now_ns() + w : 0; p->alarm_every = v[0] * 1000000000 + v[1] * 1000; } timers_kick(); return 0;
    case 36: U(b, 32, true); memset((void *)b, 0, 32); return 0;
    case 39: return pid_num(p->pid);
    case 186: return pid_num(t->tid);
    case 110: return pid_seen(p->parent);
    case 41: case 42: case 43: case 44: case 45: case 46: case 47: case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55: case 288: return sys_socket(r->rax, r);
    case 299: case 307: return sys_mmsg(r);
    case 56: return do_clone(r, a & ~0xffull, b, (void *)c, (void *)d, e, a & 0xff);
    case 57: return do_clone(r, 0, 0, 0, 0, 0, SIGCHLD);
    case 58: return do_clone(r, 0x4100, 0, 0, 0, 0, SIGCHLD);
    case 435: { U(a, 64, false); u64 v[8]; memcpy(v, (void *)a, 64); if (v[0] & 0xfffffffe00001000 || v[4] > 64) return -EINVAL; return do_clone(r, v[0], v[5] ? v[5] + v[6] : 0, (void *)v[3], (void *)v[2], v[7], v[4]); }
    case 59: { PATH(s, a); return proc_exec(r, s, (void *)b, (void *)c); }
    case 60: do_exit((a & 0xff) << 8, false);
    case 231: do_exit((a & 0xff) << 8, true);
    case 61: if (d && user_ok((void *)d, 144, true)) memset((void *)d, 0, 144); return do_wait(a, (void *)b, c);
    case 247: {                                                     // waitid
        if (c) U(c, 128, true); int who = a == 0 ? -1 : a == 1 ? pid_real(b) : a == 2 ? b ? -pid_real(b) : -p->pgid : 0; if (!who) return -EINVAL; bool peek = d & 0x1000000;
        for (;;) { struct proc *z = 0; bool any = false; for (struct proc *q = procs; q; q = q->next) if (q->parent == p && (who == -1 || q->pid == who || (who < -1 && q->pgid == -who))) { any = true; if (q->zombie) { z = q; break; } } if (!any) return -ECHILD;
            if (z || d & 1) { if (c) { int *i = (int *)c; memset(i, 0, 128); if (z) { i[0] = SIGCHLD; i[2] = z->exit_code & 127 ? 2 : 1; i[4] = pid_num(z->pid); i[6] = z->exit_code & 127 ? z->exit_code & 127 : z->exit_code >> 8 & 255; } } if (z && !peek) do_wait(pid_num(z->pid), 0, 1); return 0; }
            if (sig_pending()) return -ERESTART; wait_on(&p->childq.w, 0); }
    }
    case 125: return sys_capget((void *)a, (void *)b);
    case 126: return sys_capset((void *)a, (void *)b);
    case 161: { PATH(s, a); struct node *n = path_lookup(p->fs->cwd, s, true); if (IS_ERR(n)) return (s64)n; x = (n->mode & S_MT) != S_DIR ? -ENOTDIR : !has_cap(p->ns.user, CAP_SYS_CHROOT) ? -EPERM : 0; if (x) { node_put(n); return x; } node_put(p->fs->root); p->fs->root = n; return 0; }
    case 272: return sys_unshare(a);
    case 252: return 0x4000;                                        // I/O priority: the usual one
    case 251: return 0;
    case 317: return sys_seccomp(a, b, c);
    case 239: return -EPERM;                                        // no NUMA policies
    case 62: return sys_kill(a, b);
    case 200: c = b; b = a; // fallthrough
    case 234: { struct thread *o = thread_seen(b); if (!o || (r->rax == 234 && pid_num(o->proc->pid) != (int)a)) return -ESRCH; if (c > 64) return -EINVAL; if (c && !shielded(o->proc, c)) sig_send_thread(o, c); return 0; }
    case 63: return sys_uname((void *)a);
    case 72: return sys_fcntl(a, b, c);
    case 74: case 75: case 162: case 277: case 306: return fs_sync();
    case 73: case 221: return 0;
    case 76: { PATH(s, a); struct node *n = path_lookup(p->fs->cwd, s, true); if (IS_ERR(n)) return (s64)n; node_truncate(n, b); node_put(n); return 0; }
    case 77: { struct file *q = fd_get(a); return q ? resize(q, b) : -EBADF; }
    case 285: { struct file *q = fd_get(a); if (!q || !q->node || !(q->flags & 3)) return -EBADF; if (!b && q->node->size < c + d) { if ((s64)(c + d) < 0) return -EFBIG; if (seals(q->node) & 4) return -EPERM; q->node->size = c + d; fs_dirty(q->node); } return 0; }
    case 217: return sys_getdents(fd_get(a), (void *)b, c);
    case 79: U(a, b, true); x = node_path(p->fs->cwd, (void *)a, b); return x < 0 ? x : x + 1;
    case 80: { PATH(s, a); struct node *n = path_lookup(p->fs->cwd, s, true); if (IS_ERR(n)) return (s64)n; if ((n->mode & S_MT) != S_DIR) { node_put(n); return -ENOTDIR; } node_put(p->fs->cwd); p->fs->cwd = n; return 0; }
    case 81: { struct file *q = fd_get(a); if (!q) return -EBADF; if (!q->node || (q->node->mode & S_MT) != S_DIR) return -ENOTDIR; node_get(q->node); node_put(p->fs->cwd); p->fs->cwd = q->node; return 0; }
    case 82: return sys_rename(-100, (void *)a, -100, (void *)b, 0);
    case 264: return sys_rename(a, (void *)b, c, (void *)d, 0);
    case 316: return sys_rename(a, (void *)b, c, (void *)d, e);
    case 83: return sys_make(-100, (void *)a, S_DIR | (b & 0777 & ~p->fs->umask), 0);
    case 258: return sys_make(a, (void *)b, S_DIR | (c & 0777 & ~p->fs->umask), 0);
    case 84: return sys_unlink(-100, (void *)a, true);
    case 87: return sys_unlink(-100, (void *)a, false);
    case 263: return sys_unlink(a, (void *)b, c & 0x200);
    case 88: { PATH(s, a); return sys_make(-100, (void *)b, S_LNK | 0777, s); }
    case 266: { PATH(s, a); return sys_make(b, (void *)c, S_LNK | 0777, s); }
    case 89: return sys_readlink(-100, (void *)a, (void *)b, c);
    case 267: return sys_readlink(a, (void *)b, (void *)c, d);
    case 90: c = b; b = a; a = -100; // fallthrough
    case 268: { PATH(s, b); struct node *n = base_of(a, s, &x); if (!n) return x; n = path_lookup(n, s, true); if (IS_ERR(n)) return (s64)n; fs_adopt(n); n->mode = (n->mode & S_MT) | (c & 07777); fs_dirty(n); node_put(n); return 0; }
    case 91: { struct file *q = fd_get(a); if (!q) return -EBADF; if (q->node) { fs_adopt(q->node); q->node->mode = (q->node->mode & S_MT) | (b & 07777); fs_dirty(q->node); } return 0; }
    case 92: case 93: case 94: case 260: return 0;                  // single-user system
    case 132: return sys_utime(-100, (void *)a, stamp(b, 0), 0); case 235: return sys_utime(-100, (void *)a, stamp(b, 1000), 0); case 261: return sys_utime(a, (void *)b, stamp(c, 1000), 0); case 280: return sys_utime(a, (void *)b, stamp(c, 1), d);
    case 105: case 106: b = a; // fallthrough
    case 113: case 114: c = r->rax < 113 ? b : ~0u; // fallthrough
    case 117: case 119: { u32 me = p->ns.user->id[r->rax == 106 || r->rax == 114 || r->rax == 119].in; return ((u32)a == me || a == ~0u || r->rax < 113) && ((u32)b == me || (u32)b == ~0u) && ((u32)c == me || (u32)c == ~0u) ? 0 : -EINVAL; }    // there is nobody else to become
    case 116: return p->ns.user->nogroups ? -EPERM : 0;
    case 95: x = p->fs->umask; p->fs->umask = a & 0777; return x;
    case 96: if (a) { U(a, 16, true); u64 w = wall_ns(); ((u64 *)a)[0] = w / 1000000000; ((u64 *)a)[1] = w % 1000000000 / 1000; } return 0;
    case 201: x = wall_ns() / 1000000000; if (a) { U(a, 8, true); *(s64 *)a = x; } return x;
    case 97: d = b; c = 0; b = a; a = 0; // fallthrough
    case 302: if (d) { U(d, 16, true); u64 *v = (void *)d; v[0] = v[1] = ~0ull; if (b == 3) v[0] = p->rlim_stack; if (b == 7) v[0] = v[1] = 65536; if (b == 4) v[0] = 0; } return 0;
    case 98: U(b, 144, true); memset((void *)b, 0, 144); { u64 u = thread_time(); ((u64 *)b)[0] = u / 1000000000; ((u64 *)b)[1] = u % 1000000000 / 1000; } return 0;
    case 99: { U(a, 112, true); u64 *v = (void *)a; memset(v, 0, 112); v[0] = now_ns() / 1000000000; v[4] = mem_total; v[5] = mem_free; ((u32 *)v)[26] = 1; return 0; }
    case 100: if (a) { U(a, 32, true); memset((void *)a, 0, 32); } return now_ns() / 10000000;
    case 102: case 107: return p->ns.user->id[0].in;
    case 104: case 108: return p->ns.user->id[1].in;
    case 118: case 120: U(a, 4, true); U(b, 4, true); U(c, 4, true); *(u32 *)a = *(u32 *)b = *(u32 *)c = p->ns.user->id[r->rax == 120].in; return 0;
    case 115: return 0;
    case 109: { struct proc *q = a ? proc_seen(a) : p; if (!q) return -ESRCH; int g = b ? pid_real(b) : q->pid; if (g != q->pid && p->ns.pid->level) { struct proc *k = procs; while (k && (k->pgid != g || !pid_seen(k))) k = k->next; if (!k) return -EPERM; } q->pgid = g; return 0; }
    case 111: return pid_num(p->pgid);
    case 121: { struct proc *q = a ? proc_seen(a) : p; return q ? pid_num(q->pgid) : -ESRCH; }
    case 124: { struct proc *q = a ? proc_seen(a) : p; return q ? pid_num(q->sid) : -ESRCH; }
    case 112: if (p->pgid == p->pid) return -EPERM; p->sid = p->pgid = p->pid; p->tty = 0; return pid_num(p->pid);
    case 137: case 138: if (r->rax == 137) { U(b, 120, true); } else U(b, 120, true); { u64 *v = (void *)b; memset(v, 0, 120); v[0] = 0x858458f6; v[1] = 4096; fs_stat(&v[2], &v[3]); if (!v[2]) { v[2] = mem_total >> 12; v[3] = mem_free >> 12; } v[4] = v[3]; v[8] = 255; } return 0;
    case 140: { struct proc *q = b ? proc_seen(b) : p; return !q ? -ESRCH : q->cls == 0 ? 40 : q->cls == 1 ? 25 : 20; }
    case 141: { struct proc *q = b ? proc_seen(b) : p; if (!q) return -ESRCH; if (p->cls) return 0; void set_class(struct proc *, int); set_class(q, (int)c <= -20 ? 0 : (int)c < 0 ? 1 : 2); return 0; }   // only the desktop decides who is important
    case 142: case 144: case 203: return 0;
    case 143: U(b, 4, true); *(int *)b = 0; return 0;
    case 145: case 146: case 147: return 0;
    case 204: { u64 n = MIN(b, 128); U(c, n, true); memset((void *)c, 0, n); for (u32 i = 0; i < ncpu && i < n * 8; i++) ((u8 *)c)[i / 8] |= 1 << (i & 7); return MIN(n, 8); }
    case 157: return sys_prctl(a, b, c, d, e);
    case 158: if (a == 0x1002) { if (b >= USER_TOP) return -EPERM; wrmsr(0xc0000100, b); return 0; } if (a == 0x1001) { if (b >= USER_TOP) return -EPERM; wrmsr(0xc0000102, b); return 0; } if (a == 0x1003) { U(b, 8, true); *(u64 *)b = rdmsr(0xc0000100); return 0; } return -EINVAL;
    case 169: if (!has_cap(ns0.user, CAP_SYS_BOOT)) return -EPERM; if (c == 0x4321fedc || c == 0x1234567) { void devices_stop(void); devices_stop(); } if (c == 0x4321fedc) power_off(); if (c == 0x1234567) power_reset(); if (c == 0xd000fce2) return power_sleep(); return 0;
    case 320: return has_cap(ns0.user, CAP_SYS_BOOT) ? sys_handover(a, b) : -EPERM;      // like kexec_file_load, but it starts at once
    case 202: return do_futex((void *)a, b, c, d, (void *)e, f);
    case 218: t->clear_tid = a; return pid_num(t->tid);
    case 273: t->robust = a; return 0;
    case 228: return sys_clock(a, (void *)b);
    case 229: if (b) { U(b, 16, true); ((u64 *)b)[0] = 0; ((u64 *)b)[1] = 1; } return 0;
    case 213: case 291: return ep_create(r->rax == 291 ? a : 0);
    case 233: return ep_ctl(a, b, c, (void *)d);
    case 232: return ep_wait(a, (void *)b, c, deadline_ms(d));
    case 284: return evfd_create(a, 0);
    case 290: return evfd_create(a, b);
    case 283: return tfd_create(a, b);
    case 286: return tfd_time(a, true, b, (void *)c, (void *)d);
    case 287: return tfd_time(a, false, 0, 0, (void *)b);
    case 318: U(a, b, true); rng_bytes((void *)a, MIN(b, 1ull << 25)); return MIN(b, 1ull << 25);
    case 312: { if (c) return -EINVAL; struct proc *x1 = proc_seen(a), *x2 = proc_seen(b); if (!x1 || !x2) return -ESRCH; if (!may_inspect(x1) || !may_inspect(x2)) return -EPERM; if (d >= (u64)x1->nfds || e >= (u64)x2->nfds || !x1->fds[d] || !x2->fds[e]) return -EBADF; return x1->fds[d] == x2->fds[e] ? 0 : x1->fds[d] < x2->fds[e] ? 1 : 2; }      // kcmp: do two descriptors mean the same open file?
    case 319: { PATH(s, a); struct node *n = node_new(0, s, S_REG | 0700); struct node *tmp = n; n->rdev = MEMFD | !(b & 2); n->vol = true; struct file *q = file_new(0, 0, O_RDWR); extern const struct fops *reg_fops(void); q->ops = reg_fops(); q->node = tmp; return fd_install(q, b & 1, 0); }
    case 324: if (a == 0) return 0; tlb_shootdown(p->mm->cr3); return 0;   // the IPI serialises every running thread
    case 436: for (u64 i = a; i <= b && i < (u64)p->nfds; i++) if (p->fds[i]) { if (c & 4) p->cloexec[i] = 1; else fd_close(i); } return 0;
    case 86: case 265: return -EPERM;                               // no hard links: programs then copy or rename
    case 253: return inotify_create(0);
    case 294: return inotify_create(a);
    case 254: { PATH(s, b); return inotify_add(a, s, c); }
    case 255: return inotify_rm(a, b);
    case 434: return -ENOSYS;                                       // pidfd_open: callers fall back to SIGCHLD
    case 40: case 326: case 275: case 276: return -EINVAL;          // sendfile & co.: callers fall back to read/write
    }
    static u64 seen[8]; if (r->rax < 512 && !(seen[r->rax / 64] >> (r->rax & 63) & 1)) { seen[r->rax / 64] |= 1ull << (r->rax & 63); kprintf("%s: unimplemented syscall %lu\n", p->name, r->rax); }
    return -ENOSYS;
}
void user_return(struct regs *);
bool syscall_dispatch(struct regs *r) {
    struct filter *sec = cur->sec; u32 v = __builtin_expect(!sec, 1) ? SEC_ALLOW : sec_check(sec, r);
    if (v == SEC_ALLOW && r->rax == 228 && r->rdi <= 7 && r->rdi != 2 && r->rdi != 3) {   // clock_gettime without the lock
        u64 *t = (void *)r->rsi, *e; if (r->rsi < USER_TOP - 16 && !(r->rsi & 7) && (r->rsi & 0xfff) <= 0xff0 && (e = pte_get(P2V(read_cr3() & PTE_ADDR), r->rsi, false)) && (*e & 7) == 7) { ns_ts(r->rdi == 0 || r->rdi == 5 ? wall_ns() : now_ns(), t); r->rax = 0; return true; }
    }
    kernel_lock(!cur->cls); if (this_cpu()->need_resched && cur->cls) schedule();
    cur->call[0] = r->rax; cur->call[1] = r->rdi; cur->call[2] = r->rsi; cur->call[3] = r->rdx; cur->call[4] = r->r10; cur->since = now_ns();
    if (v == SEC_ALLOW || sec_act(r, v)) r->rax = sys(r);
    cur->since = 0;
    user_return(r); kernel_unlock();
    return r->rcx == r->rip && r->r11 == r->rflags && r->rip < USER_TOP;
}
