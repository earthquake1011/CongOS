// Pseudo terminals with a line discipline.
#include "os.h"
struct termios { u32 i, o, c, l; u8 line, cc[19]; };
enum { VINTR, VQUIT, VERASE, VKILL, VEOF, VTIME, VMIN, VSUSP = 10, VWERASE = 14 };
#define RB 65536u
struct ring { u8 *b; u32 r, w; };
struct tty { int id, refs; bool master_gone, locked; int slaves; struct termios t; u16 ws[4]; int pgrp, sid; struct ring in, out; u32 lines, line_start; struct evq q; struct node *node; };
static struct tty *ttys[64]; static struct node *ptsdir;
static u32 used(struct ring *r) { return r->w - r->r; }
static bool put(struct ring *r, u8 c) { if (used(r) >= RB) return false; r->b[r->w++ % RB] = c; return true; }
static void echo(struct tty *t, u8 c) {
    if (c == '\n') { if (t->t.o & 1 && t->t.o & 4) put(&t->out, '\r'); put(&t->out, c); }
    else if (c < 32 && c != '\t' && t->t.l & 01000) { put(&t->out, '^'); put(&t->out, c + 64); } else put(&t->out, c);
}
static void erase(struct tty *t) {
    if (t->in.w == t->line_start) return;
    u8 c; do c = t->in.b[--t->in.w % RB]; while ((c & 0xc0) == 0x80 && t->in.w != t->line_start);       // whole UTF-8 characters
    if (t->t.l & 8) { int n = c < 32 && t->t.l & 01000 ? 2 : 1; while (n--) { put(&t->out, 8); put(&t->out, ' '); put(&t->out, 8); } }
}
static void input(struct tty *t, u8 c) {
    if (t->t.i & 040 && 0) c &= 0x7f;
    if (c == '\r') { if (t->t.i & 0200) return; if (t->t.i & 0400) c = '\n'; } else if (c == '\n' && t->t.i & 0100) c = '\r';
    if (t->t.l & 1) {
        int s = c == t->t.cc[VINTR] ? SIGINT : c == t->t.cc[VQUIT] ? SIGQUIT : c == t->t.cc[VSUSP] ? SIGTSTP : 0;
        if (s && c) { echo(t, c); if (!(t->t.l & 0200)) { t->in.r = t->in.w = t->line_start = 0; t->lines = 0; } if (t->pgrp) sig_pgrp(t->pgrp, s); return; }
    }
    if (t->t.l & 2) {
        if (c == t->t.cc[VERASE] || c == 8) { erase(t); return; }
        if (c == t->t.cc[VKILL] && c) { while (t->in.w != t->line_start) erase(t); return; }
        if (c == t->t.cc[VWERASE] && c) { while (t->in.w != t->line_start && t->in.b[(t->in.w - 1) % RB] == ' ') erase(t); while (t->in.w != t->line_start && t->in.b[(t->in.w - 1) % RB] != ' ') erase(t); return; }
        if (c == t->t.cc[VEOF] && c) { put(&t->in, 0xff); t->lines++; t->line_start = t->in.w; return; }   // 0xff never occurs in UTF-8
        if (put(&t->in, c) && t->t.l & 8) echo(t, c);
        if (c == '\n') { t->lines++; t->line_start = t->in.w; }
        return;
    }
    put(&t->in, c); t->line_start = t->in.w; if (t->t.l & 8) echo(t, c);
}
static bool readable(struct tty *t) { return t->t.l & 2 ? t->lines : used(&t->in) != 0; }
static s64 s_read(struct file *f, void *b, u64 n, s64 *pos) {
    struct tty *t = f->priv; u8 *o = b; u64 k = 0; if (!n) return 0;
    if (PROC->tty == t && t->pgrp && PROC->pgid != t->pgrp) { sig_pgrp(PROC->pgid, SIGTTIN); return -ERESTART; }
    if (!readable(t)) {
        if (t->master_gone) return -EIO;
        if (!(t->t.l & 2) && !t->t.cc[VMIN]) { if (!t->t.cc[VTIME]) return 0; u64 d = now_ns() + t->t.cc[VTIME] * 100000000ull; while (!readable(t) && now_ns() < d && !sig_pending()) wait_on(&t->q.w, d); if (!readable(t)) return 0; }
        else { if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&t->q, readable(t) || t->master_gone); if (r) return r; }
    }
    while (k < n && used(&t->in)) {
        u8 c = t->in.b[t->in.r++ % RB]; if (t->t.l & 2 && c == 0xff) { t->lines--; break; }
        o[k++] = c; if (t->t.l & 2 && c == '\n') { t->lines--; break; }
    }
    return k;
}
static s64 s_write(struct file *f, const void *b, u64 n, s64 *pos) {
    struct tty *t = f->priv; const u8 *s = b; u64 k = 0;
    while (k < n) {
        if (t->master_gone) return -EIO;
        if (used(&t->out) + 2 > RB) { ev_wake(&t->q); if (f->flags & O_NONBLOCK) return k ? (s64)k : -EAGAIN; int r = EV_WAIT(&t->q, used(&t->out) + 2 <= RB || t->master_gone); if (r) return k ? (s64)k : r; continue; }
        if (s[k] == '\n' && t->t.o & 1 && t->t.o & 4) put(&t->out, '\r');
        put(&t->out, s[k++]);
    }
    ev_wake(&t->q); return n;
}
static int s_poll(struct file *f, struct pollent *e) { struct tty *t = f->priv; ev_add(&t->q, e); return (readable(t) ? POLLIN : 0) | (used(&t->out) < RB / 2 ? POLLOUT : 0) | (t->master_gone ? POLLHUP | POLLIN : 0); }
static s64 m_read(struct file *f, void *b, u64 n, s64 *pos) {
    struct tty *t = f->priv;
    if (!used(&t->out)) { if (t->slaves < 0) return -EIO; if (f->flags & O_NONBLOCK) return -EAGAIN; int r = EV_WAIT(&t->q, used(&t->out) || t->slaves < 0); if (r) return r; if (!used(&t->out)) return -EIO; }
    n = MIN(n, used(&t->out)); u32 o = t->out.r % RB, c = MIN(n, RB - o); memcpy(b, t->out.b + o, c); memcpy((u8 *)b + c, t->out.b, n - c); t->out.r += n; ev_wake(&t->q); return n;
}
static s64 m_write(struct file *f, const void *b, u64 n, s64 *pos) { struct tty *t = f->priv; for (u64 i = 0; i < n; i++) input(t, ((const u8 *)b)[i]); ev_wake(&t->q); return n; }
static int m_poll(struct file *f, struct pollent *e) { struct tty *t = f->priv; ev_add(&t->q, e); return (used(&t->out) ? POLLIN : 0) | POLLOUT | (t->slaves < 0 ? POLLHUP : 0); }
static void t_put(struct tty *t) { if (--t->refs) return; ttys[t->id] = 0; page_free(t->in.b, 4); page_free(t->out.b, 4); kfree(t); }
void vfs_unlink(struct node *);
static void m_release(struct file *f) { struct tty *t = f->priv; t->master_gone = true; if (t->pgrp) { sig_pgrp(t->pgrp, SIGHUP); sig_pgrp(t->pgrp, SIGCONT); } for (struct proc *p = procs; p; p = p->next) if (p->tty == t) p->tty = 0; ev_wake(&t->q); vfs_unlink(t->node); t_put(t); }
static void s_release(struct file *f) { struct tty *t = f->priv; if (!--t->slaves) { t->slaves = -1; ev_wake(&t->q); } t_put(t); }
static void acquire(struct tty *t) { struct proc *p = PROC; if (p->sid == p->pid && !p->tty && !t->sid) { p->tty = t; t->sid = p->sid; t->pgrp = p->pgid; } }
static int s_open(struct file *f) { struct tty *t = f->priv; if (t->master_gone) return -EIO; t->refs++; if (t->slaves < 0) t->slaves = 0; t->slaves++; if (!(f->flags & O_NOCTTY)) acquire(t); return 0; }
static s64 t_ioctl(struct file *f, u32 c, u64 a) {
    struct tty *t = f->priv; void *p = (void *)a;
#define NEED(n, w) if (!user_ok(p, n, w)) return -EFAULT
    switch (c) {
    case 0x5401: NEED(36, true); memcpy(p, &t->t, 36); return 0;
    case 0x5402: case 0x5403: case 0x5404: { NEED(36, false); u32 l = t->t.l; memcpy(&t->t, p, 36); if (c == 0x5404) { t->in.r = t->in.w = 0; t->lines = 0; } if ((l ^ t->t.l) & 2) t->lines = t->t.l & 2 ? used(&t->in) != 0 : 0; t->line_start = t->in.w; ev_wake(&t->q); return 0; }
    case 0x5413: NEED(8, true); memcpy(p, t->ws, 8); return 0;
    case 0x5414: NEED(8, false); if (memcmp(t->ws, p, 8)) { memcpy(t->ws, p, 8); if (t->pgrp) sig_pgrp(t->pgrp, SIGWINCH); } return 0;
    case 0x540f: NEED(4, true); *(int *)p = pid_num(t->pgrp); return 0;
    case 0x5410: { NEED(4, false); int g = pid_real(*(int *)p); if (PROC->ns.pid->level) { struct proc *q = procs; while (q && (q->pgid != g || !pid_seen(q))) q = q->next; if (!q) return -EPERM; } t->pgrp = g; return 0; }     // ^C reaches this group
    case 0x5429: NEED(4, true); *(int *)p = pid_num(t->sid); return 0;
    case 0x540e: acquire(t); return PROC->tty == t ? 0 : -EPERM;
    case 0x5422: if (PROC->tty == t) PROC->tty = 0; return 0;
    case 0x540b: t->in.r = t->in.w = t->line_start = 0; t->lines = 0; return 0;
    case 0x5409: case 0x540a: return 0;
    case 0x541b: NEED(4, true); *(int *)p = used(&t->in); return 0;
    case 0x80045430: NEED(4, true); *(int *)p = t->id; return 0;
    case 0x40045431: return 0;
    }
    return -ENOTTY;
}
static const struct fops s_ops = {.read = s_read, .write = s_write, .poll = s_poll, .ioctl = t_ioctl, .open = s_open, .release = s_release},
    m_ops = {.read = m_read, .write = m_write, .poll = m_poll, .ioctl = t_ioctl, .release = m_release};
