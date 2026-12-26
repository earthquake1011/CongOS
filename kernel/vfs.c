// In-memory tree of nodes with a per-node page cache. Disk file systems plug in through struct nops.
#include "os.h"
struct node *root, *devdir; static u64 next_ino = 1;
void ev_wake(struct evq *q) { wake_all(&q->w); for (struct pollent *e = q->ents, *n; e; e = n) { n = e->next; e->fn(e); } }
void ev_add(struct evq *q, struct pollent *e) { if (!e) return; e->q = q; e->next = q->ents; q->ents = e; }
void ev_del(struct pollent *e) { if (!e->q) return; for (struct pollent **p = &e->q->ents; *p; p = &(*p)->next) if (*p == e) { *p = e->next; break; } e->q = 0; }

struct node *node_new(struct node *dir, const char *name, u32 mode) {
    struct node *n = kzalloc(sizeof *n); size_t l = strlen(name) + 1;
    n->name = kmalloc(l); memcpy(n->name, name, l);
    n->mode = mode; n->ino = next_ino++; n->nlink = 1; n->mtime = wall_ns(); n->refs = 1;
    if (dir) { n->parent = dir; n->next = dir->child; dir->child = n; n->refs++; dir->mtime = n->mtime; n->vol = dir->vol; fs_dirty(n); fs_event(dir, 0x100 | ((mode & S_MT) == S_DIR ? 0x40000000 : 0), n->name); }   // the tree holds one reference
    return n;                                                       // the caller holds another
}
void node_get(struct node *n) { n->refs++; }
void node_put(struct node *n) {
    while (n && !--n->refs) {
        if (n->nops && n->nops->evict) n->nops->evict(n);
        for (u64 i = 0; i < n->npages; i++) if (n->pages[i]) page_unref(V2P(n->pages[i]));
        struct node *up = n->unlinked ? n->parent : 0; fs_evict(n); kfree(n->pages); kfree(n->link); kfree(n->name); kfree(n); n = up;      // see vfs_unlink
    }
}
static void detach(struct node *n) { for (struct node **p = &n->parent->child; *p; p = &(*p)->next) if (*p == n) { *p = n->next; break; } }
struct node *node_find(struct node *d, const char *name) {
    if (d->nops && d->nops->lookup) return d->nops->lookup(d, name);
    for (struct node *c = d->child; c; c = c->next) if (!strcmp(c->name, name)) { c->refs++; return c; }
    return 0;
}
static struct node *top(void) { return cur && PROC && PROC->fs ? PROC->fs->root : root; }                 // what "/" means to the caller, see chroot
static bool under(struct node *n, struct node *t) { for (; n; n = n->parent) if (n == t) return true; return false; }
static struct node *walk(struct node *base, const char *p, bool follow, char *last, int depth) {
    struct node *n = *p == '/' || !base ? top() : base; node_get(n);
    char part[256];
    for (;;) {
        while (*p == '/') p++;
        if (!*p) { if (last) { node_put(n); return ERR(EEXIST); } return n; }
        int l = 0; while (p[l] && p[l] != '/') { if (l > 254) { node_put(n); return ERR(ENAMETOOLONG); } part[l] = p[l]; l++; }
        part[l] = 0; p += l; const char *rest = p; while (*rest == '/') rest++;
        if ((n->mode & S_MT) != S_DIR) { node_put(n); return ERR(ENOTDIR); }
        if (last && !*rest) { if (n->unlinked) { node_put(n); return ERR(ENOENT); } strlcpy(last, part, 256); return n; }     // nothing new in a deleted folder
        struct node *c;
        if (!strcmp(part, ".")) continue;
        if (!strcmp(part, "..")) { struct node *t = top(); c = n->parent && n != t ? n->parent : n; if (t != root && !under(c, t)) { node_put(n); return ERR(ENOENT); } node_get(c); }     // nobody climbs out of a chroot, wherever they started
        else if (!(c = node_find(n, part))) { node_put(n); return ERR(ENOENT); }
        if ((c->mode & S_MT) == S_LNK && (*rest || follow)) {
            if (depth > 16) { node_put(c); node_put(n); return ERR(ELOOP); }
            struct node *t = link_target(c); if (t) node_get(t); else t = walk(n, c->link, true, 0, depth + 1);
            node_put(c);
            if (IS_ERR(t)) { node_put(n); return t; }
            c = t;
        }
        node_put(n); n = c;
    }
}
struct node *path_lookup(struct node *b, const char *p, bool follow) { return *p ? walk(b, p, follow, 0, 0) : ERR(ENOENT); }
struct node *path_parent(struct node *b, const char *p, char *last) { return *p ? walk(b, p, true, last, 0) : ERR(ENOENT); }
int node_path(struct node *n, char *b, int cap) {
    char t[1024]; int o = sizeof t - 1; t[o] = 0; struct node *up = top(); if (!under(n, up)) { strlcpy(b, "(unreachable)", MAX(cap, 0)); return cap < 14 ? -ERANGE : 13; }
    for (; n != up && n->parent; n = n->parent) { int l = strlen(n->name); if (o < l + 1) return -ENAMETOOLONG; o -= l; memcpy(t + o, n->name, l); t[--o] = '/'; }
    if (!t[o]) t[--o] = '/';
    int l = sizeof t - 1 - o; if (l + 1 > cap) return -ERANGE;
    memcpy(b, t + o, l + 1); return l;
}
static bool grow(struct node *n, u64 i) {
    if (i < n->npages) return true;
    u64 c = MAX(MAX(i + 1, n->npages * 2), 4); void **p = kzalloc(c * 8); if (!p) return false;
    memcpy(p, n->pages, n->npages * 8); kfree(n->pages); n->pages = p; n->npages = c; return true;
}
bool node_setpage(struct node *n, u64 i, void *p) { if (!grow(n, i) || n->pages[i]) return false; n->pages[i] = p; return true; }
void *node_page(struct node *n, u64 i, bool create) {               // may sleep when the page has to come from disk
    if (i < n->npages && n->pages[i]) return n->pages[i];
    if (!create && i >= ALIGN_UP(n->size, PAGE) >> 12) return 0;
    node_get(n); mem_balance(); if (n->refs == 1) { node_put(n); return 0; } n->refs--; if (i < n->npages && n->pages[i]) return n->pages[i];
    if (n->nx) { node_get(n); int r = fs_load(n, i); bool gone = n->refs == 1; if (r || gone) { node_put(n); return 0; } n->refs--; if (i < n->npages && n->pages[i]) return n->pages[i]; }
    void *p = page_zalloc(0); if (!p) return 0;
    if (n->nops && n->nops->readpage && n->nops->readpage(n, i, p)) { page_free(p, 0); return 0; }
    if (!node_setpage(n, i, p)) { page_free(p, 0); return i < n->npages ? n->pages[i] : 0; }
    return p;
}
// Copying to or from user memory can fault and sleep, so the page is held meanwhile.
s64 node_read(struct node *n, void *b, u64 len, u64 off) {
    if (off >= n->size) return 0;
    len = MIN(len, n->size - off); u64 done = 0;
    while (done < len) {
        u64 o = off & 0xfff, c = MIN(PAGE - o, len - done); void *p = node_page(n, off >> 12, false);
        if (!p) return done ? (s64)done : -EIO;
        page_ref(V2P(p)); memcpy((u8 *)b + done, (u8 *)p + o, c); page_unref(V2P(p)); done += c; off += c; breathe();
    }
    return done;
}
s64 node_write(struct node *n, const void *b, u64 len, u64 off) {
    if (n->nops && n->nops->readpage && !n->nops->writepage) return -EROFS;
    u64 done = 0; if (len) fs_adopt(n);
    while (done < len) {
        u64 i = off >> 12, o = off & 0xfff, c = MIN(PAGE - o, len - done); void *p = 0; breathe(); mem_balance(); if (!fs_room(n, i) || (n->vol && i > 15 && PROC && PROC->cls && mem_free < mem_total / 8)) break;   // files in memory (/tmp) may not eat it all
        if (c == PAGE && !(i < n->npages && n->pages[i]) && !n->nops) { p = page_alloc(0); if (!p) break; memset(p, 0, PAGE); if (!node_setpage(n, i, p)) { page_free(p, 0); p = 0; } }   // no need to read what is about to be replaced
        if (!p) p = node_page(n, i, true);
        if (!p) break;
        page_ref(V2P(p)); memcpy((u8 *)p + o, (const u8 *)b + done, c); page_unref(V2P(p)); done += c; off += c; if (off > n->size) n->size = off;
        fs_page_dirty(n, i);
    }
    n->mtime = wall_ns(); fs_dirty(n); if (done && n->parent) fs_event_file(n, 2); fs_throttle(); return done || !len ? (s64)done : -ENOSPC;
}
void node_truncate(struct node *n, u64 size) {
    fs_adopt(n); if (size < n->size && size & 0xfff) { void *p = node_page(n, size >> 12, false); if (p) { memset((u8 *)p + (size & 0xfff), 0, PAGE - (size & 0xfff)); fs_page_dirty(n, size >> 12); } }
    u64 keep = ALIGN_UP(size, PAGE) >> 12; for (u64 i = keep; i < n->npages; i++) if (n->pages[i]) { page_unref(V2P(n->pages[i])); n->pages[i] = 0; if (!(i & 255)) breathe(); }
    if (size < n->size) fs_shrunk(n, keep);
    n->size = size; n->mtime = wall_ns(); fs_dirty(n);
}
static s64 reg_read(struct file *f, void *b, u64 n, s64 *pos) { s64 r = node_read(f->node, b, n, *pos); if (r > 0) *pos += r; return r; }
static s64 reg_write(struct file *f, const void *b, u64 n, s64 *pos) { if (f->flags & O_APPEND) *pos = f->node->size; u32 s = f->node->rdev; if (s && (s & 0x18 || (s & 4 && *pos + n > f->node->size))) return -EPERM; s64 r = node_write(f->node, b, n, *pos); if (r > 0) *pos += r; return r; }
static const struct fops reg_ops = {.read = reg_read, .write = reg_write}, dir_ops = {0};
const struct fops *reg_fops(void) { return &reg_ops; }

