// Sound through an Intel-style HD Audio controller and any codec with an analogue output (this laptop: AMD 1022:15e3 with Realtek ALC256).
// The codec describes itself as a graph; from every speaker, headphone and line-out pin the driver follows it back to a converter.
// Programs write samples to /dev/dsp (the OSS interface); each open file is a voice, and all voices are mixed here at 48 kHz.
// /dev/volume holds the volume, which starts at 30 %, and tells whether headphones are plugged in: then the speakers are silent.
#include "pci.h"
#define MS 1000000ul
enum { PER = 256, NPER = 8, AHEAD = 3, VLEN = 16384, RATE = 48000 };   // frames: 5.3 ms per interrupt, mixed 16 ms ahead
static volatile u8 *H; static u32 *corb; static u64 *rirb; static u32 rp, S; static u8 cad; static bool running; static s16 *ring; static u32 fillp;
static struct waitq bell; static volatile bool rang; static struct pin { u8 nid, dev; } pins[8]; static int npins, volume = 30; static bool muted, phones;
static u32 r32(u32 o) { return *(volatile u32 *)(H + o); } static void w32(u32 o, u32 v) { *(volatile u32 *)(H + o) = v; } static u16 r16(u32 o) { return *(volatile u16 *)(H + o); }
static void w16(u32 o, u16 v) { *(volatile u16 *)(H + o) = v; } static void w8(u32 o, u8 v) { H[o] = v; }
static bool until(u32 o, u32 mask, u32 want) { for (int i = 0; i < 100; i++) { if ((r32(o) & mask) == want) return true; sleep_ns(MS); } return false; }
static u32 ask(u8 nid, u32 verb) {                                   // one command, one answer; ~0 when the codec is silent
    u32 at = (r16(0x48) + 1) & 255; corb[at] = (u32)cad << 28 | (u32)nid << 20 | verb; __atomic_thread_fence(__ATOMIC_SEQ_CST); w16(0x48, at);
    for (u64 end = now_ns() + 50 * MS; now_ns() < end; udelay(10)) while ((r16(0x58) & 255) != rp) { rp = (rp + 1) & 255; u64 v = __atomic_load_n(&rirb[rp], __ATOMIC_ACQUIRE); w8(0x5d, 5); if (!(v >> 36 & 1)) return v; }   // bit 36: the codec spoke unasked
    return ~0u;
}
static u32 get(u8 n, u32 verb, u8 v) { return ask(n, verb << 8 | v); } static u32 param(u8 n, u8 p) { return get(n, 0xf00, p); }
static int inputs(u8 n, u8 *o, int max) {
    u32 l = param(n, 14); if (l == ~0u || l & 0x80) return 0; int k = 0; l &= 127; for (u32 i = 0; i < l; i += 4) { u32 v = get(n, 0xf02, i); for (u32 j = 0; j < 4 && i + j < l; j++, v >>= 8) { u8 a = v; if (a & 0x80 && k) { for (u8 b = o[k - 1] + 1; b <= (a & 127) && k < max; b++) o[k++] = b; } else if (k < max) o[k++] = a & 127; } } return k;
}
static bool route(u8 n, int depth) {                                 // opens the way from node n back to a converter
    u32 w = param(n, 9), type = w >> 20 & 15; if (w == ~0u || w & 0x200 || depth > 5) return false; get(n, 0x705, 0); u32 cap = param(w & 8 ? n : 1, 18), zero = cap & 127;
    if (type == 0) { ask(n, 2 << 16 | 0x11); get(n, 0x706, 0x10); ask(n, 3 << 16 | 0xb000 | zero); return true; }       // 48 kHz, 16 bit, stereo; stream 1; 0 dB
    if (depth && type != 2 && type != 3) return false; u8 c[32]; int k = inputs(n, c, 32);
    for (int i = 0; i < k; i++) if (route(c[i], depth + 1)) { if (type != 2 && k > 1) get(n, 0x701, i); if (w & 2) ask(n, 3 << 16 | 0x7000 | i << 8 | (param(w & 8 ? n : 1, 13) & 127)); if (w & 4) ask(n, 3 << 16 | 0xb000 | zero); return true; }
    return false;
}
static void outputs(void) {                                          // headphones silence the speakers
    phones = false; for (int i = 0; i < npins; i++) if (pins[i].dev == 2 && get(pins[i].nid, 0xf09, 0) >> 31) phones = get(pins[i].nid, 0xf09, 0) != ~0u;
    for (int i = 0; i < npins; i++) { bool on = pins[i].dev == 2 ? phones || npins == 1 : pins[i].dev != 1 || !phones; get(pins[i].nid, 0x707, on ? pins[i].dev == 2 ? 0xc0 : 0x40 : 0); }
}
static bool codec(void) {
    u32 v = param(0, 0), k = param(0, 4); if (v == ~0u || !v) return false; for (u32 g = k >> 16 & 255, e = g + (k & 255); g < e; g++) if ((param(g, 5) & 127) == 1) {
        get(g, 0x705, 0); sleep_ns(20 * MS); u32 m = param(g, 4); npins = 0;
        for (u32 n = m >> 16 & 255, z = n + (m & 255); n < z && npins < 8; n++) { u32 w = param(n, 9); if ((w >> 20 & 15) != 4 || w & 0x200) continue; u32 pc = param(n, 12), def = get(n, 0xf1c, 0), dev = def >> 20 & 15; if (!(pc & 16) || def >> 30 == 1 || dev > 2) continue;
            if (!route(n, 0)) continue; if (pc & 1 << 16) get(n, 0x70c, 2); pins[npins++] = (struct pin){ n, dev }; }
        if (npins) { kprintf("sound: codec %x, %d outputs, codec node %u drives the first\n", v, npins, pins[0].nid); return true; } }
    return false;
}

