// The battery of MSI laptops whose keyboard controller we know: how full it is, whether it is charged, and how far it may be charged. A battery that is always plugged in lives longer when it is not
// kept full. /dev/battery tells all this and takes "limit 60", "limit 80" and "limit 100". The same controller looks after the fan, so only the one byte of the limit is ever written, only when asked, and
// only if the controller says the name of a known firmware. One thread talks to it; whoever reads the file gets what was heard last and never waits.
// Which byte means what is known from Linux's msi-ec driver and from MControlCenter (facts only, no code); how to ask is in the ACPI specification, chapter 12.
#include "pci.h"
#define MS 1000000ull
enum { CMD = 0x66, DATA = 0x62, FULL = 1, TAKING = 2, STATE = 0x31, CHARGE = 0x42, LIMIT = 0xef };
static char name[13]; static int limit, charge = -1, state = -1; static volatile int want; static u64 asked; static struct waitq q;
static bool until(int bit, bool on) { for (int i = 0; i < 120; i++) { if (!(inb(CMD) & bit) == !on) return true; if (i < 20) udelay(5); else sleep_ns(MS); } return false; }      // up to 100 ms, mostly asleep
static int get1(u8 a) { for (int i = 0; i < 8 && inb(CMD) & FULL; i++) { inb(DATA); udelay(50); } if (!until(TAKING, false)) return -EIO; outb(CMD, 0x80); if (!until(TAKING, false)) return -EIO; outb(DATA, a); if (!until(FULL, true)) return -EIO; return inb(DATA); }
static int get(u8 a) { int v = get1(a); for (int i = 0; i < 4; i++) { int w = get1(a); if (v >= 0 && w == v) return v; v = w; } return -EIO; }      // the firmware may ask at the same time: believe only what comes twice
static void set_limit(int n) {
    int v = get(LIMIT); if (v < 0 || !(v & 0x80)) { kprintf("battery: the limit cannot be read (%x), left alone\n", v); return; } if (v != (n | 0x80)) {
        bool ok = until(TAKING, false); if (ok) { outb(CMD, 0x81); ok = until(TAKING, false); } if (ok) { outb(DATA, LIMIT); ok = until(TAKING, false); } if (ok) { outb(DATA, n | 0x80); ok = until(TAKING, false); }
        sleep_ns(20 * MS); int w = get(LIMIT); kprintf("battery: limit %d%% -> %d%%%s\n", v & 0x7f, w & 0x7f, ok && w == (n | 0x80) ? "" : ", NOT taken"); v = w; } if (v >= 0 && v & 0x80) limit = v & 0x7f; }
static void hear(void) { int c = get(CHARGE), s = get(STATE); if (c >= 0 && c <= 101) charge = MIN(c, 100); if (s >= 0) state = s; }
static s64 bat_read(struct file *f, void *b, u64 n, s64 *pos) {
    (void)f; if (now_ns() > asked + 10000 * MS) wake_all(&q); asked = now_ns(); char t[120]; const char *s = state < 0 || !(state & 1) ? "none" : state & 2 ? "charging" : state & 4 ? "discharging" : state & 8 ? "full" : "idle";
    u64 l = snprintf(t, sizeof t, "charge %d\nstate %s %x\nlimit %d\nfirmware %s\n", charge, s, state, limit, name), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; return k; }
static s64 bat_write(struct file *f, const void *b, u64 n, s64 *pos) {
    (void)f; (void)pos; if (!has_cap(ns0.user, CAP_SYS_ADMIN)) return -EPERM; char t[12] = {0}; if (n < 8 || n > 10) return -EINVAL; memcpy(t, b, n); if (t[n - 1] == '\n') t[n - 1] = 0;
    int v = !strcmp(t, "limit 60") ? 60 : !strcmp(t, "limit 80") ? 80 : !strcmp(t, "limit 100") ? 100 : 0; if (!v) return -EINVAL; want = v; wake_all(&q); return n; }      // done by the thread a moment later; reading tells whether it was taken
static const struct fops ops = {.read = bat_read, .write = bat_write};
static void talk(void *a) {
    (void)a; for (int i = 0; i < 12; i++) { int c = get(0xa0 + i); if (c < 32 || c > 126) { name[i] = 0; break; } name[i] = c; } int v = strncmp(name, "14DLEMS1.1", 10) ? -1 : get(LIMIT);      // Modern 14 B5M
    if (v < 0 || !(v & 0x80)) { kprintf("battery: controller '%s' (%x) is not known, left alone\n", name, v); thread_exit(); }
    limit = v & 0x7f; hear(); kprintf("battery: controller %s, %d%% full, state %x, charged up to %d%%\n", name, charge, state, limit); dev_add("battery", &ops, 0);
    for (;;) { u64 f = irq_save(); if (!want) wait_on(&q, now_ns() < asked + 10000 * MS ? now_ns() + 3000 * MS : 0); irq_restore(f); int w = want; want = 0; if (w) set_limit(w); hear(); } }      // nobody looks: it sleeps
void ec_init(void) { if (in_vm) return; for (int i = 0; i < npci; i++) if (pcis[i].cls == 3 && (pci_r32(&pcis[i], 0x2c) & 0xffff) == 0x1462) { struct thread *t = thread_new("battery", talk, 0); if (t) thread_ready(t); return; } }
