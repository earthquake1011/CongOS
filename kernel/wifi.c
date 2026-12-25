// MediaTek MT7921 Wi-Fi. Register layout, start sequence and message formats follow the mt76 driver:
//   Copyright (C) 2020 MediaTek Inc., SPDX-License-Identifier: BSD-3-Clause-Clear, https://github.com/openwrt/mt76
// Starts the chip with MediaTek's own firmware, listens for networks and joins one with WPA2 (AES). Frames travel in groups
// (block acknowledgement) and are read in place, without copying them out of the chip's buffers first.
// Transmit power is capped at 20 dBm, the general world-wide limit, on top of the factory limits in the chip.
// Care for the chip: the firmware goes, unmodified, to the chip's RAM only. mcu() refuses every command that reaches the factory
// calibration memory (eFuse), except the one that tells the firmware to use what is stored there. The firmware's thermal protection is switched on before anything else. A failure stops the chip; there is no retry loop.
#ifndef WIFI_TEST                         // tools/wifitest.c supplies these against a simulated chip
#include "pci.h"
#include "net.h"
static volatile u32 *R;
static u32 rr(u32 a) { return R[a / 4]; }
static void wr(u32 a, u32 v) { R[a / 4] = v; }
static struct waitq bell; static volatile bool rang; static bool bells;
static void irq(void *a) { (void)a; R[0xd4204 / 4] = 0; rang = true; wake_all(&bell); }      // silent until the worker has emptied the rings
static void rest(u64 ns) { u64 f = irq_save(); if (!rang) wait_on(&bell, now_ns() + ns); irq_restore(f); }
#else
static struct waitq bell; static bool rang, bells = true, in_vm; static void rest(u64 ns) { sleep_ns(ns); }
#endif
#include "wpa.h"
#define MS 1000000ul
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
    q->reg = DMA + reg; q->n = n; q->slots = rx ? n : 8; q->at = 0; if (!q->d && !(q->d = page_alloc_dma32(order(n * 16)))) return false;
    if (reg != 0x300 && !q->buf) { q->buf = page_alloc_dma32(order((u64)q->slots * (rx ? RXLEN : SLOT))); if (!q->buf) return false; }
    for (u32 i = 0; i < n; i++) if (rx) { q->d[i].buf0 = V2P(q->buf + i * RXLEN); q->d[i].info = 0; q->d[i].ctrl = RXLEN << 16; } else q->d[i].ctrl = 1u << 31;
    wr(q->reg + 8, 0); wr(q->reg + 12, 0); wr(q->reg, V2P(q->d)); wr(q->reg + 4, n); return true;
}
static u8 *tx_slot(struct ring *q) {                                 // the next free buffer, or 0 when the chip stops taking them
    for (u64 end = now_ns() + 1000 * MS;;) { u32 x = rr(q->reg + 12); if (x < q->n && (q->at + q->n - x) % q->n < q->slots) return q->buf + q->at % q->slots * SLOT; if (now_ns() > end) return 0; udelay(5); breathe(); }
}
static void tx_go(struct ring *q, u32 len) {
    struct desc *d = &q->d[q->at]; d->buf0 = V2P(q->buf + q->at % q->slots * SLOT); d->buf1 = 0; d->info = 0; __atomic_store_n(&d->ctrl, len << 16 | 1u << 30, __ATOMIC_RELEASE);
    q->at = (q->at + 1) % q->n; wr(q->reg + 8, q->at);
}
// Commands to the chip's processor. The answer lands in reply[] (header included); returns its length, or 0 on failure.
enum { C_ADDR = 1, C_START = 2, C_PATCH_ADDR = 5, C_PATCH_DONE = 7, C_LOCK = 0x10, C_CAPS = 0x8a, C_CONFIG = 0xca, C_EXT = 0xed, HDR = 36, X_TEMP = 0x2c };
static u8 reply[RXLEN], seq; static u32 reply_len;
static bool scan_done, channel_held; static u8 scanned;
static u32 rx_mine; static void network(const u8 *b, u32 len); static void sent(const u8 *b, u32 len);
static bool take(struct ring *q, u8 s) {                             // handles what one ring holds; true once the answer to command s is in reply[]
    bool found = false; u32 k = 0; for (; !found; k++) {
        struct desc *d = &q->d[q->at]; u32 c = __atomic_load_n(&d->ctrl, __ATOMIC_ACQUIRE); if (!(c >> 31)) break;
        const u8 *f = q->buf + q->at * RXLEN; u32 l = c >> 16 & 0x3fff, w = *(u32 *)f, type = w >> 27; if (l > RXLEN) l = RXLEN; if (type == 7 && (w >> 16 & 15) == 1) type = 8;
        if (l < 12); else if (type == 2 || type == 8) network(f, l); else if (type == 6) sent(f, l);
        else if (type == 7 && l > 32) { if (f[30] & 4) { if (f[28] == 0x27) channel_held = true; } else if (f[28] == 0x0d) { scan_done = true; scanned = l > HDR + 4 ? f[HDR + 4] : 0; } else if (s && f[29] == s) { memcpy(reply, f, l); reply_len = l; found = true; } }
        d->info = 0; __atomic_store_n(&d->ctrl, RXLEN << 16, __ATOMIC_RELEASE); if (k % 16 == 15) wr(q->reg + 8, q->at); q->at = (q->at + 1) % q->n;
    }
    if (k % 16) wr(q->reg + 8, (q->at + q->n - 1) % q->n); return found;
}
static u32 mcu(u8 id, u8 ext, u8 query, const void *req, u32 n, bool answer) {
    static const u8 use_factory[4] = { 0, 1, 0, 0 };                 // read all calibration from the chip itself, nothing supplied by us
    if (id == C_EXT && (ext == 0x01 || (ext == 0x21 && (n != 4 || memcmp(req, use_factory, 4))))) { kprintf("wifi: refused a command for the factory calibration memory\n"); return 0; }
    u8 *b = tx_slot(&cmd); if (!b || n > SLOT - 64) return 0; seq = seq % 15 + 1; u8 s = seq; memset(b, 0, 64); if (n) memcpy(b + 64, req, n);
    *(u32 *)b = (n + 64) | 2u << 23 | 0x20u << 25; *(u32 *)(b + 4) = 1u << 31 | 1u << 16; *(u16 *)(b + 32) = n + 32; *(u16 *)(b + 34) = 0x8000; b[36] = id; b[37] = 0xa0; b[38] = query; b[39] = s; b[41] = ext; b[43] = ext != 0; tx_go(&cmd, n + 64);
    if (!answer) return 1;
    for (u64 end = now_ns() + 3000 * MS; now_ns() < end; sleep_ns(MS / 4)) if (take(&ev0, s) || take(&ev1, s) || take(&data, s)) return reply_len;
    return 0;
}
static bool uni_wait(u16 id, const void *req, u32 n, bool wait) {     // the newer command format; true when the firmware accepted it
    u8 *b = tx_slot(&cmd); if (!b || n > SLOT - 48) return false; seq = seq % 15 + 1; u8 s = seq; memset(b, 0, 48); memcpy(b + 48, req, n);
    *(u32 *)b = (n + 48) | 2u << 23 | 0x20u << 25; *(u32 *)(b + 4) = 1u << 31 | 1u << 16; *(u16 *)(b + 32) = n + 16; *(u16 *)(b + 34) = id; b[37] = 0xa0; b[39] = s; b[43] = 7; tx_go(&cmd, n + 48); if (!wait) return true;
    for (u64 end = now_ns() + 3000 * MS; now_ns() < end; sleep_ns(MS / 4)) if (take(&ev0, s) || take(&ev1, s) || take(&data, s)) return reply_len >= HDR + 8 && reply[HDR] == id && !*(u32 *)(reply + HDR + 4);
    return false;
}
static bool uni(u16 id, const void *req, u32 n) { return uni_wait(id, req, n, true); }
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
    step = "memory"; if (!ring(&tx0, 0x300, 512, false) || !ring(&cmd, 0x410, 256, false) || !ring(&load, 0x400, 128, false) || !ring(&ev0, 0x500, 8, true) || !ring(&ev1, 0x540, 64, true) || !ring(&data, 0x520, 512, true)) return false;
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
static u8 mac[6];
static void caps(bool tell) {
    u32 l = mcu(C_CAPS, 0, 1, 0, 0, true), at = HDR + 4; if (l < at) { kprintf("wifi: no answer about its abilities\n"); return; }
    for (int n = *(u16 *)(reply + HDR); n > 0 && at + 8 <= l; n--) { u32 t = *(u32 *)(reply + at), k = *(u32 *)(reply + at + 4); u8 *v = reply + at + 8; if (k > l - at - 8) break;
        if (t == 7 && k >= 6) memcpy(mac, v, 6), !tell ? (void)0 : kprintf("wifi: address %02x:%02x:%02x:%02x:%02x:%02x\n", v[0], v[1], v[2], v[3], v[4], v[5]); at += 8 + k; }
}
static bool rsn_ok(const u8 *v, u32 k, bool *pmf) {                 // AES for single and group traffic, and a shared password
    if (k < 8 || memcmp(v, "\1\0\0\x0f\xac\4", 6)) return false; u32 n = v[6] | v[7] << 8, at = 8; bool pair = false, psk = false; if (n > 8 || at + n * 4 + 2 > k) return false;
    for (; n; n--, at += 4) if (!memcmp(v + at, "\0\x0f\xac\4", 4)) pair = true; n = v[at] | v[at + 1] << 8; at += 2; if (n > 8 || at + n * 4 > k) return false;
    for (; n; n--, at += 4) if (!memcmp(v + at, "\0\x0f\xac\2", 4)) psk = true; *pmf = at + 2 <= k && v[at] & 0x40; return pair && psk;
}
// What programs see and ask for, through /dev/wifi.
enum { STARTING, SCANNING, IDLE, JOINING, ONLINE, FAILED }; static int state; static const char *problem = "";
static struct { char ssid[33], pass[64]; bool want, scan, change; } ask_; static struct waitq idle;
// Networks heard so far. Everything here comes from strangers over the air: check every length, never print control characters.
struct bss { u8 id[6], ch, sec, gen, len; s8 dbm; u8 name[33]; bool ccmp, pmf, wmm, ht; u8 ampdu, mcs[2], rsn[66]; u16 htcap; }; static struct bss nets[64], shown[64]; static int nnets, nshown;
static struct bss ap; static bool joining, authorised, lost; static int auth_status, assoc_status, reason; static u16 aid;      // the network being joined
struct meta { u64 pn; u16 sn; u8 tid, kid, part; bool secret, one, qos; };
static void manage(const u8 *f, u32 n); static void in_order(const struct meta *m, const u8 *eth, u32 n); static void move_on(u8 tid, u16 to);
static u64 pn48(const u8 *p) { return p[0] | (u64)p[1] << 8 | (u64)p[2] << 16 | (u64)p[3] << 24 | (u64)p[4] << 32 | (u64)p[5] << 40; }
static void network(const u8 *b, u32 len) {
    if (len < 24) return; const u8 *pn = 0, *g4 = 0; const u32 *w = (const u32 *)b; u32 a = w[1], at = 24; int dbm = -128; if (a & (1u << 25 | 1u << 27 | 1u << 28) || w[2] & (1u << 23 | 1u << 24)) return;
    if (a & 1 << 14) { g4 = b + at; at += 16; } if (a & 1 << 11) { pn = b + at; at += 16; } if (a & 1 << 12) at += 8;
    if (a & 1 << 13) { u32 r = at + 4; at += 8; if (a & 1 << 15) { r = at + 24; at += 72; } if (r + 4 > len) return; for (int i = 0; i < 2; i++) { int v = ((int)b[r + i] - 220) / 2; if (b[r + i] && v > dbm && v < 0) dbm = v; } }
    at += (w[2] >> 14 & 3) * 2; if (at + 20 > len) return; const u8 *f = b + at; if (g4 && g4 + 16 > b + len) return;
    struct meta m = { .tid = w[2] >> 16 & 15, .kid = a >> 21 & 3, .part = w[4] & 3, .one = (w[3] >> 16 & 3) == 1, .secret = (a >> 16 & 31) && !(a & 3u << 23) }; if (m.secret) { if (!pn || pn + 16 > b + len) return; m.pn = pn48(pn); }
    if (joining && !(w[2] & 1u << 13) && f[0] == 0x84 && !memcmp(f + 10, ap.id, 6)) { move_on(f[17] >> 4, (f[18] | f[19] << 8) >> 4); return; } if (at + 24 > len) return;      // the sender has given up on older frames
    if (w[2] & 1u << 13) { if (joining) { if (g4) { m.qos = g4[0] & 0x80; m.sn = (g4[8] | g4[9] << 8) >> 4; } in_order(&m, f, len - at); } return; }                                               // the chip already turned it into an Ethernet frame
    if ((f[0] & 12) == 8) {                                          // data as sent over the air: only whole frames from the access point to us
        u32 h = f[0] & 0x80 ? 26 : 24; if (!joining || f[0] & 0x40 || (f[1] & 7) != 2 || f[22] & 15 || len - at < h + 8 || w[4] & 3 || memcmp(f + h, "\xaa\xaa\3\0\0\0", 6)) return;
        static u8 e[RXLEN]; u32 n = len - at - h - 6; memcpy(e, f + 4, 6); memcpy(e + 6, f + 16, 6); memcpy(e + 12, f + h + 6, n); m.qos = f[0] & 0x80; m.sn = (f[22] | f[23] << 8) >> 4; if (m.qos) m.tid = f[24] & 15; in_order(&m, e, n + 12); return;
    }
    if (joining && !memcmp(f + 4, mac, 6) && !memcmp(f + 10, ap.id, 6)) rx_mine++, manage(f, len - at);
    if (at + 36 > len) return; if (f[0] != 0x80 && f[0] != 0x50) return;      // beacons and probe responses
    struct bss n = { .ch = w[3] >> 8, .dbm = dbm, .gen = 3 }; memcpy(n.id, f + 16, 6); bool priv = f[34] & 16;
    for (at += 36; at + 2 <= len && at + 2 + b[at + 1] <= len; at += 2 + b[at + 1]) { const u8 *v = b + at + 2; u8 id = b[at], k = b[at + 1];
        if (id == 0 && k <= 32) { n.len = k; for (int i = 0; i < k; i++) n.name[i] = v[i] < 32 || v[i] == 127 ? '?' : v[i]; }
        else if (id == 3 && k == 1) n.ch = v[0]; else if (id == 45 && k == 26) { n.ht = true; n.htcap = v[0] | v[1] << 8; n.ampdu = v[2] & 31; n.mcs[0] = v[3]; n.mcs[1] = v[4]; } else if (id == 61 && k >= 1) { n.ch = v[0]; if (n.gen < 4) n.gen = 4; } else if (id == 191 && n.gen < 5) n.gen = 5; else if (id == 255 && k >= 1 && v[0] == 35) n.gen = 6;
        else if (id == 48 && k >= 8 && k <= 64) { memcpy(n.rsn, v - 2, k + 2); n.ccmp = rsn_ok(v, k, &n.pmf); n.sec |= 2; u32 c = 8 + (v[6] | v[7] << 8) * 4; if (c + 2 <= k) { u32 m = v[c] | v[c + 1] << 8; for (u32 i = 0; i < m && c + 6 + i * 4 <= k; i++) if (v[c + 5 + i * 4] == 8) n.sec |= 4; else if (v[c + 5 + i * 4] == 1) n.sec |= 16; else n.sec |= 32; } }
        else if (id == 221 && k >= 4 && !memcmp(v, "\x00\x50\xf2\x01", 4)) n.sec |= 1; else if (id == 221 && k >= 7 && !memcmp(v, "\x00\x50\xf2\x02", 4)) n.wmm = true; }
    if (!n.sec && priv) n.sec = 8;
    int i = 0; while (i < nnets && memcmp(nets[i].id, n.id, 6)) i++; if (i == nnets) { if (nnets == 64) return; nnets++; } else { if (nets[i].dbm > n.dbm) n.dbm = nets[i].dbm; if (!n.len && nets[i].len) { n.len = nets[i].len; memcpy(n.name, nets[i].name, 33); } } nets[i] = n;
}
static int channel(int i) { return i < 13 ? i + 1 : i < 21 ? 36 + (i - 13) * 4 : i < 33 ? 100 + (i - 21) * 4 : 149 + (i - 33) * 4; }   // 13 at 2.4 GHz, 25 at 5 GHz
static void rmw(u32 a, u32 mask, u32 v) { wr(a, (rr(a) & ~mask) | v); }
static bool channels(int allowed) {                                   // the firmware may transmit by itself only on the allowed channel; 0: nowhere
    struct { u8 cc[4], bw2, bw5, bw6, z, n2, n5, n6, z2; struct { u16 ch, z; u32 flags; } c[38]; } d = { "00", 0, 3, 3, 0, 13, 25, 0, 0 }; for (int i = 0; i < 38; i++) { d.c[i].ch = channel(i); d.c[i].flags = channel(i) == allowed ? 0 : 2; }
    return mcu(0x0f, 0, 1, &d, sizeof d, false);
}
static bool radio(void) {                                            // receiver set-up, in the order mt76 uses
    step = "factory calibration"; u8 e[4] = { 0, 1, 0, 0 }; if (!mcu(C_EXT, 0x21, 1, e, 4, true)) return false;
    rmw(0xf004, 0xfff8, 1536 << 3); set(0xf000, 1 << 15 | 1 << 19); for (u32 i = 0; i < 20; i++) { rmw(0x30230, 0x3ff, i | 1 << 12); if (!until(0x30230, 1u << 31, 0, 5)) return false; }
    static const struct { u32 tmac, rmac, mib, dma, wtbl; } r[2] = { { 0x21000, 0x21400, 0x24800, 0x21e00, 0x23400 }, { 0xa1000, 0xa1400, 0xa4800, 0xa1e00, 0xa3400 } };
    for (int i = 0; i < 2; i++) { rmw(r[i].tmac + 0xf4, 0x3f, 0x3f | 1 << 17 | 1 << 18); set(r[i].rmac + 0x3c4, 1 << 30); set(r[i].rmac + 0x380, 1 << 30); set(r[i].mib + 4, 3 << 8); rmw(r[i].dma, 0xfff8 | 1 << 23, 1536 << 3); rmw(r[i].wtbl + 8, 3u << 30 | 3 << 24, 3 << 24); }
    step = "frame protection"; struct { u8 idx, band, z[2]; u32 len, pkt; } p = { 1, 0, { 0 }, 0x92b, 2 }; if (!mcu(C_EXT, 0x3e, 1, &p, sizeof p, true)) return false;
    step = "receiver"; u8 on[4] = { 1 }; if (!mcu(C_EXT, 0x46, 1, on, 4, true)) return false;
    step = "channel list"; if (!channels(0)) return false;
    step = "receive path"; u8 c[80] = { 1, 1, 0, 2, 3 }; if (!mcu(C_EXT, 0x4e, 1, c, sizeof c, true)) return false;
    step = "interface"; struct { u8 omac, band; u16 z; u16 tag, len; u8 active, link, addr[6]; } v = { .len = 12, .active = 1 }; memcpy(v.addr, mac, 6); if (!uni(1, &v, sizeof v)) return false;
    struct { u8 idx, z[3]; u16 tag, len; u8 active, omac, hw, band; u32 type; u8 state, wmm, id[6]; u16 bmc, bcn; u8 dtim, mode; u16 sta, basic; u8 ext, link; } b = { .len = 32, .active = 1, .type = 0x10001, .state = 1, .bmc = 19, .sta = 19 }; return uni(2, &b, sizeof b);
}
static bool scan(u8 round) {                                         // passive: only listens. The chip stays about 95 ms on a channel and beacons come every 102 ms, so one round can miss some
    struct ssid { u32 len; u8 s[32]; } __attribute__((packed));
    static struct __attribute__((packed)) { u8 seq, bss, type, ssid_type, nssid, probes, func, ver; struct ssid s[4]; u16 delay, dwell, timeout; u8 ch_type, nch; u8 ch[32][2]; u16 ies_len; u8 ies[600]; u8 next, next_ssid; u16 min_dwell; u8 ext[32][2]; struct ssid es[6]; u8 bssid[6], rnd[6], pad[63], type_ext; } q;
    _Static_assert(sizeof q == 1186, "scan request layout"); memset(&q, 0, sizeof q); q.seq = round; q.ssid_type = 1; q.func = 1 << 5; q.ver = 1; q.ch_type = 4; q.nch = 32; q.next = 6; memset(q.bssid, 0xff, 6);
    for (int i = 0; i < 38; i++) { u8 *c = i < 32 ? q.ch[i] : q.ext[i - 32]; c[0] = i < 13 ? 1 : 2; c[1] = channel(i); }
    step = "scan"; if (round == 1) nnets = 0; scan_done = false; if (!mcu(3, 0, 1, &q, sizeof q, false)) return false;
    for (u64 end = now_ns() + 15000 * MS; !scan_done; sleep_ns(MS)) { take(&ev0, 0); take(&ev1, 0); take(&data, 0); if (now_ns() > end) return false; } take(&data, 0); kprintf("wifi: round %u: %u channels, %d networks so far\n", round, scanned, nnets); return true;
}
// ---- joining a network
enum { SLOTS = 256 };
static u32 mgmt(u8 *f, u8 kind); static u8 *txbuf; static bool busy[SLOTS]; static u16 spare[SLOTS], nspare; static u32 dropped, tx_ok, tx_bad, badrun; static u64 heard; static u8 rsn_ie[22] = { 48, 20, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 2, 0, 0 };
static bool tx_frame(const u8 *f, u32 n, bool manage, u8 queue, bool protect) {      // never waits: called from any thread. Frames are Ethernet, or 802.11 for management
    if (!nspare || n > RXLEN - 64 || n < 14 || !txbuf) { dropped++; return false; } u32 i = spare[--nspare];
    u8 *b = txbuf + i * RXLEN; u32 *t = (u32 *)b, qos = ap.wmm ? 8 : 0; memset(b, 0, 64); memcpy(b + 64, f, n); busy[i] = true;
    t[0] = (n + 32) | (u32)(manage ? 0x10 : queue) << 25;
    if (manage) { t[1] = 1u << 31 | 1 | 2 << 16 | 12 << 11; t[2] = 1u << 31 | 1 << 13 | (f[0] & 12) << 2 | f[0] >> 4; t[3] = 15 << 11 | 1 << 28; t[6] = 4; t[7] = 24 << 11; if (f[0] == 0xd0 && f[24] == 3 && !f[25]) t[5] = 1 << 14; }      // lowest rate, both antennas
    else { t[1] = 1u << 31 | 1 | (f[12] >= 6 ? 1 << 15 : 0); t[2] = 2 << 4 | qos; t[3] = 15 << 11 | (protect ? 2 : 0); t[7] = 2 << 20 | qos << 16; }
    *(u16 *)(b + 32) = i | 0x8000; *(u32 *)(b + 40) = V2P(b + 64); *(u16 *)(b + 44) = n | 0x8000;
    struct desc *d = &tx0.d[tx0.at]; d->buf0 = V2P(b); d->buf1 = 0; d->info = 0; __atomic_store_n(&d->ctrl, 64u << 16 | 1u << 30, __ATOMIC_RELEASE); tx0.at = (tx0.at + 1) % tx0.n; wr(tx0.reg + 8, tx0.at); return true;
}
static void sent(const u8 *b, u32 len) { u32 n = *(u16 *)(b + 2) & 0x3ff; for (u32 i = 0; i < n && 12 + i * 4 <= len; i++) { u32 v = *(u32 *)(b + 8 + i * 4); if (v >> 31) { n++; continue; } if (v >> 13 & 3) { tx_bad++; badrun++; } else { tx_ok++; badrun = 0; heard = now_ns(); } v = v >> 16 & 0x7fff; if (v < SLOTS && busy[v]) { busy[v] = false; spare[nspare++] = v; } } }
static u32 tlv(u8 *b, u32 at, u16 tag, const void *v, u16 n) { *(u16 *)(b + at) = tag; *(u16 *)(b + at + 2) = n + 4; memcpy(b + at + 4, v, n); return at + 4 + n; }
static bool station(bool peer, u8 state) {                           // table entry 1: the access point; 19: what it sends to everybody
    u8 m[256] = { 0 }; m[1] = peer ? 1 : 19; m[4] = 1; m[5] = peer ? 0 : 14; u32 at = 8, cnt = 2;
    struct { u32 type; u8 conn, qos; u16 aid; u8 id[6]; u16 extra; } b = { peer ? 0x10002 : 0x10020, 2, peer && ap.wmm, aid, { 0 }, state == 2 && peer ? 1 : 3 }; memcpy(b.id, ap.id, 6); at = tlv(m, at, 0, &b, 16);
    if (peer) {
        bool g5 = ap.ch > 14; if (ap.ht) { u16 h[2] = { ap.htcap & 0x2d, 0 }; at = tlv(m, at, 9, h, 4); cnt++; }
        struct { u16 basic; u8 type, ampdu, rts, rcpi, z[2]; } y = { g5 ? 0x15 : 0xf, (g5 ? 8 : 3) | (ap.ht ? 16 : 0), ap.ampdu, 0, 220 + 2 * ap.dbm, { 0 } }; at = tlv(m, at, 0x15, &y, 8);
        struct { u16 legacy; u8 mcs[10]; } r = { g5 ? 0x3fc0 : 0x3fcf, { ap.mcs[0], ap.mcs[1] } }; at = tlv(m, at, 1, &r, 12); struct { u32 flags; u8 state, z[3]; } t = { 0, state, { 0 } }; at = tlv(m, at, 7, &t, 8); cnt += 3;
    }
    u8 w[96] = { peer ? 1 : 19, 1 }; u32 k = 8, nw = 3; struct { u8 id[6], muar, skip, cf, qos, mesh, adm; u16 aid; u8 baf, aad; } g = { { 0 }, peer ? 0 : 14, 0, 0, peer && ap.wmm, 0, 0, peer ? aid : 0, 0, 0 }; memcpy(g.id, ap.id, 6); k = tlv(w, k, 0, &g, 16);
    static const u8 rx[8] = { 0, 1, 1, 1 }, trans[4] = { 1 }, z[4]; k = tlv(w, k, 1, rx, 8); k = tlv(w, k, 6, trans, 4); if (peer && ap.ht) { u8 h[8] = { 1, ap.htcap & 1, ap.ampdu & 3, ap.ampdu >> 2 & 7 }; k = tlv(w, k, 2, h, 8); k = tlv(w, k, 13, z, 4); nw += 2; }
    w[2] = nw; at = tlv(m, at, 13, w, k); m[2] = cnt; return uni(3, m, at);
}
static bool set_key(bool peer, u8 id, const u8 *key) {
    u8 m[8 + 80] = { 0, peer ? 1 : 19, 1, 0, 1, peer ? 0 : 14 }; *(u16 *)(m + 8) = 17; *(u16 *)(m + 10) = 44; m[13] = 1; m[16] = 5; m[17] = 36; m[18] = id; m[19] = 16; memcpy(m + 20, key, 16); return uni(3, m, sizeof m);
}
static bool power(void) {                                            // at most 20 dBm (40 half steps) on every channel and at every rate
    static const u8 g5[] = { 36, 38, 40, 42, 44, 46, 48, 50, 52, 54, 56, 58, 60, 62, 64, 100, 102, 104, 106, 108, 110, 112, 114, 116, 118, 120, 122, 124, 126, 128, 132, 134, 136, 138, 140, 142, 144, 149, 151, 153, 155, 157, 159, 161, 165, 169, 173, 177 };
    static u8 m[44 + 8 * 162]; for (int band = 1; band <= 2; band++) for (u32 i = 0, n = band == 1 ? 14 : sizeof g5; i < n; i += 8) {
        u32 k = n - i < 8 ? n - i : 8; memset(m, 0, 44); m[4] = k; m[5] = band; m[8] = m[9] = '0'; for (u32 j = 0; j < k; j++) { u8 *c = m + 44 + j * 162; memset(c, 40, 162); c[0] = band == 1 ? i + j + 1 : g5[i + j]; if (c[0] == 177) m[6] = 1; }
        if (!mcu(0x5d, 0, 1, m, 44 + k * 162, false)) return false; u32 r[2] = { 0x820c8000, 0 }; if (!mcu(0xc0, 0, 0, r, 8, true)) return false; }   // the read gives the firmware time to take the table in
    return true;
}
static bool hold_channel(bool on) {                                  // keep the radio on the access point's channel until the connection is complete
    struct { u8 z[4]; u16 tag, len; u8 bss, token, ch, sco, band, bw, mid, mid2, bw2, m1, m2, type; u32 ms; u8 which, z2[3]; } r = { .len = 24, .token = 1, .ch = ap.ch, .band = ap.ch > 14 ? 2 : 1, .mid = ap.ch, .m1 = ap.ch, .ms = 3000, .which = 255 };
    struct { u8 z[4]; u16 tag, len; u8 bss, token, which, z2[5]; } a = { .tag = 1, .len = 12, .token = 1, .which = 255 }; if (!on) return uni_wait(0x27, &a, sizeof a, false);
    channel_held = false; if (!uni_wait(0x27, &r, sizeof r, false)) return false; for (u64 end = now_ns() + 2000 * MS; !channel_held; sleep_ns(MS / 2)) { take(&ev0, 0); take(&ev1, 0); take(&data, 0); if (now_ns() > end) return false; } return true;
}
static bool connected(void) {                                        // tell the firmware about the network we now belong to
    bool g5 = ap.ch > 14; struct { u8 idx, z[3]; u16 tag, len; u8 active, omac, hw, band; u32 type; u8 state, wmm, id[6]; u16 bmc, bcn; u8 dtim, mode; u16 sta, basic; u8 ext, link; u16 qtag, qlen; u8 qos, z2[3]; } b = { .len = 32, .active = 1, .type = 0x10001, .bmc = 19, .sta = 19, .bcn = 100, .dtim = 1, .mode = g5 ? 0x11 : 0xe, .basic = g5 ? 0x18 : 0x13, .qtag = 15, .qlen = 8, .qos = ap.wmm }; memcpy(b.id, ap.id, 6);
    struct { u8 idx, z[3]; u16 tag, len; u8 ch, mid, mid2, bw, tx, rx, slot, op, sco, band, z2[2]; } r = { .tag = 2, .len = 16, .ch = ap.ch, .mid = ap.ch, .tx = 2, .rx = 3, .slot = 1, .band = g5 };
    struct { struct { u16 min, max, txop, aifs; u8 z[2]; } e[4]; u8 bss, qos, wmm, z; } q = { { { 7, 15, 94, 2, { 0 } }, { 3, 7, 47, 2, { 0 } }, { 15, 1023, 0, 3, { 0 } }, { 15, 1023, 0, 7, { 0 } } }, 0, ap.wmm, 0, 0 };   // standard waiting times before sending
    return uni(2, &b, sizeof b) && uni(2, &r, sizeof r) && station(true, 2) && mcu(0x1d, 0, 1, &q, sizeof q, false) && station(false, 2);
}
static struct { u8 kind, tid, token; u16 first, size; } todo[8]; static u32 todoh, todot;
static u32 mgmt(u8 *f, u8 kind) { memset(f, 0, 24); f[0] = kind; memcpy(f + 4, ap.id, 6); memcpy(f + 10, mac, 6); memcpy(f + 16, ap.id, 6); return 24; }
static void manage(const u8 *f, u32 n) {
    if (f[0] == 0xb0 && n >= 30) auth_status = f[24] | f[25] ? -2 : f[26] == 2 && !f[27] ? f[28] | f[29] << 8 : -2;
    if (f[0] == 0x10 && n >= 30) { assoc_status = f[26] | f[27] << 8; aid = (f[28] | f[29] << 8) & 0x3fff; }
    if ((f[0] == 0xc0 || f[0] == 0xa0) && n >= 26) { reason = f[24] | f[25] << 8; lost = true; }
    if (f[0] == 0xd0 && n >= 28 && f[24] == 3 && todoh - todot < 8) {        // agreements about grouping, handled outside the receive path
        u32 i = todoh % 8, cap = f[25] == 0 ? f[27] | f[28] << 8 : n >= 31 ? f[29] | f[30] << 8 : 0; todo[i].token = f[26]; todo[i].tid = cap >> 2 & 7;
        if (f[25] == 0 && n >= 33 && cap & 2 && !(cap >> 5 & 1)) { todo[i].kind = 0; todo[i].first = (f[31] | f[32] << 8) >> 4; todoh++; }
        if (f[25] == 1 && n >= 33 && !f[27] && !f[28] && !todo[i].tid) { todo[i].kind = 1; u32 z = cap >> 6; todo[i].size = z && z < 64 ? z : 64; todoh++; }
        if (f[25] == 2) { cap = f[26] | f[27] << 8; todo[i].tid = cap >> 12 & 7; todo[i].kind = cap >> 11 & 1 ? 2 : 3; todoh++; } }
}
static bool ask(const u8 *f, u32 n, int *status) {                   // three tries, 300 ms each
    *status = -1; for (int k = 0; k < 3; k++) { if (!tx_frame(f, n, true, 0, false)) return false; for (u64 end = now_ns() + 300 * MS; now_ns() < end; sleep_ns(MS / 4)) { take(&ev0, 0); take(&ev1, 0); take(&data, 0); if (*status != -1) return !*status; if (lost) return false; } } return false;
}

