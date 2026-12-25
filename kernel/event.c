// poll/select/epoll, eventfd, timerfd, and stream/datagram Unix sockets with descriptor passing.
#include "os.h"
struct iov { u8 *base; u64 len; };
static void wake_fn(struct pollent *e) { thread_wake(e->arg); }
static int fpoll(struct file *f, struct pollent *e) { return f->ops->poll ? f->ops->poll(f, e) : POLLIN | POLLOUT; }
struct pollfd { int fd; s16 events, revents; };
s64 do_poll(struct pollfd *p, u64 n, u64 deadline) {                // deadline 0 = forever, 1 = do not wait
    if (n > 4096) return -EINVAL;
    struct pollent *e = n ? kzalloc(n * sizeof *e) : 0; s64 r = 0;
    for (;;) {
        for (u64 i = 0; i < n; i++) {
            p[i].revents = 0; if (p[i].fd < 0) continue;
            struct file *f = fd_get(p[i].fd); int m;
            if (!f) m = POLLNVAL; else { bool reg = !e[i].q && !r && deadline != 1; e[i].fn = wake_fn; e[i].arg = cur; m = fpoll(f, reg ? &e[i] : 0) & (p[i].events | POLLERR | POLLHUP); }
            if ((p[i].revents = m)) r++;
        }
        if (r || deadline == 1 || (deadline && now_ns() >= deadline)) break;
        if (sig_pending()) { r = -EINTR; break; }
        wait_on(0, deadline);
    }
    for (u64 i = 0; i < n; i++) ev_del(&e[i]);
    kfree(e); return r;
}
s64 do_select(int n, u64 *in, u64 *out, u64 *ex, u64 deadline) {
    if (n < 0 || n > 1024) return -EINVAL;
    struct pollfd *p = kmalloc(n * sizeof *p + 8); int k = 0, w = (n + 63) / 64;
    u64 *sets[3] = {in, out, ex}; for (int i = 0; i < 3; i++) if (sets[i] && !user_ok(sets[i], w * 8, true)) { kfree(p); return -EFAULT; }
    for (int i = 0; i < n; i++) {
        int ev = (in && in[i / 64] >> (i & 63) & 1 ? POLLIN : 0) | (out && out[i / 64] >> (i & 63) & 1 ? POLLOUT : 0) | (ex && ex[i / 64] >> (i & 63) & 1 ? POLLPRI : 0);
        if (ev) p[k++] = (struct pollfd){i, ev, 0};
    }
    s64 r = do_poll(p, k, deadline);
    if (r >= 0) {
        for (int i = 0; i < 3; i++) if (sets[i]) memset(sets[i], 0, w * 8);
        r = 0;
        for (int i = 0; i < k; i++) {
            int fd = p[i].fd; u64 b = 1ull << (fd & 63); if (p[i].revents & POLLNVAL) { r = -EBADF; break; }
            if (p[i].events & POLLIN && p[i].revents & (POLLIN | POLLHUP | POLLERR)) in[fd / 64] |= b, r++;
            if (p[i].events & POLLOUT && p[i].revents & (POLLOUT | POLLERR)) out[fd / 64] |= b, r++;
            if (p[i].events & POLLPRI && p[i].revents & POLLPRI) ex[fd / 64] |= b, r++;
        }
    }
    kfree(p); return r;
}

struct epitem { struct pollent pe; struct epitem *next, *rnext; struct epoll *ep; struct file *file; int fd; u32 events; u64 data; bool ready; };
struct epoll { struct epitem *items, *rhead, **rtail; struct evq q; };
struct __attribute__((packed)) epev { u32 events; u64 data; };
static void ep_ready(struct epitem *i) { if (i->ready) return; i->ready = true; i->rnext = 0; *i->ep->rtail = i; i->ep->rtail = &i->rnext; }
static void ep_fire(struct pollent *e) { struct epitem *i = (void *)e; if (!i->ready && i->events & ~(1u << 30 | 1u << 31)) { ep_ready(i); ev_wake(&i->ep->q); } }
static void ep_unready(struct epoll *ep, struct epitem *i) {
    if (!i->ready) return;
    struct epitem **p = &ep->rhead; while (*p != i) p = &(*p)->rnext;
    *p = i->rnext; if (ep->rtail == &i->rnext) ep->rtail = p;
    i->ready = false;
}
static void ep_free(struct epoll *ep, struct epitem **l) { struct epitem *i = *l; ep_unready(ep, i); ev_del(&i->pe); *l = i->next; kfree(i); }
static int ep_poll(struct file *f, struct pollent *e) { struct epoll *ep = f->priv; ev_add(&ep->q, e); return ep->rhead ? POLLIN : 0; }
static void ep_release(struct file *f) { struct epoll *ep = f->priv; while (ep->items) ep_free(ep, &ep->items); kfree(ep); }