void epoll_forget(struct file *);
struct file *file_new(const struct fops *ops, void *priv, u32 flags) {
    struct file *f = kzalloc(sizeof *f); f->refs = 1; f->ops = ops; f->priv = priv; f->flags = flags; return f;
}
void file_get(struct file *f) { f->refs++; }
void file_put(struct file *f) {
    if (--f->refs) return;
    if (f->ops->poll) epoll_forget(f);
    if (f->ops->release) f->ops->release(f);
    if (f->node) { if (f->ops == &reg_ops) fs_event_file(f->node, f->flags & 3 ? 8 : 16); node_put(f->node); }
    kfree(f);
}
struct file *file_open(struct node *base, const char *path, u32 fl, u32 mode) {
    struct node *n = path_lookup(base, path, !(fl & O_NOFOLLOW));
    if (n == ERR(ENOENT) && fl & O_CREAT) {
        char last[256]; struct node *d = path_parent(base, path, last); if (IS_ERR(d)) return (void *)d;
        n = d->nops ? ERR(EROFS) : !fs_names_left(d) ? ERR(ENOSPC) : node_new(d, last, S_REG | (mode & 07777)); node_put(d);
    } else if (!IS_ERR(n) && (fl & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) { node_put(n); return ERR(EEXIST); }
    if (IS_ERR(n)) return (void *)n;
    u32 t = n->mode & S_MT; int e = 0;
    if (t == S_DIR && fl & 3) e = EISDIR;
    if (t != S_DIR && fl & O_DIRECTORY) e = ENOTDIR;
    if (t == S_LNK && !(fl & O_PATH)) e = ELOOP;
    if (e) { node_put(n); return ERR(e); }
    if (t == S_REG && fl & O_TRUNC && fl & 3) node_truncate(n, 0);
    struct file *f = file_new(n->fops && !(fl & O_PATH) ? n->fops : t == S_DIR ? &dir_ops : &reg_ops, n->priv, fl & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC)); f->node = n;
    if (f->ops->open && (e = f->ops->open(f))) { f->ops = &dir_ops; file_put(f); return ERR(-e); }
    return f;
}
struct file *fd_get(int fd) { struct proc *p = PROC; return fd >= 0 && fd < p->nfds ? p->fds[fd] : 0; }
int fd_install(struct file *f, bool cloexec, int min) {
    struct proc *p = PROC; int i = min; while (i < p->nfds && p->fds[i]) i++;
    if (i >= 65536) { file_put(f); return -EMFILE; }
    if (i >= p->nfds) {
        int n = MAX(i + 1, MAX(32, p->nfds * 2)); struct file **a = kzalloc(n * 8); u8 *c = kzalloc(n);
        memcpy(a, p->fds, p->nfds * 8); memcpy(c, p->cloexec, p->nfds); kfree(p->fds); kfree(p->cloexec); p->fds = a; p->cloexec = c; p->nfds = n;
    }
    p->fds[i] = f; p->cloexec[i] = cloexec; return i;
}
int fd_close(int fd) { struct file *f = fd_get(fd); if (!f) return -EBADF; PROC->fds[fd] = 0; file_put(f); return 0; }

