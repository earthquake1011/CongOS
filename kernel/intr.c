// GDT/TSS, IDT, local APIC, I/O APIC and ACPI table lookup.
#include "k.h"
extern u8 isr_stubs[];
static struct { u16 lo, sel; u8 ist, attr; u16 mid; u32 hi, rsv; } idt[256];
static struct { irq_fn fn; void *arg; } irqs[256];
static volatile u32 *lapic, *ioapic; static u32 ioapic_gsi;
struct cpu cpus[MAX_CPU]; u32 ncpu = 1;
static struct { u32 gsi; u16 flags; } iso[16];

static u8 *rsdt; static bool xsdt;
void *acpi_find(const char *sig) {
    if (!rsdt) return 0;
    u32 len = *(u32 *)(rsdt + 4), w = xsdt ? 8 : 4;
    for (u32 o = 36; o + w <= len; o += w) {
        u64 a = 0; memcpy(&a, rsdt + o, w);
        if (!memcmp(P2V(a), sig, 4)) return P2V(a);
    }
    return 0;
}
void acpi_init(u64 rsdp) {
    for (int i = 0; i < 16; i++) iso[i].gsi = i;
    if (!rsdp) return;
    u8 *r = P2V(rsdp); xsdt = r[15] >= 2;
    u64 a = 0; memcpy(&a, r + (xsdt ? 24 : 16), xsdt ? 8 : 4); rsdt = P2V(a);
    u8 *m = acpi_find("APIC"); if (!m) return;
    for (u32 o = 44, len = *(u32 *)(m + 4); o + 2 <= len && m[o + 1]; o += m[o + 1]) {
        if (m[o] == 1 && !ioapic) { ioapic = mmio_map(*(u32 *)(m + o + 4), 4096, false); ioapic_gsi = *(u32 *)(m + o + 8); }
        if (m[o] == 0 && m[o + 4] & 1 && m[o + 3] != cpus[0].lapic && ncpu < MAX_CPU) cpus[ncpu++].lapic = m[o + 3];
        if (m[o] == 2 && m[o + 3] < 16) { iso[m[o + 3]].gsi = *(u32 *)(m + o + 4); iso[m[o + 3]].flags = *(u16 *)(m + o + 8); }
    }
}
static void ioapic_w(u32 r, u32 v) { ioapic[0] = r; ioapic[4] = v; }
void ioapic_route(int irq, int vec) {
    if (!ioapic) return;
    u32 pin = iso[irq].gsi - ioapic_gsi, f = iso[irq].flags, lo = vec;
    if ((f & 3) == 3) lo |= 1 << 13;                      // active low
    if ((f >> 2 & 3) == 3) lo |= 1 << 15;                 // level triggered
    ioapic_w(0x11 + pin * 2, cpus[0].lapic << 24); ioapic_w(0x10 + pin * 2, lo);
}
int irq_alloc(irq_fn fn, void *arg) {
    for (int v = 48; v < 240; v++) if (!irqs[v].fn) { irqs[v].fn = fn; irqs[v].arg = arg; return v; }
    panic("out of interrupt vectors");
}
void irq_legacy(int irq, irq_fn fn, void *arg) { ioapic_route(irq, irq_alloc(fn, arg)); }

static u32 lapic_khz;
// Writing the APIC is slow (a VM exit under KVM), so only ever move the timer earlier; a late tick re-arms itself.
void timer_arm(u64 deadline) {
    struct cpu *c = this_cpu();
    if (deadline >= c->armed) return;
    c->armed = deadline;
    u64 n = now_ns(), d = deadline > n ? deadline - n : 1000;
    d = MIN(d, 1000000000ull) * lapic_khz / 1000000;
    lapic[0x380 / 4] = MAX(d, 1);
}
void lapic_ipi(u32 id, u32 icr) { while (lapic[0x300 / 4] & 1 << 12) __asm__ volatile("pause"); lapic[0x310 / 4] = id << 24; lapic[0x300 / 4] = icr; }

