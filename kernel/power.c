// Temperature, energy and clock of AMD Zen processors. /dev/power tells them and takes "boost 0", "boost 1" and "pstate N" (0 is the fastest). Nothing is changed unless asked.
// Registers as in AMD's public manuals (APM volume 2, PPR for family 17h).
#include "pci.h"
static bool boost = true; static u32 want, slowest; static bool counts;
static u32 smn(u32 a) { struct pci root = {0}; u64 f = irq_save(); pci_w32(&root, 0x60, a); u32 v = pci_r32(&root, 0x64); irq_restore(f); return v; }     // registers of the chip's inner network
static u32 mhz(u32 i) { u64 p = rdmsr(0xc0010064 + i); u32 d = p >> 8 & 63; return p >> 63 && d ? (p & 255) * 200 / d : 0; }
static u32 celsius(void) { u32 v = smn(0x59800); s32 t = (v >> 21) / 8 - (v & 1 << 19 ? 49 : 0); return MAX(t, 0); }
// Two counters run while a processor works: one at its real speed, one at the nominal one.
void power_sample(struct cpu *c, u64 now) { if (!counts) return; u64 a = rdmsr(0xe8), m = rdmsr(0xe7), da = a - c->aperf, dm = m - c->mperf; if (dm > 200000 && dm < 1ull << 40) c->speed = da * mhz(0) / dm; c->aperf = a; c->mperf = m; c->seen = now; }
static u32 fastest(void) { u32 v = 0; u64 n = now_ns(); for (u32 i = 0; i < ncpu; i++) if (cpus[i].seen + 1500000000 > n) v = MAX(v, cpus[i].speed); return v; }
static void apply(void *a) { (void)a; u64 h = rdmsr(0xc0010015); wrmsr(0xc0010015, boost ? h & ~(1ull << 25) : h | 1ull << 25); wrmsr(0xc0010062, want); }      // each processor has its own
static s64 pw_read(struct file *f, void *b, u64 n, s64 *pos) {
    (void)f; char t[200]; u64 l = snprintf(t, sizeof t, "temperature %u\nmicrojoules %lu\nboost %d\npstate %u of %u\nmhz %u %u %u\nclock %u\n", celsius(), (rdmsr(0xc001029b) & 0xffffffff) * 1000000 >> (rdmsr(0xc0010299) >> 8 & 31), boost, want, slowest, mhz(0), mhz(1), mhz(2), fastest()), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; return k; }
static s64 pw_write(struct file *f, const void *b, u64 n, s64 *pos) {
    (void)f; (void)pos; char t[16]; if (n < 1 || n > 15) return -EINVAL; if (*(const char *)b == '\n') return n; memcpy(t, b, n); t[n] = 0; char *p = strchr(t, ' '); if (!p || p[1] < '0' || p[1] > '7') return -EINVAL; u32 v = p[1] - '0';
    if (!strncmp(t, "boost ", 6) && v < 2) boost = v; else if (!strncmp(t, "pstate ", 7) && v <= slowest) want = v; else return -EINVAL;
    for (u32 i = 0; i < ncpu; i++) if (cpus[i].online) { struct thread *w = thread_new("power", apply, 0); if (!w) return -ENOMEM; w->pin = i; thread_ready(w); } return n; }
static const struct fops ops = {.read = pw_read, .write = pw_write};
void power_init(void) {
    u32 v[4], id[4], e[4]; cpuid(0, 0, v); cpuid(1, 0, id); if (in_vm || v[1] != 0x68747541 || (id[0] >> 8 & 15) != 15 || (id[0] >> 20 & 255) != 8) return;      // family 17h only
    cpuid(0x80000000, 0, v); if (v[0] < 0x80000007) return; cpuid(0x80000007, 0, e); if ((e[3] & 0x280) != 0x280) return;                                          // clock states and boost can be set
    { u32 q[4]; cpuid(6, 0, q); counts = q[2] & 1; }
    slowest = rdmsr(0xc0010061) >> 4 & 7; want = rdmsr(0xc0010062) & 7; boost = !(rdmsr(0xc0010015) >> 25 & 1); dev_add("power", &ops, 0); kprintf("power: %u C, boost %s, %u/%u/%u MHz\n", celsius(), boost ? "on" : "off", mhz(0), mhz(1), mhz(2));
}
