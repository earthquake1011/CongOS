#include "os.h"
#include "blk.h"
void tree_init(void); void guard_init(void); void procfs_init(void);
void proc_cpu_init(void); void pci_init(void); void usb_init(void); void net_init(void); void e1000_init(void); void virtio_init(void);
void sched_init_cpu(void);
static struct waitq pq[2]; static volatile int turn; static volatile bool done;
static void ping(void *a) {
    int me = (int)(u64)a;
    for (int i = 0; i < 100000; i++) { WAIT_UNTIL(&pq[me], turn == me); turn = !me; wake_one(&pq[!me]); }
    if (me) done = true;
}
static volatile u32 hits;
static void on_cpu(void *a) { sleep_ns(2000000); if (this_cpu()->id == (u64)a) hits++; }
static void selftest(void) {
    u64 before = mem_free, t = now_ns();
    void *p[512]; u32 seed = 1; int ord[512];
    for (int r = 0; r < 20; r++) {
        for (int i = 0; i < 512; i++) { seed = seed * 1103515245 + 12345; ord[i] = seed >> 16 & 3; p[i] = page_alloc(ord[i]); *(u64 *)p[i] = (u64)p[i]; }
        for (int i = 0; i < 512; i++) if (*(u64 *)p[i] != (u64)p[i]) panic("page overlap");
        for (int i = 0; i < 512; i++) page_free(p[i], ord[i]);
    }
    if (mem_free != before) panic("page leak: %ld bytes", (long)(before - mem_free));
    kprintf("test: pages ok, %lu ns per alloc+free\n", (now_ns() - t) / (20 * 512));
    t = now_ns(); sleep_ns(50000000); t = now_ns() - t;
    if (t < 50000000 || t > 60000000) panic("sleep(50ms) took %lu ns", t);
    kprintf("test: 50 ms sleep took %lu us\n", t / 1000);
    t = now_ns();
    for (u64 i = 0; i < 2; i++) { struct thread *p = thread_new("ping", ping, (void *)i); p->pin = 0; thread_ready(p); }
    while (!done) sleep_ns(1000000);
    kprintf("test: %lu ns per context switch\n", (now_ns() - t) / 200000);
    u32 on = 0; for (u32 i = 0; i < ncpu; i++) on += cpus[i].online;
    kprintf("test: %u of %u CPUs online\n", on, ncpu);
    if (on != ncpu) panic("a CPU did not start");
    for (u32 i = 0; i < ncpu; i++) { struct thread *p = thread_new("cpu", on_cpu, (void *)(u64)i); p->pin = i; thread_ready(p); }
    for (int i = 0; i < 1000 && hits != ncpu; i++) sleep_ns(1000000);
    if (hits != ncpu) panic("only %u CPUs ran a thread", hits);
    kprintf("test: kernel ok\n");
}
static void start(void *a) {
    (void)a; struct node *t = path_lookup(root, "/etc/selftest", true); if (!IS_ERR(t)) { node_put(t); selftest(); }
    fs_init(); kprintf("boot: %lu ms\n", now_ns() / 1000000); proc_spawn_init("/bin/init");
}
void kmain(struct bootinfo *bi) {
    outb(0x3f9, 0); outb(0x3fb, 0x80); outb(0x3f8, 1); outb(0x3f9, 0); outb(0x3fb, 3); outb(0x3fa, 0xc7);
    if (bi->magic != BOOT_MAGIC) panic("bad boot info");
    kprintf("CongOS kernel\n");
    mm_init(bi); intr_init(); sched_init_cpu(); acpi_init(bi->rsdp); time_init(); proc_cpu_init(); smp_init();
    vfs_init(P2V(bi->initrd), bi->initrd_size); pty_init(); event_init(); fb_init(bi); input_init(); pci_init(); usb_init(); net_init(); e1000_init(); virtio_init(); nvme_init(); tree_init(); procfs_init(); guard_init();
    kprintf("mem: %lu MiB total, %lu MiB free; tsc %lu MHz; wall %lu\n", mem_total >> 20, mem_free >> 20, tsc_khz / 1000, wall_ns() / 1000000000);
    kprintf("fb: %ux%u pitch %u at %lx; initrd %lu KiB\n", bi->fb_w, bi->fb_h, bi->fb_pitch, (u64)bi->fb_phys, (u64)bi->initrd_size >> 10);
    if (bi->fb_phys) {
        u32 *fb = mmio_map(bi->fb_phys, (u64)bi->fb_pitch * bi->fb_h * 4, true); u64 t = now_ns();
        for (u32 y = 0; y < bi->fb_h; y++) for (u32 x = 0; x < bi->fb_w; x++) fb[y * bi->fb_pitch + x] = 0x102040 + (y * 96 / bi->fb_h) * 0x010001 + (x * 64 / bi->fb_w) * 0x100;
        kprintf("fb: full screen fill in %lu us\n", (now_ns() - t) / 1000);
    }
    thread_ready(thread_new("start", start, 0));
    idle_loop();
}
