// One run queue per class shared by all CPUs, round robin with a 4 ms slice, tickless. Kernel code is not preempted;
// it yields only where it blocks. User code is preempted from the timer interrupt.
#include "k.h"
#define SLICE 4000000ull
#define KSTACK_ORDER 2
void switch_to(u64 *save, u64 load); void thread_entry(void);
static struct { struct thread *head, *tail; u64 served; } rq[3]; static struct thread *sleepers; static int next_tid = 1;
int proc_class(struct proc *);
static bool waiting(void) { return rq[0].head || rq[1].head || rq[2].head; }
void sched_init_cpu(void) {
    struct cpu *c = this_cpu(); struct thread *t = kzalloc(sizeof *t);
    strlcpy(t->name, "idle", sizeof t->name); t->last_cpu = t->pin = c->id; c->idle = c->run = t;
}
__attribute__((weak)) void proc_switch(struct thread *prev, struct thread *next) { (void)prev; (void)next; }
static void rearm(void) {
    u64 d = sleepers ? sleepers->wake_at : ~0ull;
    if (waiting()) d = MIN(d, this_cpu()->slice_end);
    if (d != ~0ull) timer_arm(d);
}
void thread_ready(struct thread *t) {
    u64 f = irq_save();
    t->state = T_RUN; t->next = 0; if (t->proc) t->cls = proc_class(t->proc);
    if (rq[t->cls].tail) rq[t->cls].tail->next = t; else rq[t->cls].head = t;
    rq[t->cls].tail = t;
    struct cpu *c = this_cpu(), *d = 0;                   // hand it to an idle CPU, the one with a warm cache first
    if (t->pin >= 0) d = &cpus[t->pin];
    else if (cpus[t->last_cpu].idling || c->idling) d = cpus[t->last_cpu].idling ? &cpus[t->last_cpu] : c;
    else { for (u32 i = 0; i < ncpu; i++) if (cpus[i].idling) { d = &cpus[i]; break; }
        int worst = t->cls; if (!d) for (u32 i = 0; i < ncpu; i++) { struct cpu *k = &cpus[(t->last_cpu + i) % ncpu]; if (k->online && k->run && k->run != k->idle && !k->need_resched && k->run->cls > worst) { worst = k->run->cls; d = k; } }   // nobody idle: push out something less important
        if (d && !d->idling && d != c) { d->need_resched = true; lapic_ipi(d->lapic, 33); d = 0; } }
    if (d == c) c->need_resched = true;
    else if (d && d->idling) { d->idling = false; lapic_ipi(d->lapic, 33); }
    rearm(); irq_restore(f);
}
static void unsleep(struct thread *t) {
    if (!t->in_sleepers) return;
    for (struct thread **p = &sleepers; *p; p = &(*p)->sleep_next) if (*p == t) { *p = t->sleep_next; break; }
    t->in_sleepers = false;
}
void thread_wake(struct thread *t) {
    u64 f = irq_save();
    if (t->state == T_BLOCK) {
        if (t->wq) for (struct thread **p = &t->wq->head; *p; p = &(*p)->next) if (*p == t) { *p = t->next; break; }
        t->wq = 0; unsleep(t); thread_ready(t);
    }
    irq_restore(f);
}
void wake_one(struct waitq *q) { u64 f = irq_save(); if (q->head) thread_wake(q->head); irq_restore(f); }
void wake_all(struct waitq *q) { u64 f = irq_save(); while (q->head) thread_wake(q->head); irq_restore(f); }
static void reap(void) {
    struct cpu *c = this_cpu(); struct thread *z = c->zombie;
    if (z && z != c->run) { c->zombie = 0; page_free((void *)z->kstack, KSTACK_ORDER); kfree(z->fpu); kfree(z); }
}
static struct thread *take(int k, u32 cpu) {
    struct thread *prev = 0, *t = rq[k].head;
    while (t && t->pin >= 0 && t->pin != (int)cpu) prev = t, t = t->next;
    if (!t) return 0;
    if (prev) prev->next = t->next; else rq[k].head = t->next;
    if (rq[k].tail == t) rq[k].tail = prev;
    t->next = 0; rq[k].served = now_ns(); return t;
}
static struct thread *pick(u32 cpu) {
    u64 n = now_ns(); struct thread *t;
    for (int k = 2; k > 0; k--) if (rq[k].head && n - rq[k].served > 50000000 && (rq[0].head || rq[1].head) && (t = take(k, cpu))) return t;   // even the last class gets a turn now and then
    for (int k = 0; k < 3; k++) if ((t = take(k, cpu))) return t;
    return 0;
}
void schedule(void) {
    u64 f = irq_save(); struct cpu *c = this_cpu(); struct thread *p = c->run, *n;
    c->need_resched = false; c->idling = false; u64 now = now_ns(); p->utime += now - p->ran; if (p != c->idle && now - c->seen > 20000000) power_sample(c, now);
    if (p->state == T_RUN && p != c->idle) { bool better = false; for (int k = 0; k <= p->cls; k++) better |= rq[k].head != 0; if (!better && now < c->slice_end) { p->ran = now; rearm(); irq_restore(f); return; } }
    n = pick(c->id);
    if (!n && p->state == T_RUN) n = p;
    if (!n) n = c->idle;
    if (n != p && p->state == T_RUN && p != c->idle) thread_ready(p);
    if (n == p) p->ran = now;
    c->slice_end = now + SLICE; rearm();
    if (n != p) {
        c->run = n; n->last_cpu = c->id; n->ran = now;
        if (n->kstack) c->tss.rsp[0] = c->krsp = n->kstack + (PAGE << KSTACK_ORDER);
        proc_switch(p, n); switch_to(&p->krsp, n->krsp); reap();
    }
    irq_restore(f);
}
bool wait_on(struct waitq *q, u64 deadline) {             // call with interrupts disabled
    struct thread *t = cur;
    t->state = T_BLOCK; t->timed_out = false; t->wq = q; t->next = 0;
    if (q) { struct thread **p = &q->head; while (*p) p = &(*p)->next; *p = t; }
    if (deadline) {
        t->wake_at = deadline; t->in_sleepers = true;
        struct thread **p = &sleepers; while (*p && (*p)->wake_at <= deadline) p = &(*p)->sleep_next;
        t->sleep_next = *p; *p = t;
    }
    schedule();
    return !t->timed_out;
}
void sleep_ns(u64 ns) { u64 f = irq_save(); wait_on(0, now_ns() + ns); irq_restore(f); }
void sched_due(void) { u64 n; while (sleepers && sleepers->wake_at <= (n = now_ns())) { struct thread *t = sleepers; t->timed_out = true; thread_wake(t); } }
void sched_tick(void) {
    struct cpu *c = this_cpu(); u64 n = now_ns(); c->armed = ~0ull;
    sched_due();
    if (waiting() && (n >= c->slice_end || c->run == c->idle)) c->need_resched = true;
    rearm();
}
void thread_start(void) {
    reap();
    __asm__ volatile("sti"); cur->fn(cur->arg); thread_exit();
}
struct thread *thread_new(const char *name, void (*fn)(void *), void *arg) {
    struct thread *t = kzalloc(sizeof *t); if (!t) return 0;
    void *s = page_alloc(KSTACK_ORDER); if (!s) { kfree(t); return 0; }
    t->kstack = (u64)s; t->fn = fn; t->arg = arg; t->tid = next_tid++; t->state = T_BLOCK; t->pin = -1; t->last_cpu = this_cpu()->id;
    strlcpy(t->name, name, sizeof t->name);
    u64 *sp = (u64 *)(t->kstack + (PAGE << KSTACK_ORDER)) - 1;
    *--sp = (u64)thread_entry; for (int i = 0; i < 6; i++) *--sp = 0;
    t->krsp = (u64)sp; return t;
}
void thread_exit(void) { __asm__ volatile("cli"); cur->state = T_DEAD; this_cpu()->zombie = cur; schedule(); __builtin_unreachable(); }
void idle_loop(void) {
    struct cpu *c = this_cpu();
    for (;;) {
        __asm__ volatile("cli");
        c->need_resched = false; schedule();
        c->idling = true; kernel_unlock();
        __asm__ volatile("sti; hlt; cli");
        kernel_lock(true); c->idling = false;
    }
}