// The four-way handshake: both sides prove they know the password without sending it, and agree on fresh keys. The access point then hands out the group key.
static struct { bool have, keyed; u8 pmk[32], an[32], sn[32], next[48], ptk[48], gtk[16], gid; u64 replay; bool seen; const char *problem; } ws;
static u8 eq[4][512]; static u16 eqn[4]; static u32 eqh, eqt; static u64 pn_one[16], pn_all[4]; static struct netif nif;
static void payload(const struct meta *m, const u8 *e, u32 n) {
    if (n < 14) return; bool secret = m->secret; if (secret) heard = now_ns();
    if (secret) { if (!ws.keyed) return; u64 *last = m->one ? &pn_one[m->tid] : &pn_all[m->kid]; if (m->pn < *last || (m->pn == *last && m->part != 1 && m->part != 2)) return; *last = m->pn; }                    // a number seen before means a replayed frame
    if (e[12] == 0x88 && e[13] == 0x8e) { if (!memcmp(e + 6, ap.id, 6) && n - 14 <= 512 && eqh - eqt < 4) { memcpy(eq[eqh % 4], e + 14, n - 14); eqn[eqh++ % 4] = n - 14; } return; }
    if (secret && authorised) net_rx(&nif, e, n);                    // nothing unencrypted ever reaches the network stack
}
// Frames sent as a group are acknowledged together, and the ones that got lost come again later. This puts them back in order: up to 64 wait per
// traffic class, for at most 100 ms.
static struct batch { bool on, started; u16 head; u32 count; struct { struct meta m; u16 n; u64 at; } s[64]; u8 *buf; } batch[8]; static u32 late, regrouped;
static void hand(struct batch *b) { u32 i = b->head % 64; if (b->s[i].n) { payload(&b->s[i].m, b->buf + i * RXLEN, b->s[i].n); b->s[i].n = 0; b->count--; } b->head = (b->head + 1) & 4095; }
static void ready(struct batch *b) { while (b->count && b->s[b->head % 64].n) hand(b); }
static void skip_to(struct batch *b, u16 to) { while (b->head != to) { if (!b->count) { b->head = to; break; } hand(b); } ready(b); }
static void move_on(u8 tid, u16 to) { if (tid < 8 && batch[tid].on && ((to - batch[tid].head) & 4095) < 2048) skip_to(&batch[tid], to); }
static void in_order(const struct meta *m, const u8 *e, u32 n) {
    struct batch *b = m->one && m->qos && m->tid < 8 ? &batch[m->tid] : 0; if (!b || !b->on || n > RXLEN) { payload(m, e, n); return; }
    u32 d = (m->sn - b->head) & 4095; if (d >= 2048) { if (!b->started || ((d == 4095) && (m->part == 1 || m->part == 2))) payload(m, e, n); return; } b->started = true;
    if (!d) { payload(m, e, n); b->head = (b->head + 1) & 4095; ready(b); return; }
    if (d >= 64) skip_to(b, (m->sn - 63) & 4095); u32 i = m->sn % 64; if (b->s[i].n) return; b->count++; b->s[i].at = now_ns(); b->s[i].m = *m; b->s[i].n = n; memcpy(b->buf + i * RXLEN, e, n); regrouped++; ready(b);
}
static void overdue(void) { for (int t = 0; t < 8; t++) for (struct batch *b = &batch[t]; b->count;) { u32 k = 0; while (!b->s[(b->head + k) % 64].n) k++; if (now_ns() - b->s[(b->head + k) % 64].at < 100 * MS) break; b->head = (b->head + k) & 4095; late += k; ready(b); } }
static void forget(struct batch *b) { for (int i = 0; i < 64; i++) b->s[i].n = 0; b->count = 0; }
static int asked; static u64 asked_at; static bool grouping; static u32 tx_data;
static bool group(bool tx, u8 tid, u16 first, u16 size, bool on) {   // tells the chip about a grouping agreement
    u8 m[64] = { 0, 1, 1, 0, 1 }, w[40] = { 1, 2, 1 }; struct { u8 tid, type, z[2]; u16 sn; u8 en, z2; u16 size; u8 id[6], rtid, sel, sb, band, z3[4]; } a = { tid, tx ? 1 : 2, { 0 }, tx && on ? first : 0, tx && on, 0, on ? size : 0, { 0 }, tx ? 0 : tid, 0, !tx, 0, { 0 } }; if (!tx) memcpy(a.id, ap.id, 6);
    u32 k = tlv(w, 8, 8, &a, sizeof a); if (!uni(3, m, tlv(m, 8, 13, w, k))) return false; memset(m + 8, 0, sizeof m - 8); struct { u8 tid, type, amsdu, en; u16 first, size; } r = { tid, tx ? 1 : 2, 0, on << tid, first, size }; return uni(3, m, tlv(m, 8, 6, &r, sizeof r));
}
static void agreements(void) {
    u8 f[40]; for (; todot != todoh; todot++) { u8 k = todo[todot % 8].kind, tid = todo[todot % 8].tid; u16 first = todo[todot % 8].first; struct batch *b = &batch[tid];
        if (k == 0) { if (!b->buf) b->buf = page_alloc_dma32(order(64 * RXLEN)); bool ok = b->buf != 0; if (ok) { forget(b); b->head = first; b->started = false; b->on = true; if (!group(false, tid, first, 64, true)) ok = b->on = false; } u32 n = mgmt(f, 0xd0); u16 cap = 2 | tid << 2 | 64 << 6; u8 a[9] = { 3, 1, todo[todot % 8].token, ok ? 0 : 37, 0, cap, cap >> 8, 0, 0 }; memcpy(f + n, a, 9); tx_frame(f, n + 9, true, 0, false); }
        if (k == 1) grouping = group(true, tid, 0, todo[todot % 8].size, true); if (k == 2 && b->on) { move_on(tid, (b->head + 64) & 4095); b->on = false; group(false, tid, 0, 0, false); } if (k == 3 && grouping) { grouping = false; group(true, tid, 0, 0, false); } }
    if (authorised && ap.ht && ap.wmm && !grouping && asked < 3 && tx_data > 2 && now_ns() > asked_at) { asked++; asked_at = now_ns() + 1000 * MS; u32 n = mgmt(f, 0xd0); u16 cap = 2 | 64 << 6; u8 a[9] = { 3, 0, asked, cap, cap >> 8, 0, 0, 0, 0 }; memcpy(f + n, a, 9); tx_frame(f, n + 9, true, 0, false); }
}
static void key_reply(u16 info, const u8 *replay, const u8 *nonce, const u8 *d, u32 n, const u8 *ptk) {
    u8 f[14 + 99 + 32] = { 0 }, t[20]; memcpy(f, ap.id, 6); memcpy(f + 6, mac, 6); f[12] = 0x88; f[13] = 0x8e; u8 *e = f + 14; e[0] = 1; e[1] = 3; e[3] = 95 + n; e[4] = 2; e[5] = info >> 8; e[6] = info; memcpy(e + 9, replay, 8); if (nonce) memcpy(e + 17, nonce, 32); e[98] = n; if (n) memcpy(e + 99, d, n);
    struct mac_key k = mac_key(ptk, 16); hmac_sha1(&k, e, 99 + n, t); memcpy(e + 81, t, 16); tx_frame(f, 14 + 99 + n, false, 3, ws.keyed);
}
static bool group_key(const u8 *d, u32 n, bool first, u64 pn) {      // d: the decrypted key data; pn: the last frame number already used with this key
    const u8 *g = 0; bool rsn = false; for (u32 at = 0; at + 2 <= n && at + 2 + d[at + 1] <= n && !(d[at] == 221 && !d[at + 1]); at += 2 + d[at + 1]) { const u8 *v = d + at; if (v[0] == 48) rsn = !memcmp(v, ap.rsn, v[1] + 2); if (v[0] == 221 && v[1] == 22 && !memcmp(v + 2, "\0\x0f\xac\1", 4)) g = v; }
    if (first && !rsn) { ws.problem = "the router's security details changed on the way: possibly a fake router"; return false; } if (!g) { ws.problem = "no usable group key"; return false; }
    u8 id = g[6] & 3; if (ws.gid == id + 1 && same(ws.gtk, g + 8, 16)) return true; pn_all[id] = pn; if (!set_key(false, id, g + 8)) return false; memcpy(ws.gtk, g + 8, 16); ws.gid = id + 1; return true;
}
static void handshake(u8 *e, u32 n) {
    if (n < 99 || e[1] != 3 || e[4] != 2) return; u32 body = e[2] << 8 | e[3], info = e[5] << 8 | e[6], dl = e[97] << 8 | e[98]; if (body < 95 || body + 4 > n || 99 + dl > body + 4) return; n = body + 4; if ((info & 7) != 2 || !(info & 0x80) || info & 0xc00) return;
    u64 rc = 0; for (int i = 0; i < 8; i++) rc = rc << 8 | e[9 + i]; if (ws.seen && rc <= ws.replay) return; bool pair = info & 8; u8 rb[8]; memcpy(rb, e + 9, 8);
    if (!(info & 0x100)) {                                           // message 1: the router's random number. Not protected, so nothing in use changes yet
        if (!pair) return; memcpy(ws.an, e + 17, 32); wpa_ptk(ws.pmk, ap.id, mac, ws.an, ws.sn, ws.next); ws.have = true; key_reply(0x10a, rb, ws.sn, rsn_ie, 22, ws.next); return; }
    const u8 *ptk = pair ? ws.next : ws.ptk; if (pair ? !ws.have : !ws.keyed) return; u8 m[16], t[20]; memcpy(m, e + 81, 16); memset(e + 81, 0, 16); struct mac_key k = mac_key(ptk, 16); hmac_sha1(&k, e, n, t); if (!same(m, t, 16)) return;
    if (!(info & 0x1000) || (pair && (!(info & 0x40) || memcmp(ws.an, e + 17, 32))) || !aes_unwrap(ptk + 16, e + 99, dl)) return; ws.replay = rc; ws.seen = true;
    if (!pair) { if (group_key(e + 99, dl - 8, false, pn48(e + 65))) key_reply(0x302, rb, 0, 0, 0, ws.ptk); return; }
    bool fresh = !ws.keyed || !same(ws.ptk, ptk, 48); const u8 *d = e + 99; bool ok = false; for (u32 at = 0; at + 2 <= dl - 8 && at + 2 + d[at + 1] <= dl - 8; at += 2 + d[at + 1]) if (d[at] == 48 && d[at + 1] + 2 <= 66 && !memcmp(d + at, ap.rsn, d[at + 1] + 2)) ok = true;
    if (!ok) { ws.problem = "the router's security details changed on the way: possibly a fake router"; return; }
    key_reply(0x30a, rb, 0, 0, 0, ptk); if (fresh) { memset(pn_one, 0, sizeof pn_one); for (int t = 0; t < 8; t++) forget(&batch[t]); if (!set_key(true, 0, ptk + 32)) { ws.problem = "the chip refused the key"; return; } memcpy(ws.ptk, ptk, 48); ws.keyed = true; }      // the same key is never installed twice: that would restart its counter
    if (group_key(e + 99, dl - 8, true, pn48(e + 65))) authorised = true;
}
static void pump(void) { take(&ev0, 0); take(&ev1, 0); take(&data, 0); while (eqt != eqh) { handshake(eq[eqt % 4], eqn[eqt % 4]); eqt++; } agreements(); overdue(); }
static void net_send(struct netif *n, const void *f, u32 len) { (void)n; if (authorised) { tx_data++; tx_frame(f, len, false, 1, true); } }
static bool final;                                                   // trying again would not help
static bool join(const char *ssid, const char *pass) {
    static const u8 rates[] = { 1, 8, 0x82, 0x84, 0x8b, 0x96, 12, 18, 24, 36, 50, 4, 48, 72, 96, 108 }, rates5[] = { 1, 8, 0x8c, 18, 0x98, 36, 0xb0, 72, 96, 108 }, wmm[] = { 221, 7, 0, 0x50, 0xf2, 2, 0, 1, 0 };
    u32 sl = strlen(ssid), pl = strlen(pass); int best = -1; bool heard = false; for (int i = 0; i < nnets; i++) if (nets[i].len == sl && !memcmp(nets[i].name, ssid, sl)) { heard = true; if (nets[i].ccmp && !nets[i].pmf && (best < 0 || nets[i].dbm > nets[best].dbm)) best = i; }
    final = true; if (best < 0) { step = heard ? "this network does not offer WPA2 with AES" : "network not heard"; return false; } if (pl < 8 || pl > 63) { step = "a WPA2 password has 8 to 63 characters"; return false; }
    final = false; ap = nets[best]; memset(&ws, 0, sizeof ws); memset(busy, 0, sizeof busy); for (nspare = 0; nspare < SLOTS; nspare++) spare[nspare] = nspare; for (int i = 0; i < 8; i++) { batch[i].on = false; forget(&batch[i]); } todoh = todot = asked = tx_data = badrun = 0; asked_at = 0; grouping = false; eqh = eqt = 0; aid = 0; authorised = lost = false; reason = 0; memset(pn_all, 0, sizeof pn_all); rng_bytes(ws.sn, 32); wpa_pmk(pass, (const u8 *)ssid, sl, ws.pmk); joining = true;
    if (!txbuf && !(txbuf = page_alloc_dma32(order(SLOTS * RXLEN)))) { step = "memory"; return false; }
    step = "power limit"; if (!power() || !channels(ap.ch)) return false; step = "station entry"; if (!station(true, 0)) return false; step = "channel"; if (!hold_channel(true)) return false;
    u8 f[256]; step = "authentication"; u32 n = mgmt(f, 0xb0); memcpy(f + n, "\0\0\1\0\0\0", 6); if (!ask(f, n + 6, &auth_status)) return false;
    step = "association"; n = mgmt(f, 0); f[n++] = 0x31; f[n++] = 4; f[n++] = 10; f[n++] = 0; f[n++] = 0; f[n++] = sl; memcpy(f + n, ssid, sl); n += sl; if (ap.ch > 14) { memcpy(f + n, rates5, 10); n += 10; } else { memcpy(f + n, rates, 16); n += 16; }
    memcpy(f + n, rsn_ie, 22); n += 22; if (ap.ht) { memset(f + n, 0, 28); f[n] = 45; f[n + 1] = 26; f[n + 2] = 0x2d; f[n + 4] = 0x17; f[n + 5] = f[n + 6] = 255; n += 28; } if (ap.wmm) { memcpy(f + n, wmm, 9); n += 9; } if (!ask(f, n, &assoc_status)) return false;
    step = "network entry"; if (!connected()) return false; step = "password check"; for (u64 end = now_ns() + 8000 * MS; !authorised; sleep_ns(MS / 4)) { pump(); if (ws.problem) { step = ws.problem; final = true; return false; } if (lost || now_ns() > end) return false; }
    hold_channel(false); return true;
}
static void leave(void) { u8 f[26]; if (joining && aid && !lost) { u32 n = mgmt(f, 0xc0); f[n] = 3; f[n + 1] = 0; tx_frame(f, 26, true, 0, false); for (int i = 0; i < 20; i++) { pump(); sleep_ns(MS); } } authorised = joining = false; }
static void numbers(void) { kprintf("wifi: sent %u, unanswered %u, dropped %u, put back in order %u, never came %u, groups %s\n", tx_ok, tx_bad, dropped, regrouped, late, grouping ? "both ways" : batch[0].on ? "received only" : "none"); }
static void still_there(void) {                                      // after 5 quiet seconds an empty frame asks for an answer; ten unanswered ones in a row end the connection
    static u64 at; u64 t = now_ns(); if (t - heard < 5000 * MS || t < at) return; at = t + 500 * MS; if (badrun >= 10) { lost = true; reason = 0; return; } u8 f[24]; mgmt(f, 0x48); f[1] = 1; tx_frame(f, 24, true, 0, false);
}
static bool look(void);
static void stay(void) {                                             // carries the traffic until the connection ends
    if (!nif.send) { strlcpy(nif.name, "wlan0", 8); memcpy(nif.mac, mac, 6); nif.send = net_send; net_register(&nif); } net_link(&nif, true); u64 report = now_ns() + 5000 * MS; u32 seen = 0;
    while (!lost && !ws.problem && !ask_.change) { still_there(); if (ask_.scan) { ask_.scan = false; look(); } rang = false; wr(DMA + 0x200, rr(DMA + 0x200)); pump(); if (bells) wr(DMA + 0x204, 1 | 1 << 2 | 1 << 22); rest(bells ? 20 * MS : MS); if (in_vm && now_ns() > report) { report = now_ns() + 5000 * MS; if (tx_ok != seen) numbers(); seen = tx_ok; } } wr(DMA + 0x204, 0); net_link(&nif, false);      // the 20 ms are for overdue frames and lost interrupts numbers();
}
static bool look(void) {                                             // two rounds of listening, then the new list replaces the old one
    u64 t = now_ns(); if (!scan(1) || !scan(2)) { kprintf("wifi: stopped at: %s, after %lu ms, %d networks\n", step, (now_ns() - t) / MS, nnets); return false; }
    for (int i = 1; i < nnets; i++) for (int k = i; k > 0 && nets[k].dbm > nets[k - 1].dbm; k--) { struct bss x = nets[k]; nets[k] = nets[k - 1]; nets[k - 1] = x; }
    memcpy(shown, nets, sizeof nets); nshown = nnets; kprintf("wifi: heard %d networks in %lu ms\n", nnets, (now_ns() - t) / MS); return true;
}
static void nap(u64 ns) { u64 f = irq_save(); if (!ask_.change && !ask_.scan) wait_on(&idle, ns ? now_ns() + ns : 0); irq_restore(f); }
static bool use(void) {                                              // stays with the wanted network until told otherwise; tries again more and more slowly, at most once a minute. False: the chip failed
    for (int k = 0; ask_.want && !ask_.change; k++) {
        u64 t = now_ns(); state = JOINING; problem = ""; if (join(ask_.ssid, ask_.pass)) { kprintf("wifi: connected after %lu ms, channel %u, %d dBm\n", (now_ns() - t) / MS, ap.ch, ap.dbm); state = ONLINE; heard = now_ns(); k = 0; stay(); if (!ask_.change) kprintf("wifi: connection lost, reason %d %s\n", reason, ws.problem ? ws.problem : ""); problem = "connection lost"; }
        else { bool secret = !strcmp(step, "password check") && ws.have; problem = secret ? "wrong password" : step; kprintf("wifi: could not connect: %s (auth %d, assoc %d, reason %d; sent %u, unanswered %u, dropped %u, received %u)\n", problem, auth_status, assoc_status, reason, tx_ok, tx_bad, dropped, rx_mine); if (secret || (final && strcmp(step, "network not heard"))) ask_.want = false; }
        leave(); state = FAILED; if (!ask_.want || ask_.change) break; nap((1000 * MS) << (k < 6 ? k : 6)); if (ask_.change) break; if (!look()) return false; ask_.scan = false;
    }
    return true;
}
static bool wake(void) {                                             // starts the chip from the beginning: about 200 ms, and nothing left over from before
    u64 t = now_ns(); static bool told; if (start()) { step = "address"; if (!told) kprintf("wifi: firmware %s runs after %lu ms\n", version, (now_ns() - t) / MS); caps(!told); static const u8 none[6]; if (memcmp(mac, none, 6) && radio()) { u8 q[8] = { 0 }; u32 l = mcu(C_EXT, X_TEMP, 1, q, 8, true); if (!told && l >= HDR + 8) kprintf("wifi: chip temperature %u C\n", *(u32 *)(reply + HDR + 4)); told = true; return true; } }
    kprintf("wifi: stopped at: %s (status %x, dma %x, sent %u/%u, taken %u/%u)\n", step, rr(MISC), rr(GLO), cmd.at, cmd.n ? rr(cmd.reg + 12) : 0, load.at, load.n ? rr(load.reg + 12) : 0); return false;
}
static volatile bool resting = true; static void sleep_chip(void) { clr(GLO, 5); own(false); resting = true; }
static void run(void) {                                              // the chip rests unless a program wants something from it. A chip that fails three times in a row is left alone
    ask_.scan = true; for (int bad = 0; bad < 3;) {
        resting = false; bool ok = wake(); if (ok) { while (ok && (ask_.scan || ask_.want)) { ask_.change = false; if (ask_.scan) { ask_.scan = false; int was = state; state = SCANNING; ok = look(); state = was == FAILED ? FAILED : IDLE; } if (ok && ask_.want) ok = use(); if (ask_.change && !ask_.want) state = IDLE; } }
        sleep_chip(); if (ok) { bad = 0; ask_.change = false; while (!ask_.scan && !ask_.want) nap(0); } else { bad++; state = FAILED; problem = "the Wi-Fi chip stopped answering"; sleep_ns(1000 * MS); }
    }
}
static u32 report(char *o, u32 cap) {
    static const char *names[] = { "starting", "scanning", "idle", "connecting", "connected", "failed" }; u32 l = snprintf(o, cap, "state %s\n", names[state]); if (ask_.want || state == FAILED) l += snprintf(o + l, cap - l, "name %s\n", ask_.ssid); if (state == ONLINE) l += snprintf(o + l, cap - l, "signal %d\n", ap.dbm); if (*problem && state != ONLINE) l += snprintf(o + l, cap - l, "problem %s\n", problem);
    for (int i = 0; i < nshown && l + 80 < cap; i++) { struct bss *n = &shown[i]; if (n->len && n->name[0]) l += snprintf(o + l, cap - l, "net %d %u %s %d %s\n", n->dbm, n->ch, n->sec & 4 ? "WPA3" : n->sec & 2 ? "WPA2" : n->sec & 1 ? "WPA" : n->sec & 8 ? "WEP" : "open", n->ccmp && !n->pmf, n->name); } return l;
}
static bool order_(char *b) {                                        // "scan", "leave", or "join", the name and the password on three lines
    if (!strcmp(b, "scan") || !strcmp(b, "scan\n")) ask_.scan = true; else if (!strncmp(b, "leave", 5)) { ask_.want = false; ask_.change = true; memset(ask_.pass, 0, 64); }
    else { if (strncmp(b, "join\n", 5)) return false; char *n = b + 5, *p = strchr(n, '\n'); if (!p) return false; *p++ = 0; char *e = strchr(p, '\n'); if (e) *e = 0; if (!*n || strlen(n) > 32 || strlen(p) > 63) return false; strlcpy(ask_.ssid, n, 33); strlcpy(ask_.pass, p, 64); ask_.want = ask_.change = true; }
    rang = true; wake_all(&idle); wake_all(&bell); return true;
}
#ifndef WIFI_TEST
void wifi_stop(void) { ask_.want = ask_.scan = false; ask_.change = rang = true; wake_all(&idle); wake_all(&bell); for (int i = 0; i < 800 && !resting; i++) sleep_ns(MS); }      // says goodbye to the network and lets the chip rest
static bool config(char *ssid, char *pass) {                         // for tests: network name and password on two lines, from the program that runs the virtual machine
    if (!in_vm) return false; u8 b[64]; outw(0x510, 0); for (int i = 0; i < 4; i++) b[i] = inb(0x511); if (memcmp(b, "QEMU", 4)) return false; outw(0x510, 0x19); for (int i = 0; i < 4; i++) b[i] = inb(0x511);
    for (u32 n = be(b); n; n--) { for (int i = 0; i < 64; i++) b[i] = inb(0x511); if (memcmp(b + 8, "opt/congos/wifi", 16)) continue; u32 len = be(b); outw(0x510, b[4] << 8 | b[5]); char *o = ssid; u32 k = 0, max = 32; for (; len; len--) { char c = inb(0x511); if (c == '\n') { o[k] = 0; if (o == pass) return true; o = pass; k = 0; max = 63; } else if (k < max) o[k++] = c; } return false; }
    return false;
}
static s64 dev_read(struct file *f, void *b, u64 n, s64 *pos) { (void)f; char *t = page_alloc(1); if (!t) return -ENOMEM; u64 l = report(t, 8192), k = (u64)*pos < l ? MIN(n, l - *pos) : 0; memcpy(b, t + (k ? *pos : 0), k); *pos += k; page_free(t, 1); return k; }
static s64 dev_write(struct file *f, const void *b, u64 n, s64 *pos) { (void)f; (void)pos; char t[128]; if (n >= sizeof t) return -EINVAL; memcpy(t, b, n); t[n] = 0; bool ok = order_(t); memset(t, 0, sizeof t); return ok ? (s64)n : -EINVAL; }
static const struct fops dev_ops = { .read = dev_read, .write = dev_write };
static void worker(void *a) { (void)a; if (config(ask_.ssid, ask_.pass)) ask_.want = true; run(); thread_exit(); }
void wifi_init(void) {
    struct pci *p = 0; for (int i = 0; i < npci && !p; i++) if (pcis[i].vendor == 0x14c3 && (pcis[i].device == 0x7961 || pcis[i].device == 0x0608)) p = &pcis[i]; if (!p) return;
    u64 sz = 0, b = pci_bar(p, 0, &sz); if (!b || sz < 0x100000) { kprintf("wifi: unexpected register window\n"); return; } pci_enable(p); R = mmio_map(b, sz, false); struct thread *t = thread_new("wifi", worker, 0); if (t) { t->cls = 1; dev_add("wifi", &dev_ops, 0); bells = pci_irq(p, irq, 0, false); thread_ready(t); }
}
#endif
