// Processes and threads: clone, exec, exit, wait, signals, futexes.
#include "os.h"
struct proc *procs, *init_proc; static int next_pid = 1; static u32 fpu_size = 832; static u64 xcr0 = 7;
struct proc *proc_find(int pid) { for (struct proc *p = procs; p; p = p->next) if (p->pid == pid) return p; return 0; }

// FPU state is switched eagerly; the kernel itself never touches vector registers.
static void xsave(void *p) { __asm__ volatile("xsave64 (%0)" :: "r"(p), "a"(-1), "d"(-1) : "memory"); }
static void xrstor(void *p) { __asm__ volatile("xrstor64 (%0)" :: "r"(p), "a"(-1), "d"(-1) : "memory"); }
static void *fpu_new(void) { u8 *f = kzalloc(4096); *(u16 *)f = 0x37f; *(u32 *)(f + 24) = 0x1f80; return f; }
void syscall_entry(void);
void proc_cpu_init(void) {
    u64 c4; __asm__ volatile("mov %%cr4,%0" : "=r"(c4)); u32 r[4]; cpuid(7, 0, r);
    c4 |= 1 << 9 | 1 << 10 | 1 << 18 | (r[1] & 1 ? 1 << 16 : 0);    // OSFXSR, OSXMMEXCPT, OSXSAVE, FSGSBASE
    __asm__ volatile("mov %0,%%cr4" :: "r"(c4));
    u64 c0; __asm__ volatile("mov %%cr0,%0" : "=r"(c0)); c0 = (c0 & ~0xcull) | 1 << 16 | 2; __asm__ volatile("mov %0,%%cr0" :: "r"(c0));  // no EM/TS; WP, MP
    cpuid(13, 0, r); xcr0 = r[0] & 7; __asm__ volatile("xsetbv" :: "a"((u32)xcr0), "d"(0), "c"(0));
    cpuid(13, 0, r); fpu_size = r[1];
    wrmsr(0xc0000080, rdmsr(0xc0000080) | 1);
    wrmsr(0xc0000081, 0x1bull << 48 | 8ull << 32); wrmsr(0xc0000082, (u64)syscall_entry); wrmsr(0xc0000084, 0x40700);
}
void proc_switch(struct thread *p, struct thread *n) {
    struct cpu *c = this_cpu();
    if (p->fpu) { xsave(p->fpu); p->fs_base = rdmsr(0xc0000100); p->gs_base = rdmsr(0xc0000102); }
    u64 cr3 = n->proc && n->proc->mm ? n->proc->mm->cr3 : kernel_cr3;
    if (c->cr3 != cr3) { c->cr3 = cr3; write_cr3(cr3); }
    if (n->fpu) { xrstor(n->fpu); wrmsr(0xc0000100, n->fs_base); wrmsr(0xc0000102, n->gs_base); }
}
void regs_return(void); void user_return(struct regs *);
static void user_start(void *a) {                                   // first run of a new user thread
    struct regs r = *cur->uregs; kfree(cur->uregs); cur->uregs = 0; user_return(&r);       // it may have been killed before it ever ran
    __asm__ volatile("cli"); kernel_unlock();
    __asm__ volatile("mov %0,%%rsp; jmp regs_return" :: "r"(&r));
    __builtin_unreachable();
}
static struct thread *uthread_new(struct proc *p, struct regs *r) {
    struct thread *t = thread_new(p->name, user_start, 0); if (!t) return 0; t->cls = p->cls;
    t->proc = p; t->fpu = fpu_new(); t->uregs = kmalloc(sizeof *r); *t->uregs = *r;
    t->cred = cur->cred; t->sec = sec_get(cur->sec); t->sibling = p->threads; p->threads = t; p->nthreads++; p->mm->users++; return t;
}

