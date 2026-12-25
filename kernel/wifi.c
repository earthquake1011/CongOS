// MediaTek MT7921 Wi-Fi. Register layout, start sequence and message formats follow the mt76 driver:
//   Copyright (C) 2020 MediaTek Inc., SPDX-License-Identifier: BSD-3-Clause-Clear, https://github.com/openwrt/mt76
// So far: start the chip with MediaTek's own firmware and ask for its address, abilities and temperature. Nothing is transmitted yet.
// Care for the chip: the firmware goes, unmodified, to the chip's RAM only. mcu() refuses every command that reaches the factory
// calibration memory (eFuse). The firmware's thermal protection is switched on before anything else. A failure stops the chip; there is no retry loop.
#ifndef WIFI_TEST                         // tools/wifitest.c supplies these against a simulated chip
#include "pci.h"
static volatile u32 *R;
static u32 rr(u32 a) { return R[a / 4]; }
static void wr(u32 a, u32 v) { R[a / 4] = v; }
#endif
#define MS 1000000ull
#define FW "/lib/firmware/mediatek/"
enum { DMA = 0xd4000, GLO = DMA + 0x208, OWN = 0xe0010, MISC = 0xe00f0, SLOT = 4096, RXLEN = 2048 };
static void set(u32 a, u32 v) { wr(a, rr(a) | v); }
static void clr(u32 a, u32 v) { wr(a, rr(a) & ~v); }
static u32 far(u32 addr) { u32 a = 0xfe24c; wr(a, (rr(a) & ~0xffffu) | addr >> 16); (void)rr(a); return 0x40000 + (addr & 0xffff); }   // chip addresses outside the window go through a movable page
static bool until(u32 a, u32 mask, u32 want, u32 ms) { for (u64 end = now_ns() + ms * MS;;) { if ((rr(a) & mask) == want) return true; if (now_ns() > end) return false; sleep_ns(MS); } }
static bool own(bool driver) { for (int k = 0; k < 10; k++) { wr(OWN, driver ? 2 : 1); if (until(OWN, 4, driver ? 0 : 4, 50)) return true; } return false; }

struct desc { u32 buf0, ctrl, buf1, info; };
struct ring { u32 reg, n, slots, at; struct desc *d; u8 *buf; };
static struct ring tx0, cmd, load, ev0, ev1, data;                 // frames, commands, firmware; events before and after the firmware runs, received frames
static const char *step = "";
static int order(u64 n) { int o = 0; while ((4096ull << o) < n) o++; return o; }
static bool ring(struct ring *q, u32 reg, u32 n, bool rx) {         // descriptor and buffer addresses must be below 4 GiB
    *q = (struct ring){ .reg = DMA + reg, .n = n, .slots = rx ? n : 8 }; q->d = page_alloc_dma32(order(n * 16)); if (!q->d) return false;
    if (reg != 0x300) { q->buf = page_alloc_dma32(order((u64)q->slots * (rx ? RXLEN : SLOT))); if (!q->buf) return false; }
    for (u32 i = 0; i < n; i++) if (rx) { q->d[i].buf0 = V2P(q->buf + i * RXLEN); q->d[i].ctrl = RXLEN << 16; } else q->d[i].ctrl = 1u << 31;
    wr(q->reg + 8, 0); wr(q->reg + 12, 0); wr(q->reg, V2P(q->d)); wr(q->reg + 4, n); return true;
}
static u8 *tx_slot(struct ring *q) {                                 // the next free buffer, or 0 when the chip stops taking them
    for (u64 end = now_ns() + 1000 * MS;;) { u32 x = rr(q->reg + 12); if (x < q->n && (q->at + q->n - x) % q->n < q->slots) return q->buf + q->at % q->slots * SLOT; if (now_ns() > end) return 0; udelay(5); breathe(); }
}
static void tx_go(struct ring *q, u32 len) {
    struct desc *d = &q->d[q->at]; d->buf0 = V2P(q->buf + q->at % q->slots * SLOT); d->buf1 = 0; d->info = 0; __atomic_store_n(&d->ctrl, len << 16 | 1u << 30, __ATOMIC_RELEASE);
    q->at = (q->at + 1) % q->n; wr(q->reg + 8, q->at);
}
static u32 rx_take(struct ring *q, u8 *out) {                        // copies one received buffer out and hands it back to the chip; 0 when there is none
    struct desc *d = &q->d[q->at]; u32 c = __atomic_load_n(&d->ctrl, __ATOMIC_ACQUIRE); if (!(c >> 31)) return 0;
    u32 len = c >> 16 & 0x3fff; if (len > RXLEN) len = RXLEN; if (out) memcpy(out, q->buf + q->at * RXLEN, len); d->info = 0; __atomic_store_n(&d->ctrl, RXLEN << 16, __ATOMIC_RELEASE); wr(q->reg + 8, q->at); q->at = (q->at + 1) % q->n; return len ? len : 1;
}

