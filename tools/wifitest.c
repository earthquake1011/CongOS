// Runs kernel/wifi.c against a simulated MT7921, to find mistakes before a real chip sees them.
// The simulation follows the mt76 driver's description of the chip; it cannot prove that the real chip agrees.
//   gcc -O1 -g -fsanitize=address,undefined -o build/wifitest tools/wifitest.c && build/wifitest
#define _GNU_SOURCE
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int64_t s64; typedef int8_t s8;
#define WIFI_TEST
#define V2P(p) ((u64)(p))
#define IS_ERR(p) (!(p))
struct node { u64 size; u8 *b; };
static u64 now; static char out[8192]; static int bad, fault; static u32 R[0x100000 / 4];
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("  WRONG: " __VA_ARGS__); puts(""); } } while (0)
static u64 now_ns(void) { return now; }
static void ap_tick(void); static void stop_wanting(void); static void sleep_ns(u64 n) { now += n; if (now > 400000000000ull) { printf("  WRONG: scenario %d never ends\n%s", fault, out); exit(1); } if (now > 120000000000ull) stop_wanting(); ap_tick(); }
static void udelay(u64 n) { now += n * 1000; }
static void breathe(void) { }
static void kprintf(const char *f, ...) { va_list a; va_start(a, f); size_t n = strlen(out); vsnprintf(out + n, sizeof out - n, f, a); va_end(a); }
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
static void *page_alloc_dma32(int o) { void *p = mmap(0, 4096ull << o, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0); return p == MAP_FAILED ? 0 : p; }
static struct node *path_lookup(struct node *b, const char *p, bool f) { (void)b; (void)f; char n[200]; snprintf(n, 200, "rootfs%s", p); FILE *h = fopen(n, "rb"); if (!h || fault == 1) { if (h) fclose(h); return 0; } struct node *k = calloc(1, sizeof *k); fseek(h, 0, 2); k->size = ftell(h); rewind(h); k->b = malloc(k->size); if (fread(k->b, 1, k->size, h) != k->size) abort(); fclose(h); if (fault == 2 && strstr(p, "RAM")) memset(k->b + k->size - 36 - 20, 0xff, 4); return k; }
static void node_put(struct node *n) { free(n->b); free(n); }
static s64 node_read(struct node *n, void *b, u64 len, u64 off) { if (off >= n->size) return 0; if (len > n->size - off) len = n->size - off; memcpy(b, n->b + off, len); return len; }
static u32 rr(u32); static void wr(u32, u32);
struct waitq { int x; }; struct pci; static jmp_buf finished; static u64 irq_save(void) { return 0; } static void irq_restore(u64 f) { (void)f; } static void wake_all(struct waitq *q) { (void)q; }
static bool wait_on(struct waitq *q, u64 until) { (void)q; if (!until) longjmp(finished, 1); sleep_ns(until > now ? until - now : 0); return true; }
struct netif { char name[8]; u8 mac[6]; void (*send)(struct netif *, const void *, u32); }; static bool link_up; static int delivered; static u8 order_seen[400]; static int norder;
static void net_register(struct netif *n) { (void)n; } static void net_link(struct netif *n, bool up); static void net_rx(struct netif *n, const u8 *f, u32 len) { (void)n; (void)len; if (!memcmp(f + 12, "\x08\0", 2)) { delivered++; if (norder < 400) order_seen[norder++] = f[14 + 39]; } }
static void rng_bytes(void *b, u64 n) { for (u64 i = 0; i < n; i++) ((u8 *)b)[i] = rand(); }
#include "../kernel/wifi.c"

