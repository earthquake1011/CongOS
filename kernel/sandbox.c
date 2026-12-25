// What a program may still do: system call filters (seccomp), capabilities, and user, process, network and IPC namespaces.
// Rights can only be given up here, never gained. What CongOS cannot enforce is refused: mount, host name, cgroup and clock namespaces return EINVAL.
#include "os.h"

// --- System call filters: classic BPF programs that see a copy of the call number and arguments, never memory.
// A filter never changes once installed and keeps the ones before it alive, so threads run theirs without the kernel lock.
struct insn { u16 code; u8 jt, jf; u32 k; };
struct filter { int refs; u32 len, total; struct filter *prev; u64 ok[8]; struct insn p[]; };     // ok: calls that this filter and all before it allow whatever the arguments are
enum { MAXLEN = 4096, MAXPATH = 32768, ARCH = 0xc000003e };
static u64 used;                                                    // bytes in filters, so that programs cannot fill the kernel with them
static bool valid(const struct insn *p, u32 n) {                    // jumps go forward and stay inside, the end is a return, scratch words are written before they are read
    u16 *in = kmalloc(n * 2), have = 0; bool ok = false; if (!in) return false;
    memset(in, 0xff, n * 2);                                        // in[i]: words written on every way to instruction i
    for (u32 i = 0; i < n; i++) {
        u32 k = p[i].k, left = n - i - 1; have &= in[i];
        switch (p[i].code) {
        case 0x20: if (k & 3 || k >= 64) goto out; break;           // load from the call record
        case 0x00: case 0x01: case 0x80: case 0x81: case 0x07: case 0x87: case 0x06: case 0x16: case 0x84: break;
        case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c: case 0x3c: case 0x44: case 0x4c: case 0x54: case 0x5c: case 0x6c: case 0x7c: case 0xa4: case 0xac: break;
        case 0x34: if (!k) goto out; break;
        case 0x64: case 0x74: if (k > 31) goto out; break;
        case 0x02: case 0x03: if (k > 15) goto out; have |= 1 << k; break;
        case 0x60: case 0x61: if (k > 15 || !(have >> k & 1)) goto out; break;
        case 0x05: if (k >= left) goto out; in[i + 1 + k] &= have; have = 0xffff; break;
        case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x35: case 0x3d: case 0x45: case 0x4d:
            if (p[i].jt >= left || p[i].jf >= left) goto out;
            in[i + 1 + p[i].jt] &= have; in[i + 1 + p[i].jf] &= have; have = 0xffff; break;
        default: goto out;
        }
    }
    ok = p[n - 1].code == 0x06 || p[n - 1].code == 0x16;
out: kfree(in); return ok;
}
#define IF(c) if (c) { p += p->jt; __asm__(""); } else p += p->jf; break;     // a real branch: the CPU guesses ahead, twice as fast as waiting for the comparison
static u32 run(const struct insn *p, const u32 *d, u32 known) {     // only the first bytes of the record may be known: then 0 means "it depends"
    u32 a = 0, x = 0, m[16];
    for (;; p++) {
        u32 k = p->k;
        switch (p->code) {
        case 0x20: if (k >= known) return 0; a = d[k / 4]; break;
        case 0x00: a = k; break; case 0x01: x = k; break; case 0x80: a = 64; break; case 0x81: x = 64; break;
        case 0x60: a = m[k]; break; case 0x61: x = m[k]; break; case 0x02: m[k] = a; break; case 0x03: m[k] = x; break;
        case 0x07: x = a; break; case 0x87: a = x; break; case 0x06: return k; case 0x16: return a;
        case 0x04: a += k; break; case 0x0c: a += x; break; case 0x14: a -= k; break; case 0x1c: a -= x; break;
        case 0x24: a *= k; break; case 0x2c: a *= x; break; case 0x34: a /= k; break; case 0x3c: if (!x) return 0; a /= x; break;
        case 0x44: a |= k; break; case 0x4c: a |= x; break; case 0x54: a &= k; break; case 0x5c: a &= x; break;
        case 0x64: a <<= k; break; case 0x6c: a <<= x & 31; break; case 0x74: a >>= k; break; case 0x7c: a >>= x & 31; break;
        case 0xa4: a ^= k; break; case 0xac: a ^= x; break; case 0x84: a = -a; break;
        case 0x05: p += k; break;
        case 0x15: IF(a == k) case 0x1d: IF(a == x)
        case 0x25: IF(a > k) case 0x2d: IF(a > x)
        case 0x35: IF(a >= k) case 0x3d: IF(a >= x)
        case 0x45: IF(a & k) case 0x4d: IF(a & x)
        default: return 0;
        }
    }
}
u32 sec_check(const struct filter *f, const struct regs *r) {       // the strictest answer wins, the newest filter's among equals
    u64 nr = r->rax, none = 0; if (nr < 512 && f->ok[nr / 64] >> (nr & 63) & 1) return SEC_ALLOW;
    struct { u32 nr, arch; u64 ip, a[6]; } d = {r->rax, ARCH, r->rip, {r->rdi, r->rsi, r->rdx, r->r10, r->r8, r->r9}}; u32 best = SEC_ALLOW;
    for (; f && !((nr < 512 ? f->ok[nr / 64] : none) >> (nr & 63) & 1); f = f->prev) { u32 v = run(f->p, (u32 *)&d, 64); if ((s32)(v & 0xffff0000) < (s32)(best & 0xffff0000)) best = v; }
    return best;
}
static bool loud(void) { static u64 at; static int n; u64 now = now_ns(); if (now - at > 1000000000) at = now, n = 0; return n++ < 10; }     // the kernel log is small and slow, programs may not flood it
bool sec_act(struct regs *r, u32 v) {                               // carries out any answer but "allow"; true when the call goes ahead all the same
    u64 nr = r->rax; r->err = -1ull;                                // a refused call is never restarted
    switch (v >> 16) {
    case 0x7ffc: if (loud()) kprintf("%s[%d]: filter logs system call %lu\n", PROC->name, PROC->pid, nr); r->err = nr; return true;
    case 5: r->rax = -(u64)MIN(v & 0xffff, 4095u); return false;
    case 0x7ff0: case 0x7fc0: r->rax = -ENOSYS; return false;       // tracer or supervisor: there never is one
    case 3: if (sig_sys(r, v & 0xffff)) return false; break;
    }
    if (loud()) kprintf("%s[%d]: ended by its filter at system call %lu(%lx, %lx, %lx)\n", PROC->name, cur->tid, nr, r->rdi, r->rsi, r->rdx);
    do_exit(SIGSYS, v >> 16 != 0);
}
struct filter *sec_get(struct filter *f) { if (f) f->refs++; return f; }
void sec_put(struct filter *f) { while (f && !--f->refs) { struct filter *p = f->prev; used -= sizeof *f + f->len * 8ull; kfree(f); f = p; } }
static bool older(struct filter *a, struct filter *f) { for (; f && f != a; f = f->prev) {} return f == a; }    // a is f or was installed before it (0 = no filter)
static s64 sec_install(u32 fl, u64 up) {
    struct { u16 len; u64 p; } h; if (fl & ~0x17u) return -EINVAL;  // TSYNC, LOG, SPEC_ALLOW, TSYNC_ESRCH
    if (!user_ok((void *)up, 16, false)) return -EFAULT;
    memcpy(&h, (void *)up, 16); if (!h.len || h.len > MAXLEN) return -EINVAL;
    if (!cur->cred.nnp && !has_cap(PROC->ns.user, CAP_SYS_ADMIN)) return -EACCES;
    u64 size = sizeof(struct filter) + h.len * 8ull; if (!user_ok((void *)h.p, h.len * 8, false)) return -EFAULT;
    if (used + size > mem_total / 128 || mem_tight(PROC->cls)) return -ENOMEM;
    struct filter *f = kzalloc(size); if (!f) return -ENOMEM;
    used += size; f->refs = 1; f->len = h.len; memcpy(f->p, (void *)h.p, h.len * 8); s64 e = -EINVAL;
    if (!valid(f->p, f->len)) goto fail;
    for (u32 nr = 0; nr < 512; nr++) { u32 d[2] = {nr, ARCH}; if ((run(f->p, d, 8) & 0xffff0000) == SEC_ALLOW) f->ok[nr / 64] |= 1ull << (nr & 63); breathe(); }
    struct thread *me = cur; u32 below = me->sec ? me->sec->total + 4 : 0; e = -ENOMEM; if (f->len + below > MAXPATH) goto fail;     // nothing sleeps from here on
    if (fl & 1) for (struct thread *t = PROC->threads; t; t = t->sibling) if (!older(t->sec, me->sec)) { e = fl & 16 ? -ESRCH : pid_num(t->tid); goto fail; }
    f->total = f->len + below; f->prev = me->sec; if (f->prev) for (int i = 0; i < 8; i++) f->ok[i] &= f->prev->ok[i];
    __atomic_store_n(&me->sec, f, __ATOMIC_RELEASE);                // f->prev takes over this thread's reference
    if (fl & 1) for (struct thread *t = PROC->threads; t; t = t->sibling) if (t != me) { struct filter *o = t->sec; __atomic_store_n(&t->sec, sec_get(f), __ATOMIC_RELEASE); sec_put(o); t->cred.nnp |= me->cred.nnp; }   // the old one lives on below f
    return 0;
fail: sec_put(f); return e;
}
s64 sys_seccomp(u32 op, u32 fl, u64 a) {
    if (op == 1) return sec_install(fl, a);
    if (op != 2 || fl) return -EINVAL;                              // strict mode and supervisors are not offered
    if (!user_ok((void *)a, 4, false)) return -EFAULT;
    switch (*(u32 *)a) { case 0x80000000: case 0: case 0x30000: case 0x50000: case 0x7ffc0000: case SEC_ALLOW: return 0; } return -EOPNOTSUPP;
}
int sec_count(struct filter *f) { int n = 0; for (; f; f = f->prev) n++; return n; }

