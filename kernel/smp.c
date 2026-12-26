// Start the other CPUs with INIT/SIPI.
#include "k.h"
extern u8 ap_start[], ap_end[];
void sched_init_cpu(void); void proc_cpu_init(void);
static volatile u32 starting;
static void ap_main(void) {
    struct cpu *c = &cpus[starting];
    wrmsr(0x277, 0x0007040100070406ull);
    write_cr3(kernel_cr3);
    cpu_setup(c); lapic_enable(); sched_init_cpu(); proc_cpu_init();
    __atomic_store_n(&c->online, true, __ATOMIC_RELEASE);
    if (c->id == 1) { __asm__ volatile("sti"); swirl_run(); __asm__ volatile("cli"); }
    kernel_lock(true); idle_loop();
}
void smp_init(void) {
    if (!low_page || ncpu < 2) return;
    u64 *boot = page_alloc_dma32(0); memcpy(boot, P2V(kernel_cr3), PAGE); boot[0] = boot[256];   // identity map for the jump
    u8 *t = P2V(low_page); memcpy(t, ap_start, ap_end - ap_start);
    *(u64 *)(t + 0xfe0) = V2P(boot); *(u64 *)(t + 0xff0) = (u64)ap_main;
    for (u32 i = 1; i < ncpu; i++) {
        starting = i; *(u64 *)(t + 0xfe8) = (u64)page_alloc(2) + (PAGE << 2);
        lapic_ipi(cpus[i].lapic, 0x4500); udelay(i == 1 ? 10000 : 1000);
        for (int k = 0; k < 2 && !cpus[i].online; k++) {
            lapic_ipi(cpus[i].lapic, 0x4600 | low_page >> 12);
            for (int w = 0; w < 1000 && !cpus[i].online; w++) udelay(20);
        }
        if (!cpus[i].online) { kprintf("smp: CPU %u (apic %u) did not start\n", i, cpus[i].lapic); break; }
    }
    page_free(boot, 0);
}