static int ptmx_open(struct file *f) {
    int i = 0; while (i < 64 && ttys[i]) i++;
    if (i == 64) return -ENOSPC;
    struct tty *t = ttys[i] = kzalloc(sizeof *t); t->id = i; t->refs = 1; t->in.b = page_alloc(4); t->out.b = page_alloc(4); t->ws[0] = 24; t->ws[1] = 80;
    t->t = (struct termios){.i = 0x4500 & ~0x100, .o = 5, .c = 0xbf, .l = 0x8a3b, .cc = {3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26, 0, 18, 15, 23, 22}}; t->t.i = 0400 | 02000 | 040000;
    char nm[8]; snprintf(nm, 8, "%d", i); t->node = node_new(ptsdir, nm, S_CHR | 0620); t->node->refs--; t->node->fops = &s_ops; t->node->priv = t; t->node->rdev = 136 << 8 | i;
    f->ops = &m_ops; f->priv = t; return 0;
}
static int tty_open(struct file *f) { struct tty *t = PROC->tty; if (!t) return -ENXIO; f->ops = &s_ops; f->priv = t; t->refs++; if (t->slaves < 0) t->slaves = 0; t->slaves++; return 0; }
static const struct fops ptmx_ops = {.open = ptmx_open}, tty_ops = {.open = tty_open};
void pty_init(void) { dev_add("ptmx", &ptmx_ops, 0)->rdev = 0x502; dev_add("tty", &tty_ops, 0)->rdev = 0x500; ptsdir = path_lookup(root, "/dev/pts", true); }