// --- Capabilities. All files belong to one user, so only these are asked for: chroot, namespaces, filters without no_new_privs, identity maps, reboot, and looking into other programs.
bool has_cap(struct userns *n, int c) {                             // over what belongs to n: held inside it, or by whoever lives where it was made
    struct userns *mine = PROC->ns.user;
    for (; n; n = n->up) { if (n == mine) return cur->cred.eff >> c & 1; if (n->up == mine) return true; }
    return false;
}
void cred_exec(void) { struct cred *c = &cur->cred; u64 p = PROC->ns.user->id[0].in ? 0 : c->inh | c->bound; if (c->nnp) p &= c->perm; c->perm = c->eff = p; }     // user 0 gets back what the bounding set leaves
s64 sys_capget(u32 *h, u32 *d) {
    if (!user_ok(h, 8, true)) return -EFAULT;
    u32 v = h[0]; int pid = h[1], n = v == 0x19980330 ? 1 : 2; if (n == 2 && v != 0x20071026 && v != 0x20080522) { h[0] = 0x20080522; return d ? -EINVAL : 0; }
    struct thread *t = pid ? thread_seen(pid) : cur; if (!t) return -ESRCH;
    if (!d) return 0;
    if (!user_ok(d, n * 12, true)) return -EFAULT;
    struct cred c = t->cred; for (int i = 0; i < n; i++) { d[i * 3] = c.eff >> 32 * i; d[i * 3 + 1] = c.perm >> 32 * i; d[i * 3 + 2] = c.inh >> 32 * i; } return 0;
}
s64 sys_capset(u32 *h, u32 *d) {
    if (!user_ok(h, 8, true)) return -EFAULT;
    u32 v = h[0]; int pid = h[1], n = v == 0x19980330 ? 1 : 2; if (n == 2 && v != 0x20071026 && v != 0x20080522) { h[0] = 0x20080522; return -EINVAL; }
    if (pid && pid != pid_num(cur->tid)) return -EPERM;
    if (!user_ok(d, n * 12, false)) return -EFAULT;
    u64 s[3] = {0}; for (int i = 0; i < n * 3; i++) s[i % 3] |= (u64)d[i] << i / 3 * 32;
    struct cred *c = &cur->cred; for (int i = 0; i < 3; i++) s[i] &= CAP_ALL;
    if (s[1] & ~c->perm || s[0] & ~s[1] || s[2] & ~(c->inh | c->perm) || s[2] & ~(c->inh | c->bound)) return -EPERM;
    c->eff = s[0]; c->perm = s[1]; c->inh = s[2]; return 0;
}
s64 sys_prctl(int op, u64 a, u64 b, u64 c, u64 d) {
    struct thread *t = cur;
    switch (op) {
    case 1: if (a > 64) return -EINVAL; PROC->onparent = a; return 0;
    case 4: return 0;                                               // dumpable: there is no debugger to keep out
    case 3: return 1;
    case 15: { char s[16]; if (!user_ok((void *)a, 1, false)) return -EFAULT; user_str((void *)a, s, 16); s[15] = 0; strlcpy(t->name, s, 16); return 0; }
    case 16: if (!user_ok((void *)a, 16, true)) return -EFAULT; memcpy((void *)a, t->name, 16); return 0;
    case 21: return t->sec ? 2 : 0;
    case 22: return a == 2 ? sec_install(0, b) : -EINVAL;
    case 23: return a > CAP_LAST ? -EINVAL : (s64)(t->cred.bound >> a & 1);
    case 24: if (a > CAP_LAST) return -EINVAL; if (!has_cap(PROC->ns.user, CAP_SETPCAP)) return -EPERM; t->cred.bound &= ~(1ull << a); return 0;
    case 38: if (a != 1 || b || c || d) return -EINVAL; t->cred.nnp = true; return 0;
    case 39: return a || b || c || d ? -EINVAL : t->cred.nnp;
    }
    return -EINVAL;
}

