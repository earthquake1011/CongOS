// The display part (DCN 2.1) of AMD's Renoir, Lucienne and Cezanne laptop chips. /dev/display tells which screen runs, where its beam is and which picture it shows; /dev/backlight tells
// how bright the lamp behind it is and takes "brightness N" with N from 5 to 100. The firmware has switched the screen on. The share of time in which the lamp is lit is all that is ever written here.
// Register numbers follow Linux's amdgpu driver (dcn_2_1_0_offset.h, renoir_ip_offset.h), Copyright Advanced Micro Devices, Inc., used under the MIT licence:
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files, to deal in the Software without restriction, provided that the above
//   copyright notice and this permission notice are included in all copies or substantial portions. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND.
#include "pci.h"
static volatile u32 *R; static u32 r(u32 n) { return R[0x34c0 + n]; }          // all registers used here lie in the third segment
enum { OTG = 0x80, HUBP = 0xdc,                                               // distance to the next screen timer and the next picture reader
    H_TOTAL = 0x1b2a, V_TOTAL = 0x1b2f, V_BLANK = 0x1b36, OTG_CONTROL = 0x1b41, OTG_STATUS = 0x1b49, POSITION = 0x1b4a, FRAMES = 0x1b4c,
    TILING = 0x5e7, PITCH = 0x607, ADDRESS = 0x60a, ADDRESS_HIGH = 0x60b, FLIP = 0x61b, INUSE = 0x621 };
static u64 tell(char *t, u64 cap) {
    u64 l = 0; for (u32 i = 0; i < 4; i++) { u32 o = i * OTG, h = i * HUBP, c = r(OTG_CONTROL + o); if (!(c & 1 << 16)) continue;      // a reader without a running screen may have no power: it is left alone
        u32 b = r(V_BLANK + o), p = r(POSITION + o); l += snprintf(t + l, cap - l, "screen %u\ntotal %u %u\nblank %u %u\nline %u\nstatus %x\nframe %u\npicture %x%08x\ninuse %x\npitch %u\ntiling %x\nflip %x\n", i, (r(H_TOTAL + o) & 0x7fff) + 1, (r(V_TOTAL + o) & 0x7fff) + 1, b & 0x7fff, b >> 16 & 0x7fff, p & 0x7fff, r(OTG_STATUS + o), r(FRAMES + o) & 0xffffff, r(ADDRESS_HIGH + h), r(ADDRESS + h), r(INUSE + h), (r(PITCH + h) & 0x3fff) + 1, r(TILING + h), r(FLIP + h)); if (l >= cap) return cap - 1; } return l; }
static s64 di_read(struct file *f, void *b, u64 n, s64 *pos) { (void)f; char t[1100]; u64 l = tell(t, sizeof t), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; return k; }
// When the beam leaves the picture next, and the time between two pictures: worked out from the frame counter and the current line, so that programs can sleep until then. False without a known screen.
bool display_beat(u64 *at, u64 *every) {
    static u64 t0, per = 16666667; static u32 f0, l0, scr = ~0u; if (!R) return false; if (scr == ~0u) { for (u32 i = 0; i < 4; i++) if (r(OTG_CONTROL + i * OTG) & 1 << 16) { scr = i; break; } if (scr == ~0u) return false; }
    u64 g = irq_save(); u32 o = scr * OTG, tot = (r(V_TOTAL + o) & 0x7fff) + 1, end = r(V_BLANK + o) & 0x7fff, f, l; do { f = r(FRAMES + o) & 0xffffff; l = r(POSITION + o) & 0x7fff; } while (f != (r(FRAMES + o) & 0xffffff)); u64 now = now_ns(); irq_restore(g);
    if (tot < 100 || end >= tot || l >= tot) return false; u32 n = (f - f0) & 0xffffff; if (!t0 || n > 1 << 22) { t0 = now; f0 = f; l0 = l; } else if (n >= 60) { u64 p = (now - t0) * tot / ((u64)n * tot + l - l0); if (p > 4000000 && p < 50000000) per = p; }
    *at = now + (end + tot - l - 1) % tot * per / tot + per / tot; *every = per; return true;
}
// The lamp is switched on and off many times a second; the counter says for how long of each turn it is on. After Linux's dce_panel_cntl.c. The firmware has chosen the length of a turn.
enum { PWM = 0x2888, PWM_PERIOD = 0x288a, PWM_LOCK = 0x288b };
static u32 turn(int *bits) { u32 p = r(PWM_PERIOD); int b = p >> 16 & 15; if (!b) b = 16; *bits = b; return p & ((1u << b) - 1); }
static int bright(void) { int b; u32 t = turn(&b), c = r(PWM); if (!t || !(c >> 31) || (c & 0xffff) < 2) return -1; return MIN((((u64)(c & 0xffff) << b) / t * 100 + 32768) >> 16, 100ull); }      // -1: the lamp is not driven from here
static void bright_set(int v) { int b; u32 t = turn(&b); u64 a = (u64)(65536 * v / 100) * t >> b; R[0x34c0 + PWM_LOCK] = r(PWM_LOCK) | 1u << 31 | 1; R[0x34c0 + PWM] = (r(PWM) & ~0xffffu) | (u32)MIN(a, 0xffffull); R[0x34c0 + PWM_LOCK] = r(PWM_LOCK) & ~1u; }
static s64 bl_read(struct file *f, void *b, u64 n, s64 *pos) { (void)f; char t[32]; u64 l = snprintf(t, sizeof t, "brightness %d\n", bright()), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; return k; }
static s64 bl_write(struct file *f, const void *b, u64 n, s64 *pos) { (void)f; (void)pos; if (!has_cap(ns0.user, CAP_SYS_ADMIN)) return -EPERM; char t[16] = {0}; if (n < 12 || n > 15) return -EINVAL; memcpy(t, b, n); if (strncmp(t, "brightness ", 11)) return -EINVAL; int v = 0; for (char *p = t + 11; *p && *p != '\n'; p++) { if (*p < 48 || *p > 57) return -EINVAL; v = v * 10 + *p - 48; } if (v < 5 || v > 100) return -EINVAL; if (bright() < 0) return -EIO; bright_set(v); return n; }      // never quite dark
static const struct fops bl_ops = {.read = bl_read, .write = bl_write};
static const struct fops ops = {.read = di_read};
void display_init(void) {
    for (int i = 0; i < npci; i++) { struct pci *p = &pcis[i]; if (p->vendor != 0x1002 || p->cls != 3) continue; bool known = p->device == 0x1636 || p->device == 0x164c || p->device == 0x1638; u64 a = pci_bar(p, 5, 0); kprintf("display: AMD %04x, registers at %lx%s\n", p->device, a, known ? "" : ", not a known chip"); if (!known || !a || R) continue;
        R = mmio_map(a, 0x80000, false); dev_add("display", &ops, 0); if (bright() >= 0) dev_add("backlight", &bl_ops, 0); kprintf("display: brightness %d%% (%x, %x)\n", bright(), r(PWM), r(PWM_PERIOD)); for (u32 k = 0; k < 4; k++) if (r(OTG_CONTROL + k * OTG) & 1 << 16) kprintf("display: screen %u runs, %u lines, shows %x%08x\n", k, (r(V_TOTAL + k * OTG) & 0x7fff) + 1, r(ADDRESS_HIGH + k * HUBP), r(ADDRESS + k * HUBP)); }
}