struct ehdr { u8 id[16]; u16 type, mach; u32 ver; u64 entry, phoff, shoff; u32 flags; u16 ehsz, phsz, phnum, shsz, shnum, shstr; };
struct phdr { u32 type, flags; u64 off, va, pa, filesz, memsz, align; };
static s64 load_elf(struct mm *m, struct node *n, struct ehdr *eh, struct phdr *ph, u64 base, u64 *bias, u64 *end) {
    u64 lo = ~0ull, hi = 0;
    for (int i = 0; i < eh->phnum; i++) if (ph[i].type == 1) { lo = MIN(lo, ALIGN_DOWN(ph[i].va, PAGE)); hi = MAX(hi, ph[i].va + ph[i].memsz); }
    if (hi <= lo) return -ENOEXEC;
    u64 b = 0;
    if (eh->type == 3) { s64 r = vm_map(m, base, hi - lo, 0, MAP_PRIVATE | MAP_ANON, 0, 0, 0); if (r < 0) return r; b = r - lo; }
    for (int i = 0; i < eh->phnum; i++) if (ph[i].type == 1) {
        u64 s = ALIGN_DOWN(ph[i].va + b, PAGE), fe = ph[i].va + b + ph[i].filesz, me = ALIGN_UP(ph[i].va + b + ph[i].memsz, PAGE), fp = ALIGN_UP(fe, PAGE);
        u32 prot = (ph[i].flags & 4 ? PROT_READ : 0) | (ph[i].flags & 2 ? PROT_WRITE : 0) | (ph[i].flags & 1 ? PROT_EXEC : 0); s64 r = 0;
        if (ph[i].filesz) r = vm_map(m, s, fe - s, prot, MAP_PRIVATE | MAP_FIXED, 0, n, ALIGN_DOWN(ph[i].off, PAGE)); else fp = s;
        if (r >= 0 && me > fp) r = vm_map(m, fp, me - fp, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANON, 0, 0, 0);
        if (r < 0) return r;
        if (ph[i].filesz && ph[i].memsz > ph[i].filesz && fe & 0xfff && prot & PROT_WRITE) {   // clear the tail of the last file page
            if (!vm_fault(m, fe, true, false)) return -EIO;
            u64 *p = pte_get(P2V(m->cr3), fe, false); memset((u8 *)P2V(*p & PTE_ADDR) + (fe & 0xfff), 0, PAGE - (fe & 0xfff));
        }
    }
    *bias = b; *end = hi + b; return 0;
}
static int copy_strs(char **v, char *buf, u64 *used, u64 cap, bool user) {
    int n = 0;
    for (;; n++) {
        if (user && !user_ok(v + n, 8, false)) return -EFAULT;
        if (!v[n]) return n;
        if (user) { s64 l = user_str(v[n], buf + *used, cap - *used); if (l < 0) return l == -ENAMETOOLONG ? -E2BIG : l; *used += l + 1; }
        else { u64 l = strlen(v[n]) + 1; memcpy(buf + *used, v[n], l); *used += l; }
    }
}
#define ARG_ORDER 6
s64 proc_exec(struct regs *r, const char *path0, char **argv, char **envp) {
    struct proc *p = PROC; bool user = p->mm != 0; char path[1024]; strlcpy(path, path0, sizeof path);
    char *s = page_alloc(ARG_ORDER); u64 used = 0, cap = PAGE << ARG_ORDER; int argc, envc; s64 e; struct mm *m = 0; struct node *n = 0, *in = 0; struct phdr *ph = 0, *iph = 0;
    if (!s) return -ENOMEM;
    if ((argc = copy_strs(argv, s, &used, cap, user)) < 0) { e = argc; goto fail; }
    u64 envoff = used; if ((envc = copy_strs(envp, s, &used, cap, user)) < 0) { e = envc; goto fail; }
    struct ehdr eh, ieh;
    for (int depth = 0;; depth++) {
        if (n) node_put(n);
        n = path_lookup(p->fs->cwd, path, true); if (IS_ERR(n)) { e = (s64)n; n = 0; goto fail; }
        e = -EACCES; if ((n->mode & S_MT) != S_REG || !(n->mode & 0111)) goto fail;
        e = -ENOEXEC; if (node_read(n, &eh, sizeof eh, 0) < 4) goto fail;
        if (eh.id[0] == '#' && eh.id[1] == '!') {                   // script: argv becomes interpreter [arg] path rest...
            char line[256] = {0}, *i, *a = 0; if (depth > 4) goto fail;
            node_read(n, line, 255, 2); char *nl = strchr(line, '\n'); if (nl) *nl = 0;
            for (i = line; *i == ' '; i++);
            if ((a = strchr(i, ' '))) { *a++ = 0; while (*a == ' ') a++; if (!*a) a = 0; }
            u64 first = argc ? strlen(s) + 1 : 0, l1 = strlen(i) + 1, l2 = a ? strlen(a) + 1 : 0, l3 = strlen(path) + 1, add = l1 + l2 + l3;
            e = -E2BIG; if (used - first + add > cap) goto fail;
            memmove(s + add, s + first, used - first); memcpy(s, i, l1); if (a) memcpy(s + l1, a, l2); memcpy(s + l1 + l2, path, l3);
            argc += (argc ? 0 : 1) + 1 + !!a; used += add - first; envoff += add - first; strlcpy(path, i, sizeof path); continue;
        }
        break;
    }
    if (memcmp(eh.id, "\177ELF\2\1", 6) || eh.mach != 62 || eh.phsz != sizeof *ph || eh.phnum > 64) goto fail;
    ph = kmalloc(eh.phnum * sizeof *ph); if (node_read(n, ph, eh.phnum * sizeof *ph, eh.phoff) < 0) goto fail;
    if (!(m = mm_new())) { e = -ENOMEM; goto fail; } u64 bias, end, ibias = 0, iend, entry;
    if ((e = load_elf(m, n, &eh, ph, 0x555555554000ull, &bias, &end)) < 0) goto fail;
    entry = eh.entry + bias; m->brk0 = m->brk = ALIGN_UP(end, PAGE); u64 phva = 0;
    for (int i = 0; i < eh.phnum; i++) {
        if (ph[i].type == 1 && eh.phoff >= ph[i].off && eh.phoff < ph[i].off + ph[i].filesz) phva = ph[i].va + eh.phoff - ph[i].off + bias;
        if (ph[i].type == 3) {
            char ip[256] = {0}; node_read(n, ip, MIN(ph[i].filesz, 255), ph[i].off);
            in = path_lookup(p->fs->cwd, ip, true); if (IS_ERR(in)) { e = (s64)in; in = 0; goto fail; }
            e = -ENOEXEC; if (node_read(in, &ieh, sizeof ieh, 0) < (s64)sizeof ieh || memcmp(ieh.id, "\177ELF", 4) || ieh.phnum > 64) goto fail;
            iph = kmalloc(ieh.phnum * sizeof *iph); node_read(in, iph, ieh.phnum * sizeof *iph, ieh.phoff);
            if ((e = load_elf(m, in, &ieh, iph, 0, &ibias, &iend)) < 0) goto fail;
            entry = ieh.entry + ibias;
        }
    }
    u64 top = 0x7ffffffde000ull, size = 8 << 20;
    if ((e = vm_map(m, top - size, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, 0, 0, 0)) < 0) goto fail;

    // Point of no return: other threads go away, the new address space comes in.
    for (struct thread *t = p->threads; t; t = t->sibling) if (t != cur) { t->sigpend |= 1ull << (SIGKILL - 1); thread_wake(t); }
    while (p->nthreads > 1) sleep_ns(100000);
    struct mm *old = p->mm; p->mm = m; m->users = 1; this_cpu()->cr3 = m->cr3; write_cr3(m->cr3); if (old) { old->users--; mm_put(old); }
    if (p->vforked) { *p->vforked = false; p->vforked = 0; wake_all(&p->vforkq); }
    for (int i = 0; i < p->nfds; i++) if (p->fds[i] && p->cloexec[i]) fd_close(i);
    for (int i = 0; i < 64; i++) if (p->sig[i].handler > 1) p->sig[i] = (struct sigact){0};
    cred_exec(); if (p->exe) node_put(p->exe);
    p->exe = n; node_get(n);
    char *bn = strrchr(path, '/'); strlcpy(p->name, bn ? bn + 1 : path, sizeof p->name); strlcpy(cur->name, p->name, sizeof cur->name);
    kfree(p->cmdline); p->cmdlen = MIN(envoff, 2048); p->cmdline = kmalloc(p->cmdlen + 1); memcpy(p->cmdline, s, p->cmdlen);

    u64 sp = top - 64; u8 *rnd = (u8 *)(sp -= 16); rng_bytes(rnd, 16);
    u64 fn = sp -= strlen(path) + 1; strlcpy((char *)fn, path, sizeof path);
    u64 plat = sp -= 8; memcpy((void *)plat, "x86_64", 7);
    u64 strs = sp -= used; memcpy((void *)strs, s, used); sp = ALIGN_DOWN(sp, 16);
    u32 id[4]; cpuid(1, 0, id);
    u64 aux[] = {3, phva, 4, sizeof *ph, 5, eh.phnum, 6, PAGE, 7, in ? ibias : 0, 8, 0, 9, eh.entry + bias, 11, 0, 12, 0, 13, 0, 14, 0, 15, plat, 16, id[3], 17, 100, 23, 0, 25, (u64)rnd, 26, 2, 31, fn, 0, 0};
    u64 words = 1 + argc + 1 + envc + 1 + NELEM(aux); if (words & 1) sp -= 8;
    u64 *w = (u64 *)sp - words, *q = w; char *c = (char *)strs; *q++ = argc;
    for (int i = 0; i < argc; i++) { *q++ = (u64)c; c += strlen(c) + 1; } *q++ = 0;
    for (int i = 0; i < envc; i++) { *q++ = (u64)c; c += strlen(c) + 1; } *q++ = 0;
    memcpy(q, aux, sizeof aux);
    memset(r, 0, sizeof *r); r->rip = entry; r->rsp = (u64)w; r->cs = 0x2b; r->ss = 0x23; r->rflags = 0x202; r->err = -1ull;
    struct thread *t = cur; t->clear_tid = t->robust = t->alt_sp = 0; t->alt_flags = 2;
    if (!t->fpu) t->fpu = fpu_new(); else { memset(t->fpu, 0, 1024); *(u16 *)t->fpu = 0x37f; *(u32 *)((u8 *)t->fpu + 24) = 0x1f80; }
    xrstor(t->fpu); wrmsr(0xc0000100, 0); wrmsr(0xc0000102, 0);
    e = 0; m = 0;
fail:
    if (m) mm_put(m);
    if (n) node_put(n);
    if (in) node_put(in);
    kfree(ph); kfree(iph); page_free(s, ARG_ORDER); return e;
}
int proc_class(struct proc *p) { return p->cls; }
static bool within(struct proc *p, struct proc *top) { for (int i = 0; p && i < 64; p = p->parent, i++) if (p == top) return true; return false; }
void set_class(struct proc *top, int cls) { for (struct proc *p = procs; p; p = p->next) if (p == top || (p->cls && cls && within(p, top))) { p->cls = cls; for (struct thread *t = p->threads; t; t = t->sibling) if (t->state != T_RUN || t == cur) t->cls = cls; } }   // queued threads change class the next time they are created or woken
struct fs *fs_copy(struct fs *o) { struct fs *f = kmalloc(sizeof *f); if (f) { *f = *o; f->refs = 1; node_get(f->root); node_get(f->cwd); } return f; }
void fs_put(struct fs *f) { if (f && !--f->refs) { node_put(f->root); node_put(f->cwd); kfree(f); } }
static struct proc *proc_new(struct proc *parent, const struct nsset *ns) {
    struct proc *p = kzalloc(sizeof *p); p->ns = *ns; if (!p->ns.pid->init) { p->ns.pid->init = p; p->ns.pid->base = next_pid - 1; }
    p->pid = next_pid++; p->parent = parent; p->sig = kzalloc(sizeof(struct sigact) * 65); p->start = now_ns(); p->rlim_stack = 8 << 20; p->cls = !parent ? 0 : parent->cls ? parent->cls : 2; nprocs++;
    p->next = procs; procs = p; return p;
}
static void init_main(void *path) {
    struct proc *p = init_proc = PROC; char *argv[] = {path, 0}, *envp[] = {"PATH=/bin:/usr/bin", "HOME=/root", "TERM=xterm-256color", "USER=root", "LANG=C.UTF-8", "SHELL=/bin/sh", 0};
    struct fs f0 = {1, root, root, 022}; p->fs = fs_copy(&f0); cred_full(cur); p->pgid = p->sid = p->pid;
    struct file *f = file_open(root, "/dev/kmsg", O_RDWR, 0); f->refs = 3; for (int i = 0; i < 3; i++) fd_install(f, false, 0);
    struct regs r; s64 e = proc_exec(&r, path, argv, envp); if (e < 0) panic("cannot run %s: error %ld", (char *)path, (long)-e);
    __asm__ volatile("cli"); kernel_unlock(); __asm__ volatile("mov %0,%%rsp; jmp regs_return" :: "r"(&r)); __builtin_unreachable();
}
void proc_spawn_init(const char *path) {
    struct proc *p = proc_new(0, &ns0); struct thread *t = thread_new("init", init_main, (void *)path); t->proc = p; p->threads = t; p->nthreads = 1; t->tid = p->pid; thread_ready(t);
}
// Gives back what a process holds, then the process itself once nobody waits for it.
static void strip(struct proc *p) {
    for (int i = 0; i < p->nfds; i++) { struct file *f = p->fds[i]; p->fds[i] = 0; if (f) file_put(f); }
    kfree(p->fds); kfree(p->cloexec); p->fds = 0; p->cloexec = 0; p->nfds = 0; fs_put(p->fs); p->fs = 0; if (p->exe) node_put(p->exe); p->exe = 0;
}
static void proc_free(struct proc *c) {
    for (struct proc **l = &procs; *l; l = &(*l)->next) if (*l == c) { *l = c->next; break; }
    if (c->ns.pid->init == c) c->ns.pid->dead = true;
    nprocs--; ns_put(&c->ns); kfree(c->sig); kfree(c->cmdline); kfree(c);
}
s64 do_clone(struct regs *r, u64 fl, u64 sp, int *ptid, int *ctid, u64 tls, int exitsig) {
    struct proc *p = PROC, *c = p; bool thread = fl & 0x10000;
    if (p->cls && (nprocs > MIN(4096, (int)(mem_total >> 19)) || mem_tight(p->cls))) return -EAGAIN;      // a fork bomb runs into this and leaves room for everyone else
    if (fl & 0x80000 && tls >= USER_TOP) return -EPERM;
    if (fl & 0x06020080) return -EINVAL;                            // mount, host name, cgroup and clock namespaces: there are none
    if (thread ? fl & 0x78000000 || p->ns.kids != p->ns.pid : (fl & 0x10000200) == 0x10000200) return -EINVAL;
    if (!thread) {
        struct nsset ns; if (p->ns.kids->dead) return -ENOMEM; s64 e = ns_make(fl, true, &ns); if (e) return e;
        c = proc_new(p, &ns); memcpy(c->name, p->name, 16); c->pgid = p->pgid; c->sid = p->sid; c->tty = p->tty; c->exit_signal = exitsig;
        if (fl & 0x100) { c->mm = p->mm; p->mm->refs++; } else { mm_lock(p->mm); c->mm = mm_fork(p->mm); mm_unlock(p->mm); if (!c->mm) { proc_free(c); return -ENOMEM; } }
        if (fl & 0x200) (c->fs = p->fs)->refs++; else c->fs = fs_copy(p->fs);
        if ((c->exe = p->exe)) node_get(c->exe);
        memcpy(c->sig, p->sig, sizeof(struct sigact) * 65); if (fl >> 32) for (int i = 0; i < 64; i++) if (c->sig[i].handler > 1) c->sig[i] = (struct sigact){0};     // CLEAR_SIGHAND
        c->cmdline = kmalloc(p->cmdlen + 1); c->cmdlen = p->cmdlen; memcpy(c->cmdline, p->cmdline, p->cmdlen);
        c->nfds = p->nfds; c->fds = kzalloc(p->nfds * 8 + 8); c->cloexec = kzalloc(p->nfds + 1); memcpy(c->cloexec, p->cloexec, p->nfds);
        for (int i = 0; i < p->nfds; i++) if ((c->fds[i] = p->fds[i])) file_get(c->fds[i]);
    }
    struct regs n = *r; n.rax = 0; if (sp) n.rsp = sp;
    struct thread *t = uthread_new(c, &n); if (!t) { if (!thread) { strip(c); mm_put(c->mm); proc_free(c); } return -ENOMEM; }
    xsave(t->fpu); t->fs_base = fl & 0x80000 ? tls : rdmsr(0xc0000100); t->gs_base = rdmsr(0xc0000102); t->sigmask = cur->sigmask; t->alt_flags = 2;
    if (!thread) { t->tid = c->pid; t->alt_sp = cur->alt_sp; t->alt_size = cur->alt_size; t->alt_flags = cur->alt_flags; if (fl & 0x10000000) cred_full(t); } else t->tid = next_pid++;
    int id = pid_num(t->tid), own = t->tid - c->ns.pid->base;       // the new namespace has its own number for it
    if (fl & 0x100000 && ptid && user_ok(ptid, 4, true)) *ptid = id;
    if (fl & 0x200000) t->clear_tid = (u64)ctid;
    if (fl & 0x1000000 && ctid) {                                   // CHILD_SETTID must land in the child's memory
        if (c->mm == p->mm) { if (user_ok(ctid, 4, true)) *ctid = own; }
        else if (!((u64)ctid & 3) && vm_fault(c->mm, (u64)ctid, true, false)) { u64 *e = pte_get(P2V(c->mm->cr3), (u64)ctid, false); *(int *)((u8 *)P2V(*e & PTE_ADDR) + ((u64)ctid & 0xfff)) = own; }
    }
    if (fl & 0x4000) { bool wait = true; c->vforked = &wait; thread_ready(t); while (wait) wait_on(&c->vforkq, 0); }          // the child may be gone completely when this returns
    else thread_ready(t);
    return id;
}