// --- Namespaces. A process belongs to one of each kind; clone() and unshare() make new ones, setns() does not exist.
// user: what capabilities reach. pid: which processes can be seen and signalled. net: only the first has a network, the others not even a loopback. ipc: nothing to share yet (CongOS has no System V IPC), only the name differs.
enum { NEWUSER = 0x10000000, NEWPID = 0x20000000, NEWNET = 0x40000000, NEWIPC = 0x08000000 };
static struct userns user0 = {.refs = 1, .num = NS_FIRST + 2, .id = {{0, 0, ~0u, 0, true}, {0, 0, ~0u, 0, true}}}; static struct pidns pid0 = {.refs = 1, .num = NS_FIRST + 1}; static u32 last = NS_FIRST + 15;
const struct nsset ns0 = {&user0, &pid0, &pid0, NET_FIRST, NS_FIRST + 4};
static void user_put(struct userns *n) { while (n && !--n->refs) { struct userns *u = n->up; kfree(n); n = u; } }
static void pid_put(struct pidns *n) { while (n && !--n->refs) { struct pidns *u = n->up; kfree(n); n = u; } }
void ns_put(struct nsset *n) { user_put(n->user); pid_put(n->pid); pid_put(n->kids); }
s64 ns_make(u64 fl, bool child, struct nsset *n) {                  // a copy of the caller's set, or that of a child, with everything in fl made anew
    struct nsset *o = &PROC->ns; fl &= NEWUSER | NEWPID | NEWNET | NEWIPC; struct userns *u = 0; struct pidns *q = 0;
    if (fl & NEWUSER) {
        if (PROC->fs->root != root || o->user->id[0].in == NOBODY || o->user->id[1].in == NOBODY) return -EPERM;     // it would hand chroot() back to somebody locked in
        if (o->user->level >= 32) return -ENOSPC;
    } else if (fl && !has_cap(o->user, CAP_SYS_ADMIN)) return -EPERM;
    if (fl & NEWPID && (o->kids != o->pid || o->pid->level >= 32)) return o->kids != o->pid ? -EINVAL : -ENOSPC;
    if (fl & NEWUSER) { if (!(u = kzalloc(sizeof *u))) return -ENOMEM; u->refs = 1; u->up = o->user; u->up->refs++; u->level = u->up->level + 1; u->num = ++last; u->id[0].in = u->id[1].in = NOBODY; } else (u = o->user)->refs++;
    if (fl & NEWPID) { if (!(q = kzalloc(sizeof *q))) { user_put(u); return -ENOMEM; } q->refs = 1; q->up = o->kids; q->up->refs++; q->level = q->up->level + 1; q->num = ++last; } else (q = o->kids)->refs++;
    struct pidns *own = child ? q : o->pid; own->refs++; *n = (struct nsset){u, own, q, o->net, o->ipc};
    if (fl & NEWNET) n->net = ++last;
    if (fl & NEWIPC) n->ipc = ++last;
    return 0;
}
s64 sys_unshare(u64 fl) {
    struct proc *p = PROC; struct nsset n; if (fl & ~0x78050f00ull) return -EINVAL;
    if (fl && p->nthreads > 1) return -EINVAL;                      // namespaces, files and directories belong to the whole process here
    if (fl & 0x200 || fl & NEWUSER) { struct fs *f = fs_copy(p->fs); if (!f) return -ENOMEM; s64 e = ns_make(fl, false, &n); if (e) { fs_put(f); return e; } fs_put(p->fs); p->fs = f; }
    else { s64 e = ns_make(fl, false, &n); if (e) return e; }
    ns_put(&p->ns); p->ns = n; if (fl & NEWUSER) cred_full(cur); return 0;
}
void cred_full(struct thread *t) { bool nnp = t->cred.nnp; t->cred = (struct cred){CAP_ALL, CAP_ALL, 0, CAP_ALL, nnp}; }
// Process numbers inside a namespace start at 1 because the number of its first process is subtracted; the real ones only ever grow, so this is unique and can be undone.
bool pid_within(struct pidns *in, struct pidns *n) { while (n && n->level > in->level) n = n->up; return n == in; }
int pid_num(int real) { int v = real - (PROC ? PROC->ns.pid->base : 0); return v > 0 ? v : 0; }
int pid_real(int v) { return v + PROC->ns.pid->base; }
int pid_seen(struct proc *p) { return p && (!PROC || pid_within(PROC->ns.pid, p->ns.pid)) ? pid_num(p->pid) : 0; }       // 0 = the caller cannot see it
struct proc *proc_seen(int v) { struct proc *p = v > 0 ? proc_find(pid_real(v)) : 0; return pid_seen(p) ? p : 0; }
struct thread *thread_seen(int v) { if (v > 0) for (struct proc *p = procs; p; p = p->next) if (pid_seen(p)) for (struct thread *t = p->threads; t; t = t->sibling) if (t->tid == pid_real(v)) return t; return 0; }
bool may_inspect(struct proc *q) {                                  // open files, memory layout and directories of another process
    if (q == PROC || !q->threads) return true;
    return (q->ns.user == PROC->ns.user && !(q->threads->cred.perm & ~cur->cred.perm)) || has_cap(q->ns.user, CAP_SYS_PTRACE);
}