// Pipes.
#define PIPE_CAP 65536u
struct pipe { u8 *buf; u32 rd, wr; int readers, writers; struct evq q; };
static s64 pipe_read(struct file *f, void *b, u64 n, s64 *pos) {
    struct pipe *p = f->priv; if (!n) return 0;
    if (p->rd == p->wr) {
        if (!p->writers) return 0;
        if (f->flags & O_NONBLOCK) return -EAGAIN;
        int r = EV_WAIT(&p->q, p->rd != p->wr || !p->writers); if (r) return r;
    }
    n = MIN(n, p->wr - p->rd); u32 o = p->rd % PIPE_CAP, c = MIN(n, PIPE_CAP - o);
    memcpy(b, p->buf + o, c); memcpy((u8 *)b + c, p->buf, n - c); p->rd += n; if (n) ev_wake(&p->q); return n;
}
static s64 pipe_write(struct file *f, const void *b, u64 n, s64 *pos) {
    struct pipe *p = f->priv; u64 done = 0;
    while (done < n) {
        if (!p->readers) { sig_send(PROC, SIGPIPE); return done ? (s64)done : -EPIPE; }
        u32 room = PIPE_CAP - (p->wr - p->rd);
        if (!room || (n <= PAGE && room < n)) {
            if (f->flags & O_NONBLOCK) return done ? (s64)done : -EAGAIN;
            int r = EV_WAIT(&p->q, !p->readers || PIPE_CAP - (p->wr - p->rd) >= (n <= PAGE ? n : 1)); if (r) return done ? (s64)done : r;
            continue;
        }
        u32 c = MIN(room, n - done), o = p->wr % PIPE_CAP, k = MIN(c, PIPE_CAP - o);
        memcpy(p->buf + o, (const u8 *)b + done, k); memcpy(p->buf, (const u8 *)b + done + k, c - k); p->wr += c; done += c; ev_wake(&p->q);
    }
    return done;
}
static int pipe_poll(struct file *f, struct pollent *e) {
    struct pipe *p = f->priv; ev_add(&p->q, e);
    if ((f->flags & 3) == O_WRONLY) return (PIPE_CAP - (p->wr - p->rd) >= PAGE ? POLLOUT : 0) | (p->readers ? 0 : POLLERR);
    return (p->rd != p->wr ? POLLIN : 0) | (p->writers ? 0 : POLLHUP);
}
static void pipe_release(struct file *f) {
    struct pipe *p = f->priv; if ((f->flags & 3) == O_WRONLY) p->writers--; else p->readers--;
    ev_wake(&p->q); if (!p->readers && !p->writers) { page_free(p->buf, 4); kfree(p); }
}
static s64 pipe_ioctl(struct file *f, u32 cmd, u64 arg) { struct pipe *p = f->priv; if (cmd != 0x541b || !user_ok((void *)arg, 4, true)) return -ENOTTY; *(int *)arg = p->wr - p->rd; return 0; }
static const struct fops pipe_ops = {.read = pipe_read, .write = pipe_write, .poll = pipe_poll, .release = pipe_release, .ioctl = pipe_ioctl};
s64 pipe_create(int *fds, u32 fl) {
    struct pipe *p = kzalloc(sizeof *p); p->buf = page_alloc(4); p->readers = p->writers = 1;
    fds[0] = fd_install(file_new(&pipe_ops, p, fl & O_NONBLOCK), fl & O_CLOEXEC, 0);
    fds[1] = fd_install(file_new(&pipe_ops, p, (fl & O_NONBLOCK) | O_WRONLY), fl & O_CLOEXEC, 0); return 0;
}