static struct epoll *all_ep[256];                                   // so that closing a file drops its registrations
void epoll_forget(struct file *f) { for (int k = 0; k < 256; k++) if (all_ep[k]) for (struct epitem **l = &all_ep[k]->items; *l;) { if ((*l)->file == f) ep_free(all_ep[k], l); else l = &(*l)->next; } }
static void ep_release2(struct file *f) { for (int k = 0; k < 256; k++) if (all_ep[k] == f->priv) all_ep[k] = 0; ep_release(f); }
static const struct fops ep_ops2 = {.poll = ep_poll, .release = ep_release2};
s64 ep_create(u32 fl) {
    int k = 0; while (k < 256 && all_ep[k]) k++;
    if (k == 256) return -EMFILE;
    struct epoll *ep = kzalloc(sizeof *ep); ep->rtail = &ep->rhead; all_ep[k] = ep; return fd_install(file_new(&ep_ops2, ep, 0), fl & O_CLOEXEC, 0);
}
s64 ep_ctl(int efd, int op, int fd, struct epev *ev) {
    struct file *e = fd_get(efd), *f = fd_get(fd); if (!e || !f) return -EBADF;
    if (e->ops != &ep_ops2 || e == f) return -EINVAL;
    if (!f->ops->poll) return -EPERM;
    if (op != 2 && !user_ok(ev, sizeof *ev, false)) return -EFAULT;
    struct epoll *ep = e->priv; struct epitem **l = &ep->items; while (*l && ((*l)->fd != fd || (*l)->file != f)) l = &(*l)->next;
    if (op == 2) { if (!*l) return -ENOENT; ep_free(ep, l); return 0; }
    struct epitem *i = *l; if (op == 1 ? !!i : !i) return op == 1 ? -EEXIST : -ENOENT;
    if (op == 1) { i = kzalloc(sizeof *i); i->ep = ep; i->file = f; i->fd = fd; i->pe.fn = ep_fire; i->next = ep->items; ep->items = i; }
    i->events = ev->events; i->data = ev->data;
    int m = f->ops->poll(f, op == 1 ? &i->pe : 0);
    if (m & (i->events | POLLERR | POLLHUP)) { ep_ready(i); ev_wake(&ep->q); }
    return 0;
}
s64 ep_wait(int efd, struct epev *out, int max, u64 deadline) {
    struct file *e = fd_get(efd); if (!e) return -EBADF;
    if (e->ops != &ep_ops2 || max <= 0) return -EINVAL;
    if (!user_ok(out, max * sizeof *out, true)) return -EFAULT;
    struct epoll *ep = e->priv; file_get(e); s64 n = 0;
    for (;;) {
        struct epitem *i = ep->rhead; ep->rhead = 0; ep->rtail = &ep->rhead; struct epitem *again = 0;
        for (struct epitem *x; i && n < max; i = x) {
            x = i->rnext; i->ready = false;
            int m = i->file->ops->poll(i->file, 0) & (i->events | POLLERR | POLLHUP); if (!m) continue;
            out[n++] = (struct epev){m, i->data};
            if (i->events & 1u << 30) i->events &= 3u << 30;        // EPOLLONESHOT
            else if (!(i->events & 1u << 31)) { i->rnext = again; again = i; }   // level triggered: look again next time
        }
        while (i) { struct epitem *x = i->rnext; i->ready = false; ep_ready(i); i = x; }
        while (again) { struct epitem *x = again->rnext; ep_ready(again); again = x; }
        if (n || deadline == 1 || (deadline && now_ns() >= deadline)) break;
        if (sig_pending()) { n = -EINTR; break; }
        wait_on(&ep->q.w, deadline);
    }
    file_put(e); return n;
}