static u32 base, done16, done17, evat[2], want, got, regions, patched, running, protected_, dl[16][2]; static u64 sum;
static void event(u8 id, u8 s, const void *body, u32 n, u32 at) {     // the chip answers on the early ring until its firmware runs, then on the other
    int k = running > 1; u32 q = DMA + (k ? 0x540 : 0x500); struct desc *d = (struct desc *)(u64)R[q / 4]; u32 i = evat[k], sz = R[q / 4 + 1]; if (!d || i == R[q / 4 + 2]) { CHECK(0, "no room for an answer"); return; }
    CHECK(!(d[i].ctrl >> 31) && d[i].ctrl >> 16 == RXLEN, "receive buffer %u not handed over", i); u8 *b = (u8 *)(u64)d[i].buf0; memset(b, 0, at); *(u32 *)b = 7u << 27 | (at + n); b[28] = id; b[29] = s; memcpy(b + at, body, n); d[i].ctrl = 1u << 31 | (at + n) << 16 | 1u << 30; evat[k] = (i + 1) % sz; if (running == 1) running = 2;
}
static u32 domain, ifs, dataat, rounds, tx0at, allowed, powered, held, bssok, keys, stations, joins, auths; static void send_data(void);
static void receive(const u8 *f, u32 n) {
    u32 q = DMA + 0x520; struct desc *d = (struct desc *)(u64)R[q / 4]; if (dataat == R[q / 4 + 2]) return; memcpy((void *)(u64)d[dataat].buf0, f, n); d[dataat].ctrl = 1u << 31 | n << 16; dataat = (dataat + 1) % R[q / 4 + 1];
}
static void beacon(const char *name, u8 last, u8 ch, u8 rcpi, const char *ies, u32 n) {
    u8 f[600] = { 0 }; u32 *w = (u32 *)f; w[1] = 1 << 13; w[3] = ch << 8; f[28] = rcpi; f[29] = rcpi - 6; u8 *h = f + 32; h[0] = 0x80; h[21] = last; if (last == 9) h[16] = 2; h[34] = 16; u32 k = strlen(name); h[36] = 0; h[37] = k; memcpy(h + 38, name, k); memcpy(h + 38 + k, ies, n); n += 32 + 38 + k; w[0] = 2u << 27 | n; receive(f, n);
}
#define RSN(akm) "\x30\x14\1\0\0\x0f\xac\4\1\0\0\x0f\xac\4\1\0\0\x0f\xac" akm "\0\0"
static void beacons(void) {
    beacon("Quán cà phê", 1, 6, 120, RSN("\2") "\x3d\1\6", 25); beacon("Nhà 5G", 2, 36, 160, RSN("\x08") "\xbf\1\0\xff\1\x23", 28); beacon("", 3, 11, 90, "", 0); beacon("bad\x1b[2J", 4, 1, 100, "", 0); beacon("Quán cà phê", 1, 6, 130, RSN("\2"), 22); beacon("Test", 9, 6, 150, RSN("\2") "\x2d\x1a\x2d\0\x17\xff\xff\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "\xdd\7\0\x50\xf2\2\0\1\0", 22 + 28 + 9); beacon("short", 5, 1, 100, "\x30\xff\1", 3);
    srand(1); for (int i = 0; i < 200000; i++) { u8 f[RXLEN]; u32 n = 25 + rand() % 300; for (u32 k = 0; k < n; k++) f[k] = rand(); *(u32 *)f = 2u << 27 | n; if (i & 1) { ((u32 *)f)[1] &= 0xf800; ((u32 *)f)[2] &= 0xc000; f[24 + (rand() % 60) * 2 % (n - 24)] = 0x80; } u8 *exact = malloc(n); memcpy(exact, f, n); int before = nnets; network(exact, n); free(exact); if (nnets > before) nnets = before; }   // garbage must never read outside the frame
}
static u8 tk[16], gk[16]; static int installs, grouped, asked_ba, answered_ba;
static void unsolicited(u8 id, const void *body, u32 n) { event(id, 0, body, n, 36); u32 q = DMA + (running > 1 ? 0x540 : 0x500); struct desc *d = (struct desc *)(u64)R[q / 4]; int k = running > 1; u32 i = (evat[k] + R[q / 4 + 1] - 1) % R[q / 4 + 1]; ((u8 *)(u64)d[i].buf0)[30] = 4; }
static void sta_check(u8 *m, u32 n) {                                // walks the nested lists the way the firmware does
    u32 at = 8, c = 0; for (; at + 4 <= n; c++) { u32 t = *(u16 *)(m + at), l = *(u16 *)(m + at + 2); CHECK(l >= 4 && at + l <= n, "list entry %u, length %u", t, l); if (l < 4 || at + l > n) return;
        if (t == 0) CHECK(l == 20 && !memcmp(m + at + 12, "\2\0\0\0\0\x09", 6), "basic entry"); if (t == 17) { CHECK(l == 44 && m[at + 8] == 5 && m[at + 11] == 16 && (m[1] == 1 ? m[5] == 0 : m[1] == 19 && m[5] == 14), "key entry"); keys |= m[1] == 1 ? 1 : 2; memcpy(m[1] == 1 ? tk : gk, m + at + 12, 16); installs++; return; }
        if (t == 13) { u32 k = 8, z = 0; for (; k + 4 <= l - 4; z++) { u32 w = *(u16 *)(m + at + 4 + k + 2); if (w < 4) break; k += w; } CHECK(k == l - 4 && z == *(u16 *)(m + at + 6), "table entry lists %u of %u", z, *(u16 *)(m + at + 6)); bool ba = l == 40 && m[at + 12] == 8; CHECK(m[at + 4] == m[1] && m[at + 5] == (ba ? 2 : 1), "table entry index"); if (ba) { u8 *q = m + at + 12; CHECK(q[2] == 28 && q[4] == 0 && (q[5] == 1 || (q[5] == 2 && !memcmp(q + 14, "\2\0\0\0\0\x09", 6) && q[22] == 1)), "grouping entry"); } } if (t == 6) { CHECK(l == 12 && m[at + 4] == 0 && (m[at + 5] == 1 || m[at + 5] == 2), "grouping list"); if (m[at + 7]) grouped |= m[at + 5]; } at += l; }
    CHECK(at == n && c == *(u16 *)(m + 2), "station lists %u of %u", c, *(u16 *)(m + 2)); stations++;
}
static void unified(u8 *b, u32 len) {
    if (running && b[34] == 3) { u32 r[2] = { 3, 0 }; sta_check(b + 48, len - 48); event(1, b[39], r, 8, 36); return; }
    if (running && b[34] == 0x27) { CHECK(allowed == 6, "channel not opened first"); if (b[48 + 4] == 0) { CHECK(len == 48 + 28 && b[48 + 10] == 6 && b[48 + 12] == 1, "channel request"); u8 g[24] = { 0 }; held = 1; if (fault != 14) unsolicited(0x27, g, 24); } else held = 0; return; }
    if (running && b[34] == 2 && ifs == 3) { u32 r[2] = { 2, 0 }; CHECK(b[52] == 0 ? len == 48 + 44 : b[52] == 2 && len == 48 + 20 && b[56] == 6, "network entry"); bssok++; event(1, b[39], r, 8, 36); return; }
    u32 id = *(u16 *)(b + 34), r[2] = { id, 0 }; CHECK(running && *(u16 *)(b + 32) == len - 32 && b[37] == 0xa0 && b[43] == 7, "unified command fields"); CHECK(len == 48 + (id == 1 ? 16 : 36), "unified length %u for %u", len, id); if (id == 1) CHECK(!memcmp(b + 48 + 10, "\x02\x11\x22\x33\x44\x55", 6), "interface address"); if (id == 2) CHECK(*(u32 *)(b + 48 + 12) == 0x10001 && b[48 + 30] == 19 && b[48 + 24] == 19, "interface fields"); if (fault == 11) r[1] = 1; ifs |= id; event(1, b[39], r, 8, 36);
}
static void command(u8 *b, u32 len) {
    u32 t = *(u32 *)b; CHECK((t & 0xffff) == len && t >> 25 == 0x20 && (t >> 23 & 3) == 2, "command header %x, length %u", t, len); CHECK(*(u32 *)(b + 4) == 0x80010000u, "second word"); if (*(u16 *)(b + 34) != 0x8000) { unified(b, len); return; } CHECK(*(u16 *)(b + 32) == len - 32 && b[37] == 0xa0, "command fields");
    u8 id = b[36], s = b[39], one; u32 *a = (u32 *)(b + 64), zero = 0; CHECK(s >= 1 && s <= 15, "sequence %u", s); if (fault == 3 && id == C_START) return;
    if (id == C_LOCK) { one = a[0] ? fault == 4 ? 0 : 2 : 3; event(1, s, &one, 1, 32); }
    else if (id == C_ADDR || id == C_PATCH_ADDR) { CHECK(want == got, "previous part incomplete: %u of %u", got, want); CHECK((id == C_PATCH_ADDR) == (a[0] == 0x900000), "kind of part"); CHECK(a[2] >> 31, "mode %x", a[2]); if (regions < 16) { dl[regions][0] = a[0]; dl[regions][1] = a[2]; } regions++; want = a[1]; got = 0; event(1, s, &zero, 4, 36); }
    else if (id == C_PATCH_DONE) { CHECK(want == got, "patch incomplete"); patched = 1; one = 0; event(1, s, &one, 1, 32); }
    else if (id == C_START) { CHECK(want == got && patched, "started too early"); CHECK(a[0] == 1 && a[1] == 0x915000, "start address %x", a[1]); running = 1; event(1, s, &zero, 4, 36); R[MISC / 4] = fault == 5 ? 1 : 3; }
    else if (id == C_CONFIG) { CHECK(running && !strcmp((char *)b + 72, "DowngradeTxStreamTemp 105 115") && len == 64 + 328, "thermal protection command"); protected_ = 1; }
    else if (id == C_CAPS) { u8 r[4 + 8 + 4 + 8 + 6] = { 2 }; r[4] = 5; r[8] = 4; r[16] = 7; r[20] = 6; memcpy(r + 24, "\x02\x11\x22\x33\x44\x55", 6); if (fault == 6) r[20] = 200; event(2, 0, &zero, 4, 36); event(1, s, r, sizeof r, 36); }
    else if (id == C_EXT && b[41] == X_TEMP) { CHECK(b[38] == 1 && b[43] == 1, "extended command fields"); u32 r[2] = { 0, 47 }; event(1, s, r, 8, 36); }
    else if (id == C_EXT && b[41] == 0x21) { CHECK(len == 68 && !memcmp(b + 64, "\0\1\0\0", 4), "calibration source"); event(1, s, &zero, 4, 36); }
    else if (id == C_EXT && (b[41] == 0x3e || b[41] == 0x46 || b[41] == 0x4e)) { CHECK(len == 64 + (b[41] == 0x3e ? 12 : b[41] == 0x46 ? 4 : 80), "length of %x: %u", b[41], len); if (!(fault == 9 && b[41] == 0x4e)) event(1, s, &zero, 4, 36); }
    else if (id == 0x0f) { CHECK(len == 64 + 12 + 38 * 8 && b[72] == 13 && b[73] == 25, "channel list"); int open = 0; for (int i = 0; i < 38; i++) if (b[64 + 12 + i * 8 + 4] != 2) { open++; allowed = b[64 + 12 + i * 8]; } CHECK(open == (ifs == 3), "%d channels may transmit", open); domain = 1; }
    else if (id == 3) { CHECK(domain && ifs == 3 && len == 64 + 1186, "scan too early"); CHECK(b[66] == 0 && b[69] == 0, "scan would transmit"); if (fault == 10) return; u8 e[16] = { b[64], 0, 0, 0, 38 }; CHECK(b[64] == rounds % 2 + 1, "scan number"); rounds++; beacons(); event(0x0d, 0, e, 16, 36); }
    else if (id == 0x5d) { u32 k = b[68]; CHECK(len == 64 + 44 + k * 162 && k <= 8, "power table"); for (u32 i = 0; i < k; i++) for (int j = 1; j < 162; j++) CHECK(b[64 + 44 + i * 162 + j] <= 40, "power above the limit"); powered += k; }
    else if (id == 0xc0) { CHECK(b[38] == 0, "register read"); event(5, s, &zero, 4, 36); }
    else if (id == 0x1d) CHECK(len == 64 + 44, "queue settings");
    else CHECK(0, "unknown command %x/%x", id, b[41]);
}
static void drain(u32 q, u32 *at, bool fw) { struct desc *d = (struct desc *)(u64)R[q / 4]; while (*at != R[q / 4 + 2]) { u32 c = d[*at].ctrl, n = c >> 16 & 0x3fff; u8 *b = (u8 *)(u64)d[*at].buf0; CHECK((c >> 30) == 1 && n && n <= 4096, "descriptor %x", c); if (fw) { got += n; CHECK(got <= want, "more data than announced"); for (u32 i = 0; i < n; i++) sum = sum * 31 + b[i]; } else command(b, n); d[*at].ctrl |= 1u << 31; *at = (*at + 1) % R[q / 4 + 1]; } R[q / 4 + 3] = *at; }
static u32 unknown(u32 g) { CHECK(0, "chip address %x", g); return 0; }
// The other side: an access point called "Test" with the password "mat khau 123".
static u8 pmk[32], anonce[32], sn[32], ptk[48], gtk[16]; static u64 replay_no; static int m4, m2, arrived, phase; static u64 pn_out;
static void wrap(const u8 *kek, u8 *d, u32 n, u8 *o) {               // the reverse of aes_unwrap, for the test only
    u8 r[176], a[8]; aes_key(kek, r); memset(a, 0xa6, 8); memcpy(o + 8, d, n); for (u32 j = 0; j < 6; j++) for (u32 i = 1; i <= n / 8; i++) { u8 b[16]; memcpy(b, a, 8); memcpy(b + 8, o + i * 8, 8); for (int k = 0; k < 16; k++) b[k] ^= r[k]; for (int q = 1; q <= 10; q++) { u8 t[16]; for (int k = 0; k < 16; k++) t[k] = sbox[b[(k + k % 4 * 4) % 16]]; for (int c = 0; c < 16; c += 4) for (int k = 0; k < 4; k++) b[c + k] = (q == 10 ? t[c + k] : gmul(t[c + k], 2) ^ gmul(t[c + (k + 1) % 4], 3) ^ t[c + (k + 2) % 4] ^ t[c + (k + 3) % 4]) ^ r[q * 16 + c + k]; } memcpy(a, b, 8); for (int x = 0; x < 8; x++) a[7 - x] ^= ((u64)(n / 8) * j + i) >> 8 * x; memcpy(o + i * 8, b + 8, 8); } memcpy(o, a, 8);
}
static void air(const u8 *f, u32 n) { u8 b[700] = { 0 }; *(u32 *)b = 2u << 27 | (24 + n); ((u32 *)b)[3] = 1 << 16 | 6 << 8; memcpy(b + 24, f, n); receive(b, 24 + n); }
static void mg(u8 kind, const char *body, u32 n) { u8 f[100] = { kind }; memcpy(f + 4, mac, 6); memcpy(f + 10, "\2\0\0\0\0\x09", 6); memcpy(f + 16, f + 10, 6); memcpy(f + 24, body, n); air(f, 24 + n); }
static int sn_out = -1;
static void eth(const u8 *body, u32 n, u16 type, bool secret, u64 pn, bool translated, bool group) {
    u8 b[800] = { 0 }; u32 *w = (u32 *)b, at = 24, p4 = 0; if (sn_out >= 0 && translated) { w[1] |= 1 << 14; b[24] = 0x88; *(u16 *)(b + 32) = sn_out << 4; p4 = at = 40; } w[3] = (group ? 2 : 1) << 16; if (secret) { w[1] |= 4 << 16 | 1 << 11 | (group ? 1 << 21 : 0); for (int i = 0; i < 6; i++) b[at + i] = pn >> 8 * i; at += 16; }
    if (translated) { w[2] |= 1 << 13; memcpy(b + at, group ? (u8 *)"\xff\xff\xff\xff\xff\xff" : mac, 6); memcpy(b + at + 6, "\2\0\0\0\0\x09", 6); b[at + 12] = type >> 8; b[at + 13] = type; at += 14; } else { (void)p4; b[at] = 8; b[at + 1] = 2; memcpy(b + at + 4, mac, 6); memcpy(b + at + 10, "\2\0\0\0\0\x09\2\0\0\0\0\x09", 12); memcpy(b + at + 24, "\xaa\xaa\3\0\0\0", 6); b[at + 30] = type >> 8; b[at + 31] = type; at += 32; }
    memcpy(b + at, body, n); w[0] = 2u << 27 | (at + n); receive(b, at + n);
}
static void eapol(u16 info, bool nonce, const u8 *data, u32 n, bool bad_mic) {
    u8 e[300] = { 2, 3 }, t[20]; e[2] = (95 + n) >> 8; e[3] = 95 + n; e[4] = 2; e[5] = info >> 8; e[6] = info; e[8] = 16; replay_no++; for (int i = 0; i < 8; i++) e[16 - i] = replay_no >> 8 * i; if (nonce) memcpy(e + 17, anonce, 32); e[98] = n; if (n) memcpy(e + 99, data, n); if (info & 0x100) { struct mac_key k = mac_key(ptk, 16); hmac_sha1(&k, e, 99 + n, t); memcpy(e + 81, t, 16); if (bad_mic) e[85] ^= 1; } eth(e, 99 + n, 0x888e, m4, ++pn_out, replay_no & 1, false);
}
static void message3(void) { u8 d[56] = { 0 }, o[64]; memcpy(d, RSN("\2"), 22); if (fault == 16) d[7] = 2; memcpy(d + 22, "\xdd\x16\0\x0f\xac\1\1\0", 8); memcpy(d + 30, gtk, 16); d[46] = 0xdd; wrap(ptk + 16, d, 48, o); eapol(0x13ca, true, o, 56, fault == 15); }
static void frame_from_driver(u8 *b) {
    u32 *t = (u32 *)b; u16 id = *(u16 *)(b + 32), n = *(u16 *)(b + 44) & 0xfff; u8 *f = (u8 *)(u64)*(u32 *)(b + 40); CHECK(id >> 15 && *(u16 *)(b + 44) >> 15 && (t[0] & 0xffff) == n + 32 && (t[1] & 0x3ff) == 1 && t[1] >> 31, "transmit descriptor"); CHECK(powered && powered % 62 == 0 && allowed == 6 && held + bssok, "sent before power limit and channel were set");
    if (fault != 17) { u8 note[16] = { 0 }; *(u32 *)note = 6u << 27 | 16; note[2] = 2; *(u32 *)(note + 8) = 1u << 31 | 1 << 14; *(u32 *)(note + 12) = (u32)(id & 0x7fff) << 16; receive(note, 16); }
    if (((t[1] >> 16) & 3) == 2) { CHECK(!memcmp(f + 4, "\2\0\0\0\0\x09", 6) && !memcmp(f + 10, mac, 6), "management addresses"); if (f[0] == 0xb0) { auths++; if (fault == 12 || phase == 9) return; mg(0xb0, fault == 13 ? "\0\0\2\0\x11\0" : "\0\0\2\0\0\0", 6); }
        else if (f[0] == 0) { CHECK(!memcmp(f + 28, "\0\4Test", 6), "network name"); u32 at = 28; bool rsn = false; while (at + 2 <= n) { if (f[at] == 48) rsn = !memcmp(f + at, rsn_ie, 22); at += 2 + f[at + 1]; } CHECK(at == n && rsn, "association request elements"); joins++; m2 = m4 = 0; mg(0x10, "\x31\4\0\0\1\xc0", 6); for (int i = 0; i < 32; i++) anonce[i] = rand(); for (int i = 0; i < 16; i++) gtk[i] = rand(); pn_out = 0; eapol(0x8a, true, 0, 0, false); }
        else if (f[0] == 0xd0) { CHECK(f[24] == 3 && n == 33, "agreement frame"); if (f[25] == 0) { asked_ba++; CHECK(t[5] == 1 << 14 && (f[27] | f[28] << 8) == (2 | 64 << 6), "agreement request"); u8 r[9] = { 3, 1, f[26], 0, 0, f[27], f[28], 0, 0 }; mg(0xd0, (char *)r, 9); } else { answered_ba++; CHECK(f[25] == 1 && f[26] == 77 && !f[27] && !(f[29] & 1), "agreement answer"); } }
        else if (f[0] == 0xc0) phase = 9; return; }
    CHECK((t[1] >> 15 & 1) && (t[2] & 0x3f) == 0x28 && !memcmp(f, "\2\0\0\0\0\x09", 6) && !memcmp(f + 6, mac, 6), "data descriptor"); bool prot = t[3] & 2;
    if (f[12] == 0x88 && f[13] == 0x8e) { u8 *e = f + 14, m[16], h[20]; u32 info = e[5] << 8 | e[6]; CHECK(n == 14 + 99 + e[98] && e[3] == 95 + e[98], "handshake length"); if (info == 0x10a) { memcpy(sn, e + 17, 32); wpa_ptk(pmk, (u8 *)"\2\0\0\0\0\x09", mac, anonce, sn, ptk); }
        memcpy(m, e + 81, 16); memset(e + 81, 0, 16); struct mac_key k = mac_key(ptk, 16); hmac_sha1(&k, e, n - 14, h); if (memcmp(m, h, 16)) { CHECK(fault == 18, "message check code"); return; }
        if (info == 0x10a) { m2++; CHECK(!prot, "message 2 encrypted"); message3(); if (fault == 19) { replay_no--; message3(); } if (fault == 20) message3(); } else if (info == 0x30a) { m4++; if (m4 == 1) { CHECK(!prot, "message 4 encrypted"); pn_out = 0; } } else if (info == 0x302) phase = 3; else CHECK(0, "handshake message %x", info); return; }
    CHECK(prot, "data sent without encryption"); arrived++;
}
static void net_link(struct netif *n, bool up) { link_up = up; if (up && fault <= 0) phase = 1; if (up) { u8 f[60] = { 0 }; memcpy(f, "\2\0\0\0\0\x09", 6); memcpy(f + 6, mac, 6); f[12] = 8; for (int i = 0; i < 100; i++) n->send(n, f, 60); } }
static void ap_tick(void) {                                          // after the connection: data, replays, forged frames, a new group key, then a goodbye
    static u64 since, when; if (!link_up || phase == 9) { since = now; return; } if (now - since > 5000000000ull) { phase = 9; mg(0xc0, "\3\0", 2); return; } u8 d[40] = { 0x45 };
    if (phase == 1 || (fault && phase == 0)) { CHECK(keys == 3 && !memcmp(tk, ptk + 32, 16) && !memcmp(gk, gtk, 16), "installed keys"); delivered = 0; eth(d, 40, 0x800, true, ++pn_out, true, false); eth(d, 40, 0x800, true, pn_out, true, false); eth(d, 40, 0x800, true, ++pn_out, false, false); eth(d, 40, 0x800, false, 0, true, false); eth(d, 40, 0x800, true, 1, true, true); eth(d, 40, 0x800, true, 1, true, true); phase = 2; }
    else if (phase == 2 && delivered) { CHECK(delivered == 3, "delivered %d frames instead of 3", delivered); u8 k[24] = { 0xdd, 0x16, 0, 0x0f, 0xac, 1, 2 }, o[32]; for (int i = 0; i < 16; i++) k[8 + i] = gtk[i] = rand(); wrap(ptk + 16, k, 24, o); eapol(0x1382, false, o, 32, false); phase = 4; }
    else if (phase == 3) { CHECK(!memcmp(gk, gtk, 16), "new group key"); mg(0xd0, "\3\0\x4d\x02\x10\0\0\xe0\xff", 9); phase = 5; }      // grouping from number 4094 on, so that it wraps
    else if (phase == 5 && answered_ba) { static const int seq[] = { 1, 0, 3, 2, 1, 4, 6, 5, 8, 9, 7, 12, 11 }; norder = 0; u64 base = pn_out; for (u32 i = 0; i < sizeof seq / 4; i++) { sn_out = (4094 + seq[i]) & 4095; d[39] = seq[i]; eth(d, 40, 0x800, true, base + 1 + seq[i], true, false); } pn_out += 20; phase = 6; when = now; }
    else if (phase == 6 && now - when > 300000000ull) { static const u8 want[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12 }; CHECK(norder == 12 && !memcmp(order_seen, want, 12), "order: %d frames, last %d", norder, norder ? order_seen[norder - 1] : -1);
        norder = 0; for (int i = 14; i < 214; i++) { int k = i / 2 % 7 == 0 ? i ^ 1 : i; if (k == 100 || k == 120 || k == 150) continue; sn_out = (4094 + k) & 4095; d[39] = k; eth(d, 40, 0x800, true, pn_out + k, true, false); } pn_out += 300; phase = 7; when = now; }
    else if (phase == 7 && now - when > 180000000ull) { bool up = true; for (int i = 1; i < norder; i++) if (order_seen[i] <= order_seen[i - 1]) up = false; CHECK(up && norder == 197, "long run: %d frames, %s", norder, up ? "in order" : "mixed up"); CHECK(grouped == 3 && asked_ba == 1, "agreements %d, asked %d", grouped, asked_ba); sn_out = -1; phase = 9; mg(0xc0, "\3\0", 2); }
}
static bool config(char *ssid, char *pass) { if (fault >= 9 && fault < 12) return false; strcpy(ssid, fault == 21 ? "Nowhere" : "Test"); strcpy(pass, fault == 18 ? "sai mat khau" : "mat khau 123"); wpa_pmk("mat khau 123", (u8 *)"Test", 4, pmk); return true; }
static void stop_wanting(void) { ask_.want = false; ask_.change = true; }
static u32 at(u32 a) { CHECK(a < 0x100000 && !(a & 3), "register %x", a); return a / 4; }
static u32 rr(u32 a) { now += 500; if (fault == 7) return ~0u; if (a >= 0x40000 && a < 0x50000) { u32 g = base << 16 | (a & 0xffff); return g == 0x70010200 ? 0x7961 : g == 0x18000140 ? R[at(a)] | (R[at(a)] & 1) << 4 : unknown(g); } return R[at(a)]; }
static void wr(u32 a, u32 v) {
    now += 200; CHECK(!(a >= 0x40000 && a < 0x50000 && base << 16 != 0x18000000), "write to %x%04x", base, a & 0xffff); if (a == 0x40140 && !(v & 1)) { evat[0] = evat[1] = done16 = done17 = tx0at = dataat = running = patched = domain = ifs = powered = want = got = regions = held = bssok = allowed = 0; R[MISC / 4] = 0; }      // a reset forgets everything
    R[at(a)] = v; if (a == 0xfe24c) base = v & 0xffff; if (a == OWN) R[a / 4] = v == 1 ? 4 : 0; if (fault == 8) return;
    bool on = R[GLO / 4] & 1; if (a == DMA + 0x418) { CHECK(on || v == done17, "command before DMA is on"); if (on) drain(DMA + 0x410, &done17, false); } if (a == DMA + 0x408) { CHECK(on || v == done16, "firmware before DMA is on"); if (on) drain(DMA + 0x400, &done16, true); } if (a == DMA + 0x308 && on) { struct desc *d = (struct desc *)(u64)R[(DMA + 0x300) / 4]; while (tx0at != v) { u32 i = tx0at; tx0at = (tx0at + 1) % 512; CHECK(d[i].ctrl == (64u << 16 | 1u << 30), "transmit ring"); d[i].ctrl |= 1u << 31; frame_from_driver((u8 *)(u64)d[i].buf0); } }
}
static char list[8192];
int main(int argc, char **argv) {
    static const char *name[] = { "normal start", "firmware files missing", "damaged length in firmware file", "firmware start unanswered", "patch lock refused", "firmware never ready", "answer with a wrong length", "chip vanished from the bus", "chip stops taking data", "receiver command unanswered", "scan never ends", "interface refused", "router does not answer", "router refuses", "channel never granted", "message 3 altered", "router announces other security", "chip never confirms frames", "wrong password", "message 3 replayed", "message 3 repeated", "network not there" };
    if (argc < 2) {                                                  // every scenario in its own process, four at a time
        char c[400]; snprintf(c, 400, "seq 0 21 | xargs -P 4 -I{} sh -c 'o=$(timeout 40 %s {} 2>&1); r=$?; printf \"%%s\\n\" \"$o\"; [ $r = 0 ] || { echo \"  scenario {} failed ($r)\"; exit 1; }'", argv[0]); int r = system(c); puts(r ? "FAIL" : "PASS"); return !!r; }
    fault = atoi(argv[1]); ask_.want = config(ask_.ssid, ask_.pass); if (!setjmp(finished)) run(); report(list, sizeof list); printf("%s: %llu ms simulated\n", name[fault], (unsigned long long)now / 1000000); if (!fault || getenv("V")) printf("%s", out);
    if (!fault) { CHECK(regions == 5 && got == want && running == 2 && protected_, "regions %u", regions); CHECK(strstr(out, "02:11:22:33:44:55") && strstr(out, "temperature 47"), "answers"); CHECK(rounds >= 2 && strstr(out, "round 2: 38 channels, 6 networks") && strstr(out, "heard 6 networks") && strstr(list, "net -30 36 WPA3 0 Nhà 5G\n") && strstr(list, "net -45 6 WPA2 1 Quán cà phê\n") && strstr(list, "bad?[2J") && !strchr(list, 27) && !strchr(out, 27), "network list: %s", list);
        char big[200]; memset(big, 'a', 199); memcpy(big, "join\n", 5); big[100] = '\n'; big[199] = 0; char j1[] = "join\nx", j2[] = "join\n\npw", j3[] = "steal", j4[] = "scan"; CHECK(!order_(big) && !order_(j1) && !order_(j2) && !order_(j3) && order_(j4), "requests from programs"); CHECK(strstr(out, "connected after") && arrived == 100 && m4 >= 1 && phase == 9, "connection: %d frames, phase %d", arrived, phase); for (u32 i = 0; i < regions && i < 16; i++) printf("  part at %08x, mode %08x\n", dl[i][0], dl[i][1]); u32 n = seq; CHECK(!mcu(C_EXT, 1, 1, 0, 0, true) && !mcu(C_EXT, 0x21, 1, 0, 0, true) && seq == n, "calibration memory commands must be refused"); }
    else if (fault >= 12) { const char *w[] = { "could not connect: authentication", "could not connect: authentication", "could not connect: channel", "wrong password", "fake router", "connected after", "wrong password", "connected after", "connected after", "network not heard" }; CHECK(strstr(out, w[fault - 12]), "expected: %s, got: %s", w[fault - 12], strstr(out, "Test") ? strstr(out, "Test") : out); if (strstr(w[fault - 12], "connected")) CHECK(installs <= 4 * (int)joins, "key installed again: %d", installs); else CHECK(!link_up && !(keys & 1), "connected anyway"); CHECK(auths <= 60, "%u attempts", auths); }
    else { if (fault == 6) CHECK(strstr(out, "stopped at: address") && !ifs, "went on without an address"); if (fault == 9 || fault == 10 || fault == 11) CHECK(strstr(out, "firmware ____") , "firmware"); CHECK(strstr(out, "stopped at") || strstr(out, "unknown chip"), "failure not reported: %s", out); CHECK(fault == 7 || !(R[GLO / 4] & 5), "DMA left on"); } CHECK(now < (fault == 0 || fault >= 12 ? 300000000000ull : 90000000000ull), "took too long"); return bad != 0;
}