static volatile u8 bkl;
static void flush_self(struct cpu *c) { if (c->flush) { write_cr3(read_cr3()); __atomic_store_n(&c->flush, false, __ATOMIC_RELEASE); } }
// The lock is handed on: whoever lets go gives it to a waiting CPU, the urgent ones first, otherwise in turn. So nobody waits for long, however many want it.
volatile u32 urgent_waiting; static volatile u32 waiting; static volatile u8 want[MAX_CPU]; static u32 turn;      // want: 1 waits, 2 urgently, 0 has it or needs nothing
void kernel_lock(bool urgent) {
    struct cpu *c = this_cpu(); bool told = false; u32 spins = 0, me = c->id;
    if (!waiting && !bkl && !__atomic_exchange_n(&bkl, 1, __ATOMIC_ACQUIRE)) { c->locked = true; return; }
    want[me] = 1; __atomic_fetch_add(&waiting, 1, __ATOMIC_SEQ_CST);
    for (;;) {
        if (!told && (urgent || c->need_resched || ++spins > 4000)) { u8 one = 1; __atomic_compare_exchange_n(&want[me], &one, 2, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); __atomic_fetch_add(&urgent_waiting, 1, __ATOMIC_RELAXED); told = true; }   // also when this CPU was picked to run something urgent
        if (!__atomic_load_n(&want[me], __ATOMIC_ACQUIRE)) break;     // it was given to us
        if (!bkl && !__atomic_exchange_n(&bkl, 1, __ATOMIC_ACQUIRE)) { want[me] = 0; break; }
        flush_self(c); __asm__ volatile("pause");
    }
    if (told) __atomic_fetch_sub(&urgent_waiting, 1, __ATOMIC_RELAXED);
    __atomic_fetch_sub(&waiting, 1, __ATOMIC_SEQ_CST); c->locked = true;
}
void breathe_slow(void) {
    u64 f = irq_save(); struct cpu *c = this_cpu(); c->look = rdtsc() + tsc_khz / 10;                    // at least every 0.1 ms:
    sched_due(); __asm__ volatile("sti; nop; cli");                 // wake whoever is due, on whatever CPU they slept, and take pending interrupts
    if (!c->need_resched) { kernel_unlock(); kernel_lock(false); }
    if (this_cpu()->need_resched) schedule();
    irq_restore(f);
}
void kernel_unlock(void) {
    this_cpu()->locked = false; int k = -1;
    if (__atomic_load_n(&waiting, __ATOMIC_SEQ_CST)) for (u32 i = 1; i <= ncpu; i++) { u32 n = (turn + i) % ncpu; u8 w = want[n]; if (w == 2) { k = n; break; } if (w && k < 0) k = n; }
    if (k >= 0) { turn = k; __atomic_store_n(&want[k], 0, __ATOMIC_RELEASE); return; }
    __atomic_store_n(&bkl, 0, __ATOMIC_RELEASE);
}
void tlb_shootdown(u64 cr3) {
    struct cpu *me = this_cpu(); u64 f = irq_save();
    for (u32 i = 0; i < ncpu; i++) if (&cpus[i] != me && cpus[i].online && cpus[i].cr3 == cr3) { cpus[i].flush = true; lapic_ipi(cpus[i].lapic, 34); }
    for (u32 i = 0; i < ncpu; i++) if (&cpus[i] != me) while (cpus[i].flush) __asm__ volatile("pause");
    irq_restore(f);
}
__attribute__((weak)) bool page_fault(struct regs *r, u64 addr) { (void)r; (void)addr; return false; }
__attribute__((weak)) bool user_fault(struct regs *r) { (void)r; return false; }
__attribute__((weak)) void user_return(struct regs *r) { (void)r; if (this_cpu()->need_resched) schedule(); }
void intr_dispatch(struct regs *r) {
    bool user = r->cs & 3; struct cpu *c = this_cpu();
    if (r->vec == 34) { flush_self(c); lapic[0xb0 / 4] = 0; return; }
    if (r->vec == 255) return;                            // spurious: no EOI
    bool took = !c->locked;
    if (took) kernel_lock(r->vec >= 32 || !c->run || !c->run->cls);
    if (r->vec < 32) {
        u64 cr2 = read_cr2();
        if (r->vec == 14 && page_fault(r, cr2)) goto out;
        if (user && user_fault(r)) goto out;
        panic("exception %lu err %lx rip %lx cr2 %lx rsp %lx thread %s\n rax %lx rbx %lx rcx %lx rdx %lx rsi %lx rdi %lx",
              r->vec, r->err, r->rip, cr2, r->rsp, cur ? cur->name : "-", r->rax, r->rbx, r->rcx, r->rdx, r->rsi, r->rdi);
    }
    lapic[0xb0 / 4] = 0;
    if (r->vec == 32) sched_tick();
    else if (r->vec == 33) c->need_resched = true;
    else if (irqs[r->vec].fn) irqs[r->vec].fn(irqs[r->vec].arg);
out:
    if (user) user_return(r);
    if (took) kernel_unlock();
}
void lapic_calibrate(void) {
    lapic[0x3e0 / 4] = 3;                                 // divide by 16
    lapic[0x320 / 4] = 1 << 16;
    lapic[0x380 / 4] = 0xffffffff;
    udelay(10000);
    lapic_khz = (0xffffffff - lapic[0x390 / 4]) / 10;
    lapic[0x380 / 4] = 0; lapic[0x320 / 4] = 32;          // one-shot, vector 32
}
void lapic_enable(void) {
    u64 b = rdmsr(0x1b);
    if (b & 1 << 10) { wrmsr(0x1b, b & ~(3ull << 10)); b &= ~(1ull << 10); }   // firmware left x2APIC on
    wrmsr(0x1b, b | 1 << 11);
    if (!lapic) lapic = mmio_map(b & 0xffffff000ull, 4096, false);
    lapic[0x80 / 4] = 0; lapic[0xf0 / 4] = 0x1ff;
    lapic[0x3e0 / 4] = 3; lapic[0x320 / 4] = 32;
    this_cpu()->lapic = lapic[0x20 / 4] >> 24;
}
// Before memory is set up: enough to report a fault, which would otherwise restart the computer without a word.
static const u64 init[6] = {0, 0x00af9b000000ffff, 0x00cf93000000ffff, 0, 0x00cff3000000ffff, 0x00affb000000ffff}; // k-code k-data - u-data u-code
void traps_early(void) {
    for (int i = 0; i < 256; i++) { u64 a = (u64)isr_stubs + i * 16; idt[i].lo = a; idt[i].mid = a >> 16; idt[i].hi = a >> 32; idt[i].sel = 8; idt[i].attr = 0x8e; }
    struct cpu *c = &cpus[0]; memcpy(c->gdt, init, sizeof init); c->self = c; c->locked = true; struct __attribute__((packed)) { u16 l; u64 b; } gp = {sizeof init - 1, (u64)c->gdt}, ip = {sizeof idt - 1, (u64)idt};
    __asm__ volatile("lgdt %0; pushq $8; lea 1f(%%rip),%%rax; pushq %%rax; lretq; 1: mov %w1,%%ds; mov %w1,%%es; mov %w1,%%ss; xor %%eax,%%eax; mov %%ax,%%fs; mov %%ax,%%gs; lidt %2" :: "m"(gp), "r"(0x10), "m"(ip) : "rax", "memory"); wrmsr(0xc0000101, (u64)c); wrmsr(0xc0000102, 0);
}
// Load this CPU's descriptor tables and point %gs at its per-CPU block.
void cpu_setup(struct cpu *c) {
    memcpy(c->gdt, init, sizeof init);
    u64 t = (u64)&c->tss; c->self = c; c->id = c - cpus; c->armed = ~0ull; c->tss.iomap = sizeof c->tss;
    for (int i = 0; i < 2; i++) c->tss.ist[i] = (u64)page_alloc(1) + 8192;
    c->gdt[6] = (sizeof c->tss - 1) | (t & 0xffffff) << 16 | 0x89ull << 40 | (t >> 24 & 0xff) << 56; c->gdt[7] = t >> 32;
    struct __attribute__((packed)) { u16 l; u64 b; } gp = {sizeof c->gdt - 1, (u64)c->gdt}, ip = {sizeof idt - 1, (u64)idt};
    __asm__ volatile("lgdt %0; pushq $8; lea 1f(%%rip),%%rax; pushq %%rax; lretq; 1: mov %w1,%%ds; mov %w1,%%es; mov %w1,%%ss; xor %%eax,%%eax; mov %%ax,%%fs; mov %%ax,%%gs; mov $0x30,%%ax; ltr %%ax; lidt %2"
                     :: "m"(gp), "r"(0x10), "m"(ip) : "rax", "memory");
    wrmsr(0xc0000101, (u64)c); wrmsr(0xc0000102, 0); c->cr3 = read_cr3();
}
void intr_init(void) {
    cpu_setup(&cpus[0]); idt[8].ist = 1; idt[2].ist = 2; cpus[0].online = true; cpus[0].locked = true; bkl = 1;
    outb(0x21, 0xff); outb(0xa1, 0xff);                   // mask the legacy PIC
    lapic_enable();
}