// Futexes. A word in private memory is identified by address space and address, one in shared memory by the object behind it.
// Physical addresses would not do: after fork() the first write moves a private page while threads are waiting on it.
static struct waitq fq[256]; struct fkey { u64 obj, off; };
static struct waitq *fbucket(u32 *a, struct fkey *k, bool private) {
    if ((u64)a & 3 || (u64)a >= USER_TOP) return 0; k->obj = (u64)PROC->mm; k->off = (u64)a;
    if (!private && !vm_shared(PROC->mm, (u64)a, &k->obj, &k->off)) return 0;
    return &fq[(k->off >> 2 ^ k->off >> 12 ^ k->obj >> 5) & 255];
}
static int futex_wake(u32 *a, u32 n, bool private) {
    struct fkey k; struct waitq *q = fbucket(a, &k, private); if (!q) return -EFAULT; u32 c = 0;
    for (struct thread *t = q->head, *x; t && c < n; t = x) { x = t->next; if (t->futex_key == k.off && t->futex_obj == k.obj) { t->futex_key = 0; thread_wake(t); c++; } }
    return c;
}
s64 do_futex(u32 *a, int op, u32 val, u64 to, u32 *b, u32 v3) {
    bool real = op & 256, pv = op & 128; op &= 127; struct fkey k, k2; struct waitq *q, *q2;
    switch (op) {
    case 0: case 9: {
        if (!(q = fbucket(a, &k, pv))) return -EFAULT;
        if (!user_ok(a, 4, false)) return -EFAULT;
        if (*(volatile u32 *)a != val) return -EAGAIN;
        u64 dl = 0;
        if (to) { if (!user_ok((void *)to, 16, false)) return -EFAULT; dl = ts_ns((u64 *)to); if (op == 0) dl += now_ns(); else if (real) { u64 off = wall_ns() - now_ns(); dl = dl > off ? dl - off : 1; } dl = MAX(dl, 1); }
        if (sig_pending()) return -ERESTART;
        cur->futex_key = k.off; cur->futex_obj = k.obj; bool ok = wait_on(q, dl); bool woken = !cur->futex_key; cur->futex_key = 0;
        return woken ? 0 : !ok ? -ETIMEDOUT : sig_pending() ? (to ? -EINTR : -ERESTART) : 0;
    }
    case 1: case 10: return futex_wake(a, val, pv);
    case 3: case 4: {
        if (!(q = fbucket(a, &k, pv)) || !(q2 = fbucket(b, &k2, pv))) return -EFAULT;
        if (op == 4 && !user_ok(a, 4, false)) return -EFAULT;
        if (op == 4 && *(volatile u32 *)a != v3) return -EAGAIN;
        int n = futex_wake(a, val, pv); u32 moved = 0;
        for (struct thread *t = q->head, *x; t && moved < (u32)to; t = x) {
            x = t->next; if (t->futex_key != k.off || t->futex_obj != k.obj) continue;
            for (struct thread **p = &q->head; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
            t->next = 0; t->futex_key = k2.off; t->futex_obj = k2.obj; t->wq = q2; struct thread **p = &q2->head; while (*p) p = &(*p)->next; *p = t; moved++;
        }
        return n + moved;
    }
    case 6: case 13: case 8: {                                      // LOCK_PI: the word holds the number of the thread that has the lock; whoever lets go hands it to the first that waits. Nobody gets more processor time for holding one
        if (!(q = fbucket(a, &k, pv))) return -EFAULT; u64 dl = 0; if (to && op != 8) { if (!user_ok((void *)to, 16, false)) return -EFAULT; dl = ts_ns((u64 *)to); if (op == 6 || real) { u64 off = wall_ns() - now_ns(); dl = dl > off ? dl - off : 1; } dl = MAX(dl, 1); }
        u32 me = pid_num(cur->tid); for (bool waited = false;;) {
            if (!user_ok(a, 4, true)) return -EFAULT; u32 v = __atomic_load_n(a, __ATOMIC_SEQ_CST), own = v & 0x3fffffff; if (own == me) return waited ? 0 : -EDEADLK; bool more = false, lives = !pv; for (struct thread *t = q->head; t; t = t->next) more |= t->futex_key == k.off && t->futex_obj == k.obj; for (struct thread *t = PROC->threads; t && own; t = t->sibling) lives |= pid_num(t->tid) == (int)own;
            if (!own || (!lives && waited)) { if (__atomic_compare_exchange_n(a, &v, me | (own ? 1u << 30 : v & 1u << 30) | (more ? 1u << 31 : 0), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return 0; continue; } if (!lives) return -ESRCH; if (op == 8) return -EAGAIN;
            if (!(v >> 31) && !__atomic_compare_exchange_n(a, &v, v | 1u << 31, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) continue; if (dl && now_ns() >= dl) return -ETIMEDOUT; if (sig_pending()) return -ERESTART;
            u64 look = now_ns() + 1000000000; cur->futex_key = k.off; cur->futex_obj = k.obj; wait_on(q, dl ? MIN(dl, look) : look); cur->futex_key = 0; waited = true; } }      // looks once a second whether the owner still lives
    case 7: {                                                       // UNLOCK_PI
        if (!(q = fbucket(a, &k, pv))) return -EFAULT; for (;;) { if (!user_ok(a, 4, true)) return -EFAULT; u32 v = __atomic_load_n(a, __ATOMIC_SEQ_CST); if ((v & 0x3fffffff) != (u32)pid_num(cur->tid)) return -EPERM; struct thread *w = 0; bool more = false; for (struct thread *t = q->head; t; t = t->next) if (t->futex_key == k.off && t->futex_obj == k.obj) { if (w) more = true; else w = t; }
            if (!__atomic_compare_exchange_n(a, &v, w ? pid_num(w->tid) | (more ? 1u << 31 : 0) : 0, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) continue; if (w) { w->futex_key = 0; thread_wake(w); } return 0; } }
    case 5: {                                                       // WAKE_OP
        if (!user_ok(b, 4, true)) return -EFAULT;
        u32 o = v3 >> 28 & 7, c = v3 >> 24 & 15, arg = v3 >> 12 & 0xfff, cmp = v3 & 0xfff, old = *(volatile u32 *)b; if (v3 >> 31) arg = 1u << arg;
        *(volatile u32 *)b = o == 0 ? arg : o == 1 ? old + arg : o == 2 ? old | arg : o == 3 ? old & ~arg : old ^ arg;
        bool y = c == 0 ? old == cmp : c == 1 ? old != cmp : c == 2 ? (s32)old < (s32)cmp : c == 3 ? (s32)old <= (s32)cmp : c == 4 ? (s32)old > (s32)cmp : (s32)old >= (s32)cmp;
        int n = futex_wake(a, val, pv); return y ? n + futex_wake(b, (u32)to, pv) : n;
    }
    }
    return -ENOSYS;
}

// Exit and wait.
void do_exit(int code, bool group) {
    struct proc *p = PROC; struct thread *t = cur;
    if (group && !p->exiting) { p->exiting = true; p->exit_code = code; for (struct thread *o = p->threads; o; o = o->sibling) if (o != t) { o->sigpend |= 1ull << (SIGKILL - 1); thread_wake(o); if (o->last_cpu != (int)this_cpu()->id && o->state == T_RUN) lapic_ipi(cpus[o->last_cpu].lapic, 33); } }
    if (t->clear_tid && user_ok((void *)t->clear_tid, 4, true)) { *(int *)t->clear_tid = 0; futex_wake((u32 *)t->clear_tid, 1, true); futex_wake((u32 *)t->clear_tid, 1, false); }
    for (struct thread **l = &p->threads; *l; l = &(*l)->sibling) if (*l == t) { *l = t->sibling; break; }
    p->mm->users--; p->utime += t->utime; { struct filter *f = t->sec; t->sec = 0; sec_put(f); }
    if (--p->nthreads) thread_exit();
    if (!p->exiting) p->exit_code = code;
    if (p == init_proc) panic("init exited with status %x", p->exit_code);
    strip(p);
    if (p->vforked) { *p->vforked = false; p->vforked = 0; wake_all(&p->vforkq); }
    struct mm *m = p->mm; p->mm = 0; this_cpu()->cr3 = kernel_cr3; write_cr3(kernel_cr3); mm_put(m);
    if (p->sid == p->pid && p->tty) sig_pgrp(p->pgid, SIGHUP);
    struct pidns *n = p->ns.pid; if (n->init == p) { n->dead = true; for (struct proc *c = procs; c; c = c->next) if (c != p && pid_within(n, c->ns.pid)) sig_send(c, SIGKILL); }     // a namespace ends with its first process
    while (n->dead && n->up) n = n->up;
    for (struct proc *c = procs; c; c = c->next) if (c->parent == p) { c->parent = n->init; if (c->onparent) sig_send(c, c->onparent); if (c->zombie) ev_wake(&n->init->childq); }
    struct proc *up = p->parent; struct sigact *a = up ? &up->sig[SIGCHLD - 1] : 0; p->zombie = true; kfree(t->fpu); t->fpu = 0;
    if (up && (a->handler == 1 || a->flags & 2)) { t->proc = 0; proc_free(p); } else if (up) sig_send(up, SIGCHLD);        // a parent that ignores SIGCHLD wants no zombies
    if (up) ev_wake(&up->childq);
    thread_exit();
}
s64 do_wait(int pid, int *status, int opt) {
    for (;;) {
        bool any = false; struct proc *me = PROC;
        for (struct proc **l = &procs, *c; (c = *l); l = &c->next) {
            if (c->parent != me || (pid > 0 && c->pid != pid_real(pid)) || (pid == 0 && c->pgid != me->pgid) || (pid < -1 && c->pgid != pid_real(-pid))) continue;
            any = true;
            if (c->zombie) {
                int id = pid_num(c->pid); if (status) { if (!user_ok(status, 4, true)) return -EFAULT; *status = c->exit_code; }
                me->utime += c->utime; proc_free(c); return id;
            }
            if (opt & 2 && c->stopped && !c->reported) { c->reported = true; if (status && user_ok(status, 4, true)) *status = SIGTSTP << 8 | 0x7f; return pid_num(c->pid); }
        }
        if (!any) return -ECHILD;
        if (opt & 1) return 0;
        if (sig_pending()) return -ERESTART;
        wait_on(&me->childq.w, 0);
    }
}

// Signals.
#define BIT(s) (1ull << ((s) - 1))
static bool ignored(struct proc *p, int s) { u64 h = p->sig[s - 1].handler; return h == 1 || (h == 0 && (s == SIGCHLD || s == SIGCONT || s == SIGURG || s == SIGWINCH)); }
bool sig_pending(void) { struct proc *p = PROC; return p && ((cur->sigpend | p->sigpend) & ~(cur->sigmask & ~(BIT(SIGKILL) | BIT(SIGSTOP)))); }
static void kick(struct thread *t) { if (t->state == T_BLOCK && !t->proc->vforked) thread_wake(t); else if (t != cur && t->state == T_RUN) lapic_ipi(cpus[t->last_cpu].lapic, 33); }
void sig_send_thread(struct thread *t, int s) { if (ignored(t->proc, s) && !(t->sigmask & BIT(s))) return; t->sigpend |= BIT(s); if (!(t->sigmask & BIT(s)) || s == SIGKILL) kick(t); }
void sig_send(struct proc *p, int s) {
    if (p->zombie) return;
    if (s == SIGCONT || s == SIGKILL) { if (p->frozen && s == SIGCONT) p->mayeat = true; p->frozen = p->stopped = false; for (struct thread *t = p->threads; t; t = t->sibling) if (t->state == T_BLOCK) thread_wake(t); }
    if (ignored(p, s)) return;
    if ((p == init_proc || (p == p->ns.pid->init && s != SIGKILL && s != SIGSTOP)) && !p->sig[s - 1].handler) return;
    p->sigpend |= BIT(s);
    for (struct thread *t = p->threads; t; t = t->sibling) if (!(t->sigmask & BIT(s)) || s == SIGKILL) { kick(t); break; }
}
void sig_pgrp(int g, int s) { for (struct proc *p = procs; p; p = p->next) if (p->pgid == g) sig_send(p, s); }
struct sigframe {
    u64 ret; u64 uc_flags, uc_link, ss_sp, ss_flags, ss_size;
    u64 r8, r9, r10, r11, r12, r13, r14, r15, rdi, rsi, rbp, rbx, rdx, rax, rcx, rsp, rip, eflags; u16 cs, gs, fs, ss; u64 err, trap, oldmask, cr2, fpstate, rsv[8];
    u64 mask; int si_signo, si_errno, si_code, pad; u64 si_addr; u64 si_rest[13];
};
static void deliver(struct regs *r, int s, struct sigact *a, u64 addr, u64 vec) {
    struct thread *t = cur; u64 sp = r->rsp - 128;
    if (a->flags & 0x08000000 && t->alt_size && !(t->alt_flags & 2) && !(r->rsp > t->alt_sp && r->rsp <= t->alt_sp + t->alt_size)) sp = t->alt_sp + t->alt_size;
    u64 fp = ALIGN_DOWN(sp - fpu_size, 64), fa = ALIGN_DOWN(fp - sizeof(struct sigframe), 16) - 8; struct sigframe *f = (void *)fa;
    if (!user_ok(f, sp - fa, true)) { do_exit(SIGSEGV, true); }
    memset((u8 *)fp + 512, 0, 64); xsave((void *)fp); memset(f, 0, sizeof *f);
    f->ret = a->restorer; f->uc_flags = 6; f->ss_sp = t->alt_sp; f->ss_flags = t->alt_flags; f->ss_size = t->alt_size;
#define X(n) f->n = r->n;
    X(r8) X(r9) X(r10) X(r11) X(r12) X(r13) X(r14) X(r15) X(rdi) X(rsi) X(rbp) X(rbx) X(rdx) X(rax) X(rcx) X(rsp) X(rip)
    f->eflags = r->rflags; f->cs = 0x2b; f->ss = 0x23; f->err = vec ? r->err : 0; f->trap = vec; f->cr2 = addr; f->fpstate = fp;
    f->mask = t->restore_mask ? t->saved_mask : t->sigmask; t->restore_mask = false; f->oldmask = f->mask;
    f->si_signo = s; f->si_code = vec ? 1 : 0; f->si_addr = addr;
    t->sigmask |= a->mask | (a->flags & 0x40000000 ? 0 : BIT(s));
    r->rip = a->handler; r->rsp = fa; r->rdi = s; r->rsi = (u64)&f->si_signo; r->rdx = (u64)&f->uc_flags; r->rax = 0; r->rflags &= ~0x500ull;
    if (a->flags & 0x80000000) a->handler = 0;
}
s64 sig_return(struct regs *r) {
    struct sigframe *f = (void *)(r->rsp - 8); if (!user_ok(f, sizeof *f, false)) do_exit(SIGSEGV, true);
#undef X
#define X(n) r->n = f->n;
    X(r8) X(r9) X(r10) X(r11) X(r12) X(r13) X(r14) X(r15) X(rdi) X(rsi) X(rbp) X(rbx) X(rdx) X(rax) X(rcx) X(rsp) X(rip)
    r->cs = 0x2b; r->ss = 0x23; r->rflags = (f->eflags & 0x50dd5) | 0x202; r->err = -1ull; cur->sigmask = f->mask;
    if (r->rip >= USER_TOP) do_exit(SIGSEGV, true);
    u64 fp = f->fpstate; if (fp && !(fp & 63) && user_ok((void *)fp, fpu_size, false)) {                                 // read once: other threads can change it meanwhile
        u8 *k = cur->fpu; memcpy(k, (void *)fp, fpu_size);
        *(u32 *)(k + 24) &= 0xffff; *(u64 *)(k + 512) &= xcr0; memset(k + 520, 0, 56); xrstor(k);     // never trust the header
    }
    return r->rax;
}
// A filter answered "trap": the handler sees the registers as they were and may put a result into them. False when nobody would handle it.
bool sig_sys(struct regs *r, int data) {
    struct sigact *a = &PROC->sig[SIGSYS - 1]; if (a->handler < 2 || cur->sigmask & BIT(SIGSYS)) return false;
    u64 nr = r->rax, ip = r->rip; deliver(r, SIGSYS, a, ip, 0);
    struct sigframe *f = (void *)r->rsp; f->si_errno = data; f->si_code = 1; f->si_rest[0] = (nr & 0xffffffff) | 0xc000003eull << 32; return true;
}
extern bool asleep;
void user_return(struct regs *r) {
    struct thread *t = cur; struct proc *p = t->proc;
    if (this_cpu()->need_resched) schedule();
    while (sig_pending() || p->stopped || (asleep && p->cls)) {
        if (asleep && p->cls && !(p->sigpend & BIT(SIGKILL))) { t->held = true; wait_on(0, 0); t->held = false; if (asleep) continue; if (!sig_pending() && !p->stopped) break; }
        u64 set = (t->sigpend | p->sigpend) & ~(t->sigmask & ~(BIT(SIGKILL) | BIT(SIGSTOP)));
        if (!set) { if (p->stopped) { wait_on(0, 0); continue; } break; }
        int s = set & BIT(SIGKILL) ? SIGKILL : __builtin_ctzll(set) + 1; t->sigpend &= ~BIT(s); p->sigpend &= ~BIT(s);
        if (s == SIGKILL) do_exit(p->exiting ? p->exit_code : SIGKILL, true);
        struct sigact *a = &p->sig[s - 1];
        if (ignored(p, s)) continue;
        if (a->handler == 0) {
            if (s >= SIGSTOP && s <= SIGTTOU) { p->stopped = true; p->reported = false; if (p->parent) { sig_send(p->parent, SIGCHLD); ev_wake(&p->parent->childq); } continue; }
            do_exit(s, true);
        }
        if (r->vec == 256 && r->err != -1ull && (s64)r->rax == -ERESTART) { if (a->flags & 0x10000000) { r->rax = r->err; r->rip -= 2; } else r->rax = -EINTR; r->err = -1ull; }
        deliver(r, s, a, 0, 0);
    }
    if (r->err != -1ull && r->vec == 256 && (s64)r->rax == -ERESTART) { r->rax = r->err; r->rip -= 2; r->err = -1ull; }   // nothing handled: restart silently
    if (t->restore_mask) { t->sigmask = t->saved_mask; t->restore_mask = false; }
}
bool user_fault(struct regs *r) {
    static const u8 map[32] = {[0] = SIGFPE, [1] = 5, [3] = 5, [4] = SIGSEGV, [6] = SIGILL, [13] = SIGSEGV, [14] = SIGSEGV, [16] = SIGFPE, [17] = SIGBUS, [19] = SIGFPE};
    int s = map[r->vec & 31]; if (!s) return false;
    struct sigact *a = &PROC->sig[s - 1]; u64 addr = r->vec == 14 ? read_cr2() : r->rip;
    if (a->handler < 2 || cur->sigmask & BIT(s)) {
        kprintf("%s[%d]: killed by signal %d (vector %lu err %lx) rip %lx addr %lx rsp %lx\n", PROC->name, cur->tid, s, r->vec, r->err, r->rip, addr, r->rsp);
        do_exit(s, true);
    }
    deliver(r, s, a, addr, r->vec); return true;
}
