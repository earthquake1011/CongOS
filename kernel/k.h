#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
#include "../boot/bootinfo.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#define PAGE 4096ull
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((u64)(a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((u64)(a) - 1))
#define MIN(a, b) ({ __auto_type a_ = (a); __auto_type b_ = (b); a_ < b_ ? a_ : b_; })      // each argument is evaluated once
#define MAX(a, b) ({ __auto_type c_ = (a); __auto_type d_ = (b); c_ > d_ ? c_ : d_; })
#define NELEM(a) (sizeof(a) / sizeof *(a))
#define P2V(p) ((void *)((u64)(p) + DIRECT_MAP))
#define V2P(v) ((u64)(v) - DIRECT_MAP)
#define USER_TOP 0x7ffffffff000ull

// lib.c
void *memset(void *, int, size_t); void *memcpy(void *, const void *, size_t); void *memmove(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t); size_t strlen(const char *); int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t); char *strchr(const char *, int); char *strrchr(const char *, int);
size_t strlcpy(char *, const char *, size_t);
int vsnprintf(char *, size_t, const char *, va_list);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
void kprintf(const char *, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void panic(const char *, ...) __attribute__((format(printf, 1, 2)));
extern u64 klog_len; u64 klog_skip(u64); char klog_at(u64);
extern u32 *con_fb, con_w, con_h, con_pitch; void con_show(const char *title);      // error screen
void swirl_paint(void); void swirl_init(bool bgr); void swirl_run(void); int swirl_stop(void); void swirl_again(void);      // the yin and yang while the system starts, swirl.c
extern bool in_vm;

// x86 helpers
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u64 rdmsr(u32 m) { u32 a, d; __asm__ volatile("rdmsr" : "=a"(a), "=d"(d) : "c"(m)); return (u64)d << 32 | a; }
static inline void wrmsr(u32 m, u64 v) { __asm__ volatile("wrmsr" :: "c"(m), "a"((u32)v), "d"((u32)(v >> 32))); }
static inline u64 rdtsc(void) { u32 a, d; __asm__ volatile("rdtsc" : "=a"(a), "=d"(d)); return (u64)d << 32 | a; }
static inline u64 read_cr2(void) { u64 v; __asm__ volatile("mov %%cr2,%0" : "=r"(v)); return v; }
static inline u64 read_cr3(void) { u64 v; __asm__ volatile("mov %%cr3,%0" : "=r"(v)); return v; }
static inline void write_cr3(u64 v) { __asm__ volatile("mov %0,%%cr3" :: "r"(v) : "memory"); }
static inline void invlpg(u64 a) { __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory"); }
static inline void cpuid(u32 l, u32 s, u32 *r) { __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(l), "c"(s)); }
static inline u64 irq_save(void) { u64 f; __asm__ volatile("pushfq; popq %0; cli" : "=r"(f)::"memory"); return f; }
static inline void irq_restore(u64 f) { if (f & 0x200) __asm__ volatile("sti" ::: "memory"); }

// mm.c
void mm_init(struct bootinfo *);
void *page_alloc(int order);              // contiguous, not zeroed; NULL when out of memory
void *page_zalloc(int order); void *page_alloc_dma32(int order);
extern u64 low_page;                      // one free page below 1 MiB, for starting CPUs
void page_free(void *, int order);
void page_ref(u64 pa); void page_unref(u64 pa); void page_pin(u64 pa); u32 page_refs(u64 pa);
void *kmalloc(size_t); void *kzalloc(size_t); void kfree(void *); void *krealloc(void *, size_t);
void *mmio_map(u64 phys, u64 size, bool wc);
extern u64 mem_total, mem_free; extern u64 kernel_cr3;
#define PTE_P 1ull
#define PTE_W 2ull
#define PTE_U 4ull
#define PTE_WT 8ull
#define PTE_CD 16ull
#define PTE_SHARED (1ull << 9)            // software bit: MAP_SHARED, never copy on write
#define PTE_NX (1ull << 63)
#define PTE_ADDR 0x000ffffffffff000ull
#define PTE_DEV 0x200ull                                              // ours: memory of a device or lent to one. A program only looks at it, so it is not given back when the program ends
u64 *pte_get(u64 *pml4, u64 va, bool create);

// intr.c
struct regs { u64 r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx, rax, vec, err, rip, cs, rflags, rsp, ss; };
void intr_init(void);
typedef void (*irq_fn)(void *);
int irq_alloc(irq_fn, void *);            // returns a free vector, for MSI
void irq_legacy(int isa_irq, irq_fn, void *);
void acpi_init(u64 rsdp);
void *acpi_find(const char *sig);
void ioapic_route(int isa_irq, int vec);

// time.c
void time_init(void); u64 now_ns(void); u64 wall_ns(void); void udelay(u64 us); void timer_arm(u64 deadline_ns);
extern u64 tsc_khz;

// sched.c
struct proc; struct filter;
struct waitq { struct thread *head; };
struct cred { u64 eff, perm, inh, bound; bool nnp; };        // capabilities; nnp = no_new_privs
struct thread {
    u64 krsp;                             // must stay first: used by switch_to
    u64 kstack; struct thread *next;      // run queue or wait queue link
    struct waitq *wq; u64 wake_at; int state; bool timed_out, in_sleepers, held;
    struct thread *sleep_next;
    int tid, last_cpu, pin; u8 cls; u64 ran, call[5], since; struct proc *proc; struct thread *sibling;
    u64 fs_base, gs_base; void *fpu; struct regs *uregs;
    u64 sigmask, sigpend, saved_mask; bool restore_mask; u64 clear_tid, robust; u64 alt_sp, alt_size; u32 alt_flags;
    u64 futex_key, futex_obj; u64 utime; char name[16];
    struct cred cred; struct filter *sec; // what this thread may do, see sandbox.c
    void (*fn)(void *); void *arg;
};
enum { T_RUN, T_BLOCK, T_DEAD };
#define MAX_CPU 64
// Per-CPU block, reached through %gs in kernel mode. The first fields are used from assembly.
struct cpu {
    struct thread *run; struct cpu *self; u64 user_rsp, krsp;      // offsets 0, 8, 16, 24
    struct thread *idle, *zombie; u64 slice_end, armed, cr3, look, seen, aperf, mperf; u32 speed;
    volatile bool need_resched, idling, online, locked, flush; u32 id, lapic;
    u64 gdt[8]; struct __attribute__((packed)) { u32 r0; u64 rsp[3], r1, ist[7], r2; u16 r3, iomap; } tss;
};
extern struct cpu cpus[MAX_CPU]; extern u32 ncpu;
static inline struct cpu *this_cpu(void) { struct cpu *c; __asm__ volatile("mov %%gs:8,%0" : "=r"(c)); return c; }
static inline struct thread *get_cur(void) { struct thread *t; __asm__ volatile("mov %%gs:0,%0" : "=r"(t)); return t; }
#define cur get_cur()
// One big kernel lock: taken on entry from user mode or idle, dropped on the way out. User code runs in parallel.
void kernel_lock(bool urgent); void kernel_unlock(void);
// Scheduling classes: 0 = desktop and drivers, 1 = the application in front, 2 = everything else. A lower class always runs first.
// Kernel work that can take long calls breathe() where it could also sleep; it lets urgent waiters in and yields when asked to.
extern volatile u32 urgent_waiting; void breathe_slow(void);
static inline void breathe(void) { if (urgent_waiting || this_cpu()->need_resched || rdtsc() > this_cpu()->look) breathe_slow(); }
void sched_due(void);
void tlb_shootdown(u64 cr3);
void lapic_ipi(u32 lapic, u32 icr); void smp_init(void);
void cpu_setup(struct cpu *); void lapic_enable(void); void traps_early(void);
void sched_init(void);
struct thread *thread_new(const char *name, void (*fn)(void *), void *arg);
void thread_ready(struct thread *);
void schedule(void);
_Noreturn void thread_exit(void);
bool wait_on(struct waitq *, u64 deadline_ns);   // deadline 0 = forever; false on timeout or signal
void wake_all(struct waitq *); void wake_one(struct waitq *); void thread_wake(struct thread *);
void sleep_ns(u64);
void sched_tick(void);
void idle_loop(void); void power_sample(struct cpu *c, u64 now);        // notes how fast this processor has run lately
#define WAIT_UNTIL(q, cond) do { u64 f_ = irq_save(); while (!(cond)) wait_on(q, 0); irq_restore(f_); } while (0)