// --- Identity maps: /proc/PID/uid_map, gid_map and setgroups. There is one real user, 0; a namespace may show it under another number.
static const struct fops map_ops;
static struct proc *map_owner(struct file *f) { struct proc *p = proc_find((int)((u64)f->priv >> 2)); return pid_seen(p) ? p : 0; }
static s64 map_read(struct file *f, void *b, u64 n, s64 *pos) {
    struct proc *p = map_owner(f); int k = (u64)f->priv & 3, l; char s[64]; if (!p) return -ESRCH;
    struct userns *u = p->ns.user; struct idmap *m = &u->id[k & 1];
    if (k == 2) l = snprintf(s, 64, "%s\n", u->nogroups ? "deny" : "allow"); else l = m->set ? snprintf(s, 64, "%10u %10u %10u\n", m->first, m->out, m->n) : 0;
    if (*pos < 0 || *pos >= l) return 0;
    n = MIN(n, (u64)(l - *pos)); memcpy(b, s + *pos, n); *pos += n; return n;
}
static s64 map_write(struct file *f, const void *b, u64 n, s64 *pos) {
    struct proc *p = map_owner(f); int k = (u64)f->priv & 3; char s[64]; if (!p) return -ESRCH;
    if (*pos || !n || n > 63) return -EINVAL;
    memcpy(s, b, n); s[n] = 0; struct userns *u = p->ns.user, *mine = PROC->ns.user; struct idmap *m = &u->id[k & 1]; if (!u->up || !has_cap(u, CAP_SYS_ADMIN)) return -EPERM;
    if (k == 2) { bool deny = !strncmp(s, "deny", 4); if (!deny && strncmp(s, "allow", 5)) return -EINVAL; if (deny ? u->id[1].set : u->nogroups) return -EPERM; u->nogroups = deny; return n; }
    if (m->set || (mine != u && mine != u->up)) return -EPERM;
    u32 v[3]; char *c = s; for (int i = 0; i < 3; i++) { while (*c == ' ' || *c == '\t') c++; u64 x = 0; if (*c < '0' || *c > '9') return -EINVAL; while (*c >= '0' && *c <= '9') if ((x = x * 10 + *c++ - '0') > ~0u) return -EINVAL; v[i] = x; }
    while (*c == ' ' || *c == '\n') c++;
    if (*c || !v[2] || (u64)v[0] + v[2] > ~0u || (u64)v[1] + v[2] > ~0u) return -EINVAL;
    struct idmap *o = &u->up->id[k & 1]; if (v[1] < o->first || (u64)v[1] + v[2] > (u64)o->first + o->n) return -EPERM;     // only what the outer namespace has itself
    bool self = v[2] == 1 && v[1] == o->in && (!k || u->nogroups); if (!self && !(mine == u->up && cur->cred.eff >> (k ? 6 : 7) & 1)) return -EPERM;    // more than oneself: CAP_SETGID, CAP_SETUID outside
    *m = (struct idmap){o->in != NOBODY && o->in - v[1] < v[2] ? v[0] + o->in - v[1] : NOBODY, v[0], v[2], v[1], true}; return n;
}
static const struct fops map_ops = {.read = map_read, .write = map_write};
void map_node(struct node *n, int pid, int kind) { n->fops = &map_ops; n->priv = (void *)((u64)pid << 2 | kind); }