// Commands to the chip's processor. The answer lands in reply[] (header included); returns its length, or 0 on failure.
enum { C_ADDR = 1, C_START = 2, C_PATCH_ADDR = 5, C_PATCH_DONE = 7, C_LOCK = 0x10, C_CAPS = 0x8a, C_CONFIG = 0xca, C_EXT = 0xed, HDR = 36, X_TEMP = 0x2c };
static u8 reply[RXLEN], seq;
static u32 mcu(u8 id, u8 ext, u8 query, const void *req, u32 n, bool answer) {
    if (id == C_EXT && (ext == 0x01 || ext == 0x21)) { kprintf("wifi: refused a command for the factory calibration memory\n"); return 0; }
    u8 *b = tx_slot(&cmd); if (!b || n > SLOT - 64) return 0; seq = seq % 15 + 1; u8 s = seq; memset(b, 0, 64); if (n) memcpy(b + 64, req, n);
    *(u32 *)b = (n + 64) | 2u << 23 | 0x20u << 25; *(u32 *)(b + 4) = 1u << 31 | 1u << 16; *(u16 *)(b + 32) = n + 32; *(u16 *)(b + 34) = 0x8000; b[36] = id; b[37] = 0xa0; b[38] = query; b[39] = s; b[41] = ext; b[43] = ext != 0; tx_go(&cmd, n + 64);
    if (!answer) return 1;
    for (u64 end = now_ns() + 3000 * MS; now_ns() < end; sleep_ns(MS / 4)) { u32 l; while ((l = rx_take(&ev0, reply)) || (l = rx_take(&ev1, reply))) if (l > 32 && reply[29] == s) return l; while (rx_take(&data, 0)); }
    return 0;
}
static bool send_part(struct node *f, u64 off, u32 addr, u32 len, u32 mode) {
    u32 r[3] = { addr, len, mode }; if (!mcu(addr == 0x900000 || addr == 0x200000 ? C_PATCH_ADDR : C_ADDR, 0, 3, r, 12, true)) return false;
    while (len) { u32 k = len < SLOT ? len : SLOT; u8 *b = tx_slot(&load); if (!b || node_read(f, b, k, off) != k) return false; tx_go(&load, k); off += k; len -= k; }
    return until(load.reg + 12, ~0u, load.at, 1000);
}
static u32 be(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static struct node *file(const char *n) { struct node *f = path_lookup(0, n, true); return IS_ERR(f) ? 0 : f; }
static bool load_patch(void) {
    step = "patch file"; struct node *f = file(FW "WIFI_MT7961_patch_mcu_1_2_hdr.bin"); u8 h[96], s[64]; if (!f) return false; bool ok = false, locked = false;
    if (node_read(f, h, 96, 0) != 96) goto out; u32 n = be(h + 44); if (n > 16) goto out;
    step = "patch lock"; u32 op = 1; if (!mcu(C_LOCK, 0, 3, &op, 4, true)) goto out; if (reply[32] == 1) { ok = true; goto out; } if (reply[32] != 2) goto out; locked = true;
    step = "patch"; for (u32 i = 0; i < n; i++) {
        if (node_read(f, s, 64, 96 + i * 64) != 64 || (be(s) & 0xffff) != 2) goto out; u32 off = be(s + 4), addr = be(s + 12), len = be(s + 16), key = be(s + 20), mode = 1u << 31;
        if (off > f->size || len > f->size - off) goto out; if (key != ~0u && key >> 24 == 1) mode |= 1 | (key & 3) << 1 | 8; if (key != ~0u && key >> 24 == 2) mode |= 1 | 64 | 8;
        if (!send_part(f, off, addr, len, mode)) goto out;
    }
    step = "patch start"; u32 crc = 0; ok = mcu(C_PATCH_DONE, 0, 3, &crc, 4, true) != 0;
out: if (locked) { op = 0; if (!mcu(C_LOCK, 0, 3, &op, 4, true) || reply[32] != 3) ok = false; } node_put(f); return ok;
}
static char version[11];
static bool load_main(void) {
    step = "firmware file"; struct node *f = file(FW "WIFI_RAM_CODE_MT7961_1.bin"); u8 t[36], r[40]; if (!f) return false; bool ok = false; u64 off = 0; u32 from = 0;
    if (f->size < 36 || node_read(f, t, 36, f->size - 36) != 36 || f->size < 36 + t[2] * 40u) goto out; memcpy(version, t + 7, 10); u64 end = f->size - 36 - t[2] * 40u;
    step = "firmware"; for (u32 i = 0; i < t[2]; i++) {
        if (node_read(f, r, 40, end + i * 40) != 40) goto out; u32 addr = *(u32 *)(r + 16), len = *(u32 *)(r + 20); u8 fs = r[24]; if (len > end - off) goto out;
        if (!(fs & 64)) { if (fs & 32) from = addr; if (!send_part(f, off, addr, len, 1u << 31 | (fs & 1 ? 1 | 8 : 0) | (fs & 16 ? 64 : 0) | (fs & 6))) goto out; } off += len;
    }
    step = "firmware start"; u32 q[2] = { from != 0, from }; ok = mcu(C_START, 0, 3, q, 8, true) && until(MISC, 3, 3, 1500);
out: node_put(f); return ok;
}
static bool dma_start(void) {
    step = "DMA stop"; clr(GLO, 1 | 4 | 1u << 15 | 1u << 28 | 1u << 27 | 1u << 21); if (!until(GLO, 2 | 8, 0, 100)) return false;
    clr(DMA + 0x2b0, 1 << 6); set(0xd6004, 1u << 28); clr(DMA + 0x100, 0x30); set(DMA + 0x100, 0x30);
    step = "memory"; if (!ring(&tx0, 0x300, 256, false) || !ring(&cmd, 0x410, 256, false) || !ring(&load, 0x400, 128, false) || !ring(&ev0, 0x500, 8, true) || !ring(&ev1, 0x540, 64, true) || !ring(&data, 0x520, 256, true)) return false;
    static const u16 rx[] = { 0, 2, 3, 4, 5 }, tx[] = { 0, 1, 2, 3, 4, 5, 6 }; u32 at = 0;
    for (int i = 0; i < 5; i++, at += 0x40) wr(DMA + 0x680 + rx[i] * 4, at << 16 | 4); for (int i = 0; i < 7; i++, at += 0x40) wr(DMA + 0x600 + tx[i] * 4, at << 16 | 4); wr(DMA + 0x640, 0x340u << 16 | 4); wr(DMA + 0x644, 0x380u << 16 | 4);
    wr(DMA + 0x20c, ~0u); wr(DMA + 0x2f0, 0); set(GLO, 1 << 6 | 1 << 12 | 1u << 30 | 1 << 28 | 3 << 4 | 1 << 11 | 1 << 13 | 1 << 15 | 1 << 21); set(GLO, 1 | 4); set(0x2120, 2);
    wr(ev0.reg + 8, ev0.n - 1); wr(ev1.reg + 8, ev1.n - 1); wr(data.reg + 8, data.n - 1); return true;
}
static bool start(void) {
    step = "ownership"; if (!own(false) || !own(true)) return false; u32 id = rr(far(0x70010200)); if (id != 0x7961) { kprintf("wifi: unknown chip %x\n", id); return false; }
    step = "reset"; u32 a = far(0x18000140); clr(a, 1); sleep_ns(50 * MS); set(a, 1); if (!until(a, 16, 16, 500)) return false;
    wr(DMA + 0x204, 0); wr(0x10188, 0xff);                           // interrupts stay off: this stage polls
    if (!dma_start()) return false; step = "ownership after reset"; if (!own(true)) return false; set(0x10194, 1 << 8);
    if (!load_patch() || !load_main()) return false;
    step = "thermal protection"; struct { u16 id; u8 type, resp; u16 size, pad; char s[320]; } c = { 0 }; strlcpy(c.s, "DowngradeTxStreamTemp 105 115", sizeof c.s);   // one antenna from 115 C until it is back at 105 C, the limits mt76 uses
     return mcu(C_CONFIG, 0, 1, &c, sizeof c, false) != 0;
}
static void caps(void) {
    u32 l = mcu(C_CAPS, 0, 1, 0, 0, true), at = HDR + 4; if (l < at) { kprintf("wifi: no answer about its abilities\n"); return; }
    for (int n = *(u16 *)(reply + HDR); n > 0 && at + 8 <= l; n--) { u32 t = *(u32 *)(reply + at), k = *(u32 *)(reply + at + 4); u8 *v = reply + at + 8; if (k > l - at - 8) break;
        if (t == 7 && k >= 6) kprintf("wifi: address %02x:%02x:%02x:%02x:%02x:%02x\n", v[0], v[1], v[2], v[3], v[4], v[5]); at += 8 + k; }
}
static void bring_up(void) {
    u64 t = now_ns(); if (!start()) { kprintf("wifi: stopped at: %s (status %x, dma %x, sent %u/%u, taken %u/%u)\n", step, rr(MISC), rr(GLO), cmd.at, cmd.n ? rr(cmd.reg + 12) : 0, load.at, load.n ? rr(load.reg + 12) : 0); clr(GLO, 5); own(false); return; }
    kprintf("wifi: firmware %s runs after %lu ms\n", version, (now_ns() - t) / MS); caps();
    u8 q[8] = { 0 }; u32 l = mcu(C_EXT, X_TEMP, 1, q, 8, true); if (l >= HDR + 8) kprintf("wifi: chip temperature %u C\n", *(u32 *)(reply + HDR + 4)); else kprintf("wifi: no temperature\n");
}
#ifndef WIFI_TEST
static void worker(void *a) { (void)a; bring_up(); thread_exit(); }
void wifi_init(void) {
    struct pci *p = 0; for (int i = 0; i < npci && !p; i++) if (pcis[i].vendor == 0x14c3 && (pcis[i].device == 0x7961 || pcis[i].device == 0x0608)) p = &pcis[i]; if (!p) return;
    u64 sz = 0, b = pci_bar(p, 0, &sz); if (!b || sz < 0x100000) { kprintf("wifi: unexpected register window\n"); return; } pci_enable(p); R = mmio_map(b, sz, false); struct thread *t = thread_new("wifi", worker, 0); if (t) { t->cls = 1; thread_ready(t); }
}
#endif