struct evfd { u64 v; bool sem; struct evq q; };
static s64 evfd_read(struct file *f, void *b, u64 n, s64 *p) {
    struct evfd *e = f->priv; if (n < 8) return -EINVAL;
    if (!e->v) { if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&e->q, e->v); if (r) return r; }
    *(u64 *)b = e->sem ? 1 : e->v; e->v -= *(u64 *)b; ev_wake(&e->q); return 8;
}
static s64 evfd_write(struct file *f, const void *b, u64 n, s64 *p) {
    struct evfd *e = f->priv; if (n < 8) return -EINVAL;
    u64 v = *(u64 *)b; if (v == ~0ull) return -EINVAL;
    if (e->v + v < e->v || e->v + v == ~0ull) return -EAGAIN;
    e->v += v; ev_wake(&e->q); return 8;
}
static int evfd_poll(struct file *f, struct pollent *pe) { struct evfd *e = f->priv; ev_add(&e->q, pe); return (e->v ? POLLIN : 0) | POLLOUT; }
static void priv_free(struct file *f) { kfree(f->priv); }
static const struct fops evfd_ops = {.read = evfd_read, .write = evfd_write, .poll = evfd_poll, .release = priv_free};
s64 evfd_create(u32 v, u32 fl) { struct evfd *e = kzalloc(sizeof *e); e->v = v; e->sem = fl & 1; return fd_install(file_new(&evfd_ops, e, O_RDWR | (fl & O_NONBLOCK)), fl & O_CLOEXEC, 0); }

// One kernel thread fires timerfds and alarm timers.
struct tfd { u64 at, every, count; bool real; struct evq q; struct tfd *next; };
static struct tfd *tfds; static struct thread *timer_thread;
static void timers(void *a) {
    for (;;) {
        u64 n = now_ns(), next = 0;
        for (struct tfd *t = tfds; t; t = t->next) {
            if (t->at && t->at <= n) { u64 k = t->every ? (n - t->at) / t->every + 1 : 1; t->count += k; t->at = t->every ? t->at + k * t->every : 0; ev_wake(&t->q); }
            if (t->at && (!next || t->at < next)) next = t->at;
        }
        for (struct proc *p = procs; p; p = p->next) {
            if (p->alarm_at && p->alarm_at <= n) { p->alarm_at = p->alarm_every ? n + p->alarm_every : 0; sig_send(p, SIGALRM); }
            if (p->alarm_at && (!next || p->alarm_at < next)) next = p->alarm_at;
        }
        wait_on(0, next);
    }
}
void timers_kick(void) { thread_wake(timer_thread); }
static s64 tfd_read(struct file *f, void *b, u64 n, s64 *p) {
    struct tfd *t = f->priv; if (n < 8) return -EINVAL;
    if (!t->count) { if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&t->q, t->count); if (r) return r; }
    *(u64 *)b = t->count; t->count = 0; return 8;
}
static int tfd_poll(struct file *f, struct pollent *e) { struct tfd *t = f->priv; ev_add(&t->q, e); return t->count ? POLLIN : 0; }
static void tfd_release(struct file *f) { for (struct tfd **p = &tfds; *p; p = &(*p)->next) if (*p == f->priv) { *p = (*p)->next; break; } kfree(f->priv); }
static const struct fops tfd_ops = {.read = tfd_read, .poll = tfd_poll, .release = tfd_release};
s64 tfd_create(int clk, u32 fl) { struct tfd *t = kzalloc(sizeof *t); t->real = clk == 0; t->next = tfds; tfds = t; return fd_install(file_new(&tfd_ops, t, fl & O_NONBLOCK), fl & O_CLOEXEC, 0); }
s64 tfd_time(int fd, bool set, int fl, u64 *nv, u64 *ov) {
    struct file *f = fd_get(fd); if (!f) return -EBADF;
    if (f->ops != &tfd_ops) return -EINVAL;
    struct tfd *t = f->priv; u64 n = now_ns();
    if (ov) { if (!user_ok(ov, 32, true)) return -EFAULT; u64 l = t->at > n ? t->at - n : 0; ov[0] = t->every / 1000000000; ov[1] = t->every % 1000000000; ov[2] = l / 1000000000; ov[3] = l % 1000000000; }
    if (!set) return 0;
    if (!user_ok(nv, 32, false)) return -EFAULT;
    u64 v = ts_ns(nv + 2); t->every = ts_ns(nv); t->count = 0;
    if (v && fl & 1) { if (t->real) { u64 off = wall_ns() - n; v = v > off ? v - off : 1; } t->at = v; } else t->at = v ? n + v : 0;
    timers_kick(); return 0;
}