// Simple devices.
static s64 null_read(struct file *f, void *b, u64 n, s64 *p) { return 0; }
static s64 null_write(struct file *f, const void *b, u64 n, s64 *p) { return n; }
static s64 zero_read(struct file *f, void *b, u64 n, s64 *p) { memset(b, 0, n); return n; }
static s64 rand_read(struct file *f, void *b, u64 n, s64 *p) { rng_bytes(b, n); return n; }
static s64 log_read(struct file *f, void *b, u64 n, s64 *p) { u64 i = 0; char *o = b; while (i < n && (*p = klog_skip(*p)) < (s64)klog_len) o[i++] = klog_at((*p)++); return i; }
static s64 log_write(struct file *f, const void *b, u64 n, s64 *p) { char t[256]; for (u64 o = 0; o < n;) { u64 c = MIN(n - o, 255); memcpy(t, (const u8 *)b + o, c); t[c] = 0; kprintf("%s", t); o += c; } return n; }
static const struct fops null_ops = {.read = null_read, .write = null_write}, zero_ops = {.read = zero_read, .write = null_write},
    rand_ops = {.read = rand_read, .write = null_write}, log_ops = {.read = log_read, .write = log_write};
void rng_bytes(void *b, u64 n) {                                    // RDRAND is present on every CPU this kernel targets
    u8 *p = b;
    while (n) { u64 v; u8 ok = 0; for (int i = 0; i < 100 && !ok; i++) __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok)); if (!ok) panic("RDRAND failed"); u64 c = MIN(n, 8); memcpy(p, &v, c); p += c; n -= c; }
}
struct node *dev_add(const char *name, const struct fops *ops, void *priv) {
    static u32 minor; struct node *n = node_new(devdir, name, S_CHR | 0666); n->fops = ops; n->priv = priv; n->rdev = 10 << 8 | minor++; return n;
}
static u64 oct(const char *s, int n) { u64 v = 0; while (n-- && *s >= '0' && *s <= '7') v = v * 8 + *s++ - '0'; return v; }
static struct node *mkdirs(const char *path) {
    struct node *n = path_lookup(root, path, true); if (!IS_ERR(n)) return n;
    char up[256]; strlcpy(up, path, sizeof up); char *s = strrchr(up, '/'); struct node *d;
    if (s && s != up) { *s = 0; d = mkdirs(up); } else d = root;
    return node_new(d, s ? s + 1 : up, S_DIR | 0755);
}
static void mark(struct node *n, bool sys) { if (sys) n->sys = true; else n->vol = true; for (struct node *c = n->child; c; c = c->next) mark(c, sys); }   // everything unpacked so far belongs to the boot image
void vfs_init(void *tar, u64 size) {
    root = node_new(0, "", S_DIR | 0755);
    for (u8 *h = tar; h + 512 <= (u8 *)tar + size && *h;) {         // unpack the ustar image; page-aligned contents would allow sharing later
        char path[260]; u64 len = oct((char *)h + 124, 12); u32 mode = oct((char *)h + 100, 8) & 07777; path[0] = 0;
        if (h[345]) snprintf(path, sizeof path, "%.155s/", h + 345);
        snprintf(path + strlen(path), 101, "%.100s", h); int l = strlen(path); while (l && path[l - 1] == '/') path[--l] = 0;
        char *p = path[0] == '.' && path[1] == '/' ? path + 2 : path;
        if (*p && strcmp(p, ".")) {
            if (h[156] == '5') mkdirs(p);
            else {
                char *s = strrchr(p, '/'); struct node *d = root; if (s) { *s = 0; d = mkdirs(p); }
                struct node *n = node_new(d, s ? s + 1 : p, (h[156] == '2' ? S_LNK : S_REG) | mode);
                if (h[156] == '2') { n->link = kmalloc(101); strlcpy(n->link, (char *)h + 157, 101); } else node_write(n, h + 512, len, 0);
            }
        }
        h += 512 + ALIGN_UP(len, 512);
    }
    static const char *dirs[] = {"dev", "tmp", "proc", "root", "home", "run", "dev/shm", "dev/pts", "dev/input", "D", "E"};
    for (u32 i = 0; i < NELEM(dirs); i++) mkdirs(dirs[i]);
    static const char *vol[] = {"dev", "tmp", "proc", "run"};
    for (struct node *c = root->child; c; c = c->next) for (u32 i = 0; i < NELEM(vol); i++) if (!strcmp(c->name, vol[i])) mark(c, false);
    mark(root, true); devdir = mkdirs("dev");
    dev_add("null", &null_ops, 0)->rdev = 0x103; dev_add("zero", &zero_ops, 0)->rdev = 0x105; dev_add("random", &rand_ops, 0); dev_add("urandom", &rand_ops, 0); dev_add("kmsg", &log_ops, 0);
}
// Whoever still uses a deleted file finds the way up from it: it keeps its folder, which may be deleted before it is given back. A file that is not deleted needs no such care, its folder is not empty.
void vfs_unlink(struct node *n) { node_get(n->parent); fs_event(n->parent, 0x200 | ((n->mode & S_MT) == S_DIR ? 0x40000000 : 0), n->name); fs_event_gone(n); detach(n); n->unlinked = true; n->nlink = 0; n->parent->mtime = wall_ns(); fs_unlinked(n); n->vol = true; node_put(n); }
void vfs_attach(struct node *n, struct node *dir, const char *name) {
    size_t l = strlen(name) + 1; char *s = kmalloc(l); memcpy(s, name, l); kfree(n->name); n->name = s; n->parent = dir; n->next = dir->child; dir->child = n; dir->mtime = wall_ns(); fs_moved(n); fs_event(dir, 0x80 | ((n->mode & S_MT) == S_DIR ? 0x40000000 : 0), n->name);
}
void vfs_detach(struct node *n) { fs_event_move(); fs_event(n->parent, 0x40 | ((n->mode & S_MT) == S_DIR ? 0x40000000 : 0), n->name); fs_event(n, 0x800, 0); detach(n); n->parent->mtime = wall_ns(); }