// Voices
struct voice { s16 *buf; u32 r, w, r0, frac, rate, ch, bytes, high, lim, span; u64 at; bool go, dry, hold; struct evq q; }; static struct voice *vs[32];
static u32 room(struct voice *v) { u32 u = v->w - v->r; return u < v->lim ? v->lim - u : 0; }        // a program can ask for less buffering, so that its sound comes sooner
// Mixing takes 5 ms at a time, but whoever shows pictures to the sound wants to know better: between two periods the position moves on with the clock.
static u32 place(struct voice *v) { u32 d = v->r - v->r0; u64 e = (now_ns() - v->at) * v->rate / 1000000000; return !v->go || e >= d ? v->r : v->r0 + (u32)e; }
static bool mix(s32 *o) {                                            // adds one period of every voice; false when nothing plays
    bool any = false; memset(o, 0, PER * 8); for (int i = 0; i < 32; i++) { struct voice *v = vs[i]; if (!v || !v->go) continue; any = true; v->r0 = v->r; v->at = now_ns(); u32 step = ((u64)v->rate << 16) / RATE;
        for (int k = 0; k < PER; k++) { if (v->w - v->r < 2) { if (v->w != v->r && v->dry) v->r = v->w; if (v->w == v->r) v->go = false; break; }
            s16 *a = v->buf + v->r % VLEN * 2, *b = v->buf + (v->r + 1) % VLEN * 2; s32 f = v->frac >> 1; o[k * 2] += a[0] + ((b[0] - a[0]) * f >> 15); o[k * 2 + 1] += a[1] + ((b[1] - a[1]) * f >> 15); v->frac += step; v->r += v->frac >> 16; v->frac &= 0xffff; if ((s32)(v->w - v->r) < 0) v->r = v->w; }
        ev_wake(&v->q); } return any;
}
static void fill(void) {
    static s32 t[PER * 2]; u32 now = r32(S + 4) / 4 / PER % NPER; s32 g = muted ? 0 : volume * volume * 65536 / 10000; static int quiet;
    while ((fillp - now + NPER) % NPER < AHEAD || (fillp - now + NPER) % NPER > AHEAD + 1) { bool any = mix(t); s16 *o = ring + fillp * PER * 2; for (int i = 0; i < PER * 2; i++) { s64 x = (s64)t[i] * g >> 16; o[i] = x > 32767 ? 32767 : x < -32768 ? -32768 : x; } fillp = (fillp + 1) % NPER; quiet = any ? 0 : quiet + 1; }
    if (quiet > RATE / PER * 3) { quiet = 0; running = false; w32(S, r32(S) & 0xffffff & ~2u); }     // three silent seconds: stop, so that nothing wakes the processor
}
static void go(void) {
    w32(S, 0); until(S, 2, 0); w32(S, 1); until(S, 1, 1); w32(S, 0); until(S, 1, 0); w8(S + 3, 0x1c); w32(S + 8, NPER * PER * 4); w16(S + 12, NPER - 1); w16(S + 18, 0x11); u64 *bdl = P2V(V2P(ring) + 0x3000);
    w32(S + 0x18, V2P(bdl)); w32(S + 0x1c, V2P(bdl) >> 32); memset(ring, 0, NPER * PER * 4); fillp = 0; running = true; outputs(); for (u32 i = 0; i < AHEAD; i++) fillp = i + 1; w32(S, 1 << 20 | 4 | 2);
}
static void irq(void *a) { (void)a; u32 s = r32(0x24); if (!s) return; w8(S + 3, 0x1c); rang = true; wake_all(&bell); }
static bool playing(void) { for (int i = 0; i < 32; i++) if (vs[i] && vs[i]->go) return true; return false; }
static void worker(void *a) {
    struct pci *p = a; w32(8, 0); until(8, 1, 0); sleep_ns(MS); w32(8, 1); if (!until(8, 1, 1)) { kprintf("sound: the controller does not start\n"); thread_exit(); } sleep_ns(5 * MS); u16 there = r16(0xe);
    u8 *m = page_alloc_dma32(2); if (!m) thread_exit(); corb = (void *)m; rirb = (void *)(m + 1024); ring = page_alloc_dma32(2); if (!ring) thread_exit();
    w8(0x4c, 0); w8(0x5c, 0); sleep_ns(MS); w8(0x4e, 2); w8(0x5e, 2); w32(0x40, V2P(corb)); w32(0x44, V2P(corb) >> 32); w32(0x50, V2P(rirb)); w32(0x54, V2P(rirb) >> 32); w16(0x4a, 0x8000); sleep_ns(MS); w16(0x4a, 0); w16(0x48, 0); w16(0x58, 0x8000); w16(0x5a, 1); rp = 0; w8(0x4c, 2); w8(0x5c, 3);      // answers are flagged, or the controller stops after the first
    bool ok = false; for (cad = 0; cad < 15 && !ok; cad++) if (there >> cad & 1 && codec()) { ok = true; break; } if (!ok) { w32(8, 0); thread_exit(); }          // for example the HDMI half of the graphics chip
    u16 cap = r16(0); S = 0x80 + (cap >> 8 & 15) * 0x20; u64 *b = (u64 *)((u8 *)ring + 0x3000); for (int i = 0; i < NPER; i++) { b[i * 2] = V2P(ring) + i * PER * 4; b[i * 2 + 1] = 1ull << 32 | PER * 4; }
    extern void hda_ready(void); hda_ready(); bool msi = pci_irq(p, irq, 0, false); w32(0x20, msi ? 1u << 31 | 1u << (cap >> 8 & 15) : 0); u64 look = 0;
    for (;;) { rang = false; if (!running && playing()) { go(); look = 0; } if (running) { fill(); if (now_ns() > look) { look = now_ns() + 500 * MS; bool was = phones; u32 k = 0; for (int i = 0; i < npins; i++) if (pins[i].dev == 2) k |= get(pins[i].nid, 0xf09, 0); if ((k >> 31) != was) outputs(); } }
        u64 f = irq_save(); if (!rang) wait_on(&bell, running ? now_ns() + (msi ? 8 : 4) * MS : 0); irq_restore(f); }
}
static void start(struct voice *v) { if (!v->go && !v->hold) { v->go = true; rang = true; wake_all(&bell); } }
static int dsp_open(struct file *f) { int i = 0; while (i < 32 && vs[i]) i++; if (i == 32) return -EBUSY; struct voice *v = kzalloc(sizeof *v); if (!v) return -ENOMEM; if (!(v->buf = page_alloc(4))) { kfree(v); return -ENOMEM; } v->rate = RATE; v->ch = 2; v->bytes = 2; v->high = 1; v->lim = VLEN; vs[i] = v; f->priv = v; return 0; }
static void dsp_release(struct file *f) { struct voice *v = f->priv; v->dry = true; v->hold = false; if (v->w - v->r > 2) start(v); while (v->go && !sig_pending() && running) if (!wait_on(&v->q.w, now_ns() + 500 * MS)) break; for (int i = 0; i < 32; i++) if (vs[i] == v) vs[i] = 0; page_free(v->buf, 4); kfree(v); }    // what was written is played to the end
static s64 dsp_write(struct file *f, const void *b, u64 n, s64 *pos) {
    (void)pos; struct voice *v = f->priv; u32 fr = v->ch * v->bytes; const u8 *p = b; u64 left = n / fr; if (!left) return n ? -EINVAL : 0;
    while (left) { if (!room(v)) { start(v); if (f->flags & O_NONBLOCK) break; int r = EV_WAIT(&v->q, room(v) >= v->lim / 8); if (r) { if (p == (const u8 *)b) return r; break; } }
        u32 k = MIN((u64)MIN(room(v), 1024), left); for (u32 i = 0; i < k; i++, p += fr) { s16 *o = v->buf + (v->w + i) % VLEN * 2; for (u32 c = 0; c < 2; c++) { const u8 *q = p + (c < v->ch ? c : 0) * v->bytes; o[c] = v->bytes == 1 ? (q[0] - 128) << 8 : (s16)(q[v->high - 1] | q[v->high] << 8); } } v->w += k; left -= k; if (v->w - v->r >= MIN(PER * (AHEAD + 3), v->lim * 3 / 4)) start(v); breathe(); }
    return p == (const u8 *)b ? -EAGAIN : p - (const u8 *)b;
}
static int dsp_poll(struct file *f, struct pollent *e) { struct voice *v = f->priv; ev_add(&v->q, e); u32 u = v->w - place(v); return (u < v->lim && v->lim - u >= v->lim / 8) || v->w - v->r <= v->lim / 2 ? POLLOUT : 0; }      // half empty is always reason enough: only mixing wakes the writer, and a small buffer must not run dry until then
static void limit(struct voice *v) { if (v->span) v->lim = MIN(MAX(v->span / (v->ch * v->bytes), PER * 2), VLEN); }     // the size was asked for in bytes, and the format may still change: ALSA asks while it tries out 6 channels, then plays 2
static s64 dsp_ioctl(struct file *f, u32 c, u64 arg) {
    struct voice *v = f->priv; u32 fr = v->ch * v->bytes, *a = (u32 *)arg; if (c == 0x5000) { v->r = v->w = v->r0 = v->frac = 0; v->go = false; return 0; } if (c == 0x5008) { start(v); return 0; }
    if (c == 0x5001) { v->dry = true; if (v->w != v->r) start(v); int r = EV_WAIT(&v->q, !v->go); v->dry = false; return r; } if (!user_ok(a, c == 0x8010500c ? 16 : 4, true)) return -EFAULT;
    if (c == 0xc0045002) { v->rate = *a = MIN(MAX(*a, 4000), 192000); return 0; } if (c == 0xc0045003) { v->ch = *a ? 2 : 1; limit(v); return 0; } if (c == 0xc0045006) { v->ch = *a = MIN(MAX(*a, 1), 8); limit(v); return 0; }
    if (c == 0xc0045005) { if (*a == 8 || *a == 0x1000 || *a == 0x8000 || *a == 0x10) { v->bytes = *a == 8 ? 1 : *a == 0x10 ? 2 : 4; v->high = *a == 0x1000 ? 3 : *a == 0x8000 ? 2 : 1; limit(v); } *a = v->bytes == 1 ? 8 : v->bytes == 2 ? 0x10 : v->high == 2 ? 0x8000 : 0x1000; return 0; }      // 8, 16, 24 in 32, or 32 bit
    if (c == 0x8004500b) { *a = 0x9018; return 0; } if (c == 0xc0045004) { *a = 1024 * fr; return 0; } if (c == 0xc004500a) { u64 z = (u64)MIN(*a >> 16, 1024) << MIN(*a & 63, 20); v->span = z; limit(v); return 0; }
    if (c == 0x8004500f) { *a = 0x1200; return 0; } if (c == 0x40045010) { v->hold = !(*a & 2); if (!v->hold && v->w != v->r) start(v); return 0; }          // it can be told when to begin, and knows its position
    if (c == 0x800c5012) { if (!user_ok(a, 12, true)) return -EFAULT; u64 done = (u64)place(v) * fr; a[0] = done; a[1] = 1; a[2] = done % (v->span ? v->span : VLEN * fr); return 0; } if (c == 0x80045017) { *a = (v->w - place(v)) * fr; return 0; }
    if (c == 0x8010500c) { a[0] = room(v) / 1024; a[1] = v->lim / 1024; a[2] = 1024 * fr; a[3] = room(v) * fr; return 0; } return -EINVAL;
}
static s64 vol_read(struct file *f, void *b, u64 n, s64 *pos) { (void)f; char t[80]; u64 l = snprintf(t, 80, "volume %d\nmuted %d\noutput %s\n", volume, muted, phones ? "headphones" : "speakers"), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; return k; }
static s64 vol_write(struct file *f, const void *b, u64 n, s64 *pos) { (void)f; (void)pos; char t[32]; if (n > 31) return -EINVAL; memcpy(t, b, n); t[n] = 0; char *p = strchr(t, ' '); if (!p || p[1] < '0' || p[1] > '9') return -EINVAL; int v = 0; for (p++; *p >= '0' && *p <= '9' && v < 1000; p++) v = v * 10 + *p - '0'; if (!strncmp(t, "volume ", 7)) volume = MIN(v, 100); else if (!strncmp(t, "muted ", 6)) muted = v; else return -EINVAL; return n; }
static const struct fops dsp_ops = { .open = dsp_open, .release = dsp_release, .write = dsp_write, .poll = dsp_poll, .ioctl = dsp_ioctl }, vol_ops = { .read = vol_read, .write = vol_write };
void hda_ready(void) { dev_add("dsp", &dsp_ops, 0); dev_add("volume", &vol_ops, 0); }
void hda_init(void) {                                                // graphics chips carry a second controller for HDMI: those are skipped
    for (int i = 0; i < npci; i++) if (pcis[i].cls == 4 && pcis[i].sub == 3 && pcis[i].vendor != 0x1002 && pcis[i].vendor != 0x10de) { struct pci *p = &pcis[i]; H = pci_map(p, 0); if (!H) continue; pci_enable(p); if (p->vendor == 0x1022) pci_w16(p, 0x42, (pci_r16(p, 0x42) & ~7) | 2);      // memory accesses see the processor's caches
        struct thread *t = thread_new("sound", worker, p); if (t) thread_ready(t); return; }
}
void hda_stop(void) { if (!S) return; running = false; for (int i = 0; i < 32; i++) if (vs[i]) vs[i]->go = false; w32(S, 0); w32(0x20, 0); for (int i = 0; i < npins; i++) get(pins[i].nid, 0x707, 0); sleep_ns(5 * MS); w32(8, 0); }      // silent first, so that the speakers do not click