// Unix sockets. Data travels as records so that SOCK_DGRAM/SEQPACKET keep boundaries and descriptors keep their place.
struct urec { struct urec *next; u32 len, off; int nf; struct file *fd[16]; u8 data[]; };
struct usock { int type, refs; struct usock *peer; bool listening, connected, shut_rd, shut_wr; struct urec *head, **tail; u64 queued; struct evq q; struct usock *acc, *accnext; int backlog; struct node *node; char path[108]; int pid; };
#define UQ_MAX (256u << 10)
static struct usock *us_new(int type) { struct usock *s = kzalloc(sizeof *s); s->type = type; s->refs = 1; s->tail = &s->head; s->pid = PROC->pid; return s; }
static void rec_free(struct urec *r) { for (int i = 0; i < r->nf; i++) if (r->fd[i]) file_put(r->fd[i]); kfree(r); }
static void us_put(struct usock *s) { if (--s->refs) return; while (s->head) { struct urec *r = s->head; s->head = r->next; rec_free(r); } kfree(s); }
static void us_release(struct file *f) {
    struct usock *s = f->priv, *p = s->peer;
    if (s->node) { s->node->priv = 0; node_put(s->node); s->node = 0; }
    while (s->acc) { struct usock *c = s->acc; s->acc = c->accnext; if (c->peer) { c->peer->peer = 0; ev_wake(&c->peer->q); us_put(c); us_put(c->peer); c->peer = 0; } us_put(c); }
    if (p) { s->peer = 0; if (p->peer == s) { p->peer = 0; us_put(s); } ev_wake(&p->q); us_put(p); }
    us_put(s);
}
s64 us_send(struct file *f, const struct iov *iv, int n, struct file **fds, int nf, int fl) {      // fl: 0x40 do not wait, 0x4000 no SIGPIPE
    struct usock *s = f->priv; u64 total = 0, done = 0; for (int i = 0; i < n; i++) total += iv[i].len;
    int k = 0; u64 ko = 0; if (!s->connected) return -ENOTCONN;
    do {
        struct usock *p = s->peer; if (!p || p->shut_rd || s->shut_wr) { if (done) return done; if (!(fl & 0x4000)) sig_send(PROC, SIGPIPE); return -EPIPE; }
        if (p->queued >= UQ_MAX) { if (fl & 0x40 || f->flags & O_NONBLOCK) return done ? (s64)done : -EAGAIN; int r = EV_WAIT(&s->q, !s->peer || s->peer->queued < UQ_MAX); if (r) return done ? (s64)done : r; continue; }
        u64 c = s->type == 1 ? MIN(total - done, 65536 - sizeof(struct urec)) : total; if (c > 1 << 20) return -EMSGSIZE;
        struct urec *r = kmalloc(sizeof *r + c); if (!r) return -ENOMEM;
        r->next = 0; r->len = c; r->off = 0; r->nf = nf; for (int i = 0; i < nf; i++) { r->fd[i] = fds[i]; file_get(fds[i]); } nf = 0;
        for (u64 o = 0; o < c;) { u64 m = MIN(iv[k].len - ko, c - o); memcpy(r->data + o, iv[k].base + ko, m); o += m; ko += m; if (ko == iv[k].len) k++, ko = 0; }
        *p->tail = r; p->tail = &r->next; p->queued += c; done += c; ev_wake(&p->q);
    } while (done < total);
    return done;
}
s64 us_recv(struct file *f, const struct iov *iv, int n, struct file **fds, int *nf, bool nb, bool peek) {
    struct usock *s = f->priv; int maxf = nf ? *nf : 0; if (nf) *nf = 0;
    if (!s->head) {
        if (!s->connected) return -ENOTCONN;
        if (!s->peer || s->shut_rd || s->peer->shut_wr) return 0;
        if (nb || f->flags & O_NONBLOCK) return -EAGAIN;
        int r = EV_WAIT(&s->q, s->head || !s->peer || s->shut_rd || s->peer->shut_wr); if (r) return r;
        if (!s->head) return 0;
    }
    u64 done = 0; int k = 0; u64 ko = 0; struct urec *r = s->head; u32 off = r->off;
    if (r->nf && !peek) { for (int i = 0; i < r->nf; i++) { if (i < maxf) fds[(*nf)++] = r->fd[i]; else file_put(r->fd[i]); } r->nf = 0; }
    while (k < n && r) {
        u64 m = MIN(iv[k].len - ko, r->len - off); memcpy(iv[k].base + ko, r->data + off, m); ko += m; off += m; done += m; if (ko == iv[k].len) k++, ko = 0;
        if (off == r->len) { struct urec *x = r->next; if (!peek) { s->head = x; if (!x) s->tail = &s->head; s->queued -= r->len; rec_free(r); } r = x; off = r ? r->off : 0; if (s->type != 1 || (r && r->nf)) break; }
        else if (!peek) r->off = off;
    }
    if (s->type != 1 && r && off && !peek) { s->head = r->next; if (!s->head) s->tail = &s->head; s->queued -= r->len; rec_free(r); }
    if (s->peer) ev_wake(&s->peer->q);
    return done;
}
static s64 us_read(struct file *f, void *b, u64 n, s64 *p) { struct iov v = {b, n}; return us_recv(f, &v, 1, 0, 0, false, false); }
static s64 us_write(struct file *f, const void *b, u64 n, s64 *p) { struct iov v = {(u8 *)b, n}; return us_send(f, &v, 1, 0, 0, false); }
static int us_poll(struct file *f, struct pollent *e) {
    struct usock *s = f->priv; ev_add(&s->q, e); if (s->listening) return s->acc ? POLLIN : 0;
    if (!s->connected) return POLLOUT | POLLHUP;
    return (s->head || !s->peer || s->peer->shut_wr ? POLLIN : 0) | (!s->peer ? POLLHUP | POLLRDHUP | POLLOUT : s->peer->queued < UQ_MAX ? POLLOUT : 0);
}
static s64 us_ioctl(struct file *f, u32 c, u64 a) { struct usock *s = f->priv; if (c != 0x541b || !user_ok((void *)a, 4, true)) return -ENOTTY; *(int *)a = s->head ? s->head->len - s->head->off : 0; return 0; }
const struct fops us_ops = {.read = us_read, .write = us_write, .poll = us_poll, .release = us_release, .ioctl = us_ioctl};
s64 us_create(int type) { return fd_install(file_new(&us_ops, us_new(type & 15), O_RDWR | (type & O_NONBLOCK)), type & O_CLOEXEC, 0); }
static void us_link(struct usock *a, struct usock *b) { a->peer = b; b->peer = a; a->refs++; b->refs++; a->connected = b->connected = true; }
s64 us_pair(int type, int *fd) {
    struct usock *a = us_new(type & 15), *b = us_new(type & 15); us_link(a, b);
    fd[0] = fd_install(file_new(&us_ops, a, O_RDWR | (type & O_NONBLOCK)), type & O_CLOEXEC, 0); fd[1] = fd_install(file_new(&us_ops, b, O_RDWR | (type & O_NONBLOCK)), type & O_CLOEXEC, 0); return 0;
}
s64 us_bind(struct file *f, const char *path) {
    struct usock *s = f->priv; char last[256]; if (s->node || !*path) return -EINVAL;
    struct node *d = path_parent(PROC->fs->cwd, path, last); if (IS_ERR(d)) return d == ERR(EEXIST) ? -EADDRINUSE : (s64)d;
    struct node *o = node_find(d, last); if (o) { node_put(o); node_put(d); return -EADDRINUSE; }
    s->node = node_new(d, last, S_SOCK | 0777); s->node->priv = s; strlcpy(s->path, path, sizeof s->path); node_put(d); return 0;
}
s64 us_listen(struct file *f) { struct usock *s = f->priv; if (!s->node) return -EINVAL; s->listening = true; return 0; }
s64 us_connect(struct file *f, const char *path) {
    struct usock *s = f->priv; if (s->connected) return -EISCONN;
    struct node *n = path_lookup(PROC->fs->cwd, path, true); if (IS_ERR(n)) return (s64)n;
    struct usock *l = (n->mode & S_MT) == S_SOCK ? n->priv : 0; node_put(n); if (!l || !l->listening) return -ECONNREFUSED;
    struct usock *c = us_new(s->type); us_link(s, c); struct usock **p = &l->acc; while (*p) p = &(*p)->accnext; *p = c; ev_wake(&l->q); return 0;
}
s64 us_accept(struct file *f, u32 fl) {
    struct usock *s = f->priv; if (!s->listening) return -EINVAL;
    if (!s->acc) { if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&s->q, s->acc); if (r) return r; }
    struct usock *c = s->acc; s->acc = c->accnext; c->accnext = 0; return fd_install(file_new(&us_ops, c, O_RDWR | (fl & O_NONBLOCK)), fl & O_CLOEXEC, 0);
}
s64 us_shutdown(struct file *f, int how) { struct usock *s = f->priv; if (how != 1) s->shut_rd = true; if (how) s->shut_wr = true; ev_wake(&s->q); if (s->peer) ev_wake(&s->peer->q); return 0; }
int us_peerpid(struct file *f) { struct usock *s = f->priv; int n = s->peer ? s->peer->pid : 0; return !PROC->ns.pid->level ? n : pid_seen(proc_find(n)); }
void event_init(void) { timer_thread = thread_new("timers", timers, 0); thread_ready(timer_thread); }