// /dev/tree: a snapshot of every name in the file system, for instant search. Records: u32 id, u32 parent, u32 mode, u32 mtime, u64 size, u8 length, name.
struct snapshot { u8 *p; u64 n, cap; int order; };
static bool emit(struct snapshot *s, struct node *n, u32 parent) {
    u32 l = MIN(strlen(n->name), 255); if (s->n + 25 + l > s->cap) { u8 *q = page_alloc(s->order + 1); if (!q) return false; memcpy(q, s->p, s->n); page_free(s->p, s->order); s->p = q; s->order++; s->cap = PAGE << s->order; }
    u8 *b = s->p + s->n; u32 h[4] = {n->ino, parent, n->mode, n->mtime / 1000000000}; memcpy(b, h, 16); memcpy(b + 16, &n->size, 8); b[24] = l; memcpy(b + 25, n->name, l); s->n += 25 + l; 
    for (struct node *c = n->child; c; c = c->next) if (!(n == root && (!strcmp(c->name, "dev") || !strcmp(c->name, "proc") || !strcmp(c->name, "run"))) && !emit(s, c, n->ino)) return false;
    return true;
}
static int tree_open(struct file *f) { struct snapshot *s = kzalloc(sizeof *s); s->order = 4; s->p = page_alloc(4); s->cap = PAGE << 4; f->priv = s; emit(s, root, 0); return 0; }
static void tree_release(struct file *f) { struct snapshot *s = f->priv; page_free(s->p, s->order); kfree(s); }
static s64 tree_read(struct file *f, void *b, u64 n, s64 *pos) { struct snapshot *s = f->priv; if (*pos < 0 || (u64)*pos >= s->n) return 0; n = MIN(n, s->n - *pos); memcpy(b, s->p + *pos, n); *pos += n; return n; }
static const struct fops tree_ops = {.open = tree_open, .release = tree_release, .read = tree_read};
static s64 gen_read(struct file *f, void *b, u64 n, s64 *pos) { if (n < 8) return -EINVAL; memcpy(b, &tree_gen, 8); return 8; }
static const struct fops gen_ops = {.read = gen_read};
const char *fs_name(void);
static s64 di_read(struct file *f, void *b, u64 n, s64 *pos) { const char *s = fs_name(); u64 l = strlen(s); if (*pos) return 0; n = MIN(n, l); memcpy(b, s, n); *pos = 1; return n; }
static const struct fops di_ops = {.read = di_read};
void tree_init(void) { dev_add("diskinfo", &di_ops, 0); dev_add("tree", &tree_ops, 0); dev_add("treegen", &gen_ops, 0); }
