// Runs kernel/wifi.c against a simulated MT7921, to find mistakes before a real chip sees them.
// The simulation follows the mt76 driver's description of the chip; it cannot prove that the real chip agrees.
//   gcc -O1 -g -fsanitize=address,undefined -o build/wifitest tools/wifitest.c && build/wifitest
#define _GNU_SOURCE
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
static void sleep_ns(u64 n) { now += n; }
static void udelay(u64 n) { now += n * 1000; }
static void breathe(void) { }
static void kprintf(const char *f, ...) { va_list a; va_start(a, f); size_t n = strlen(out); vsnprintf(out + n, sizeof out - n, f, a); va_end(a); }
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
static void *page_alloc_dma32(int o) { void *p = mmap(0, 4096ull << o, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0); return p == MAP_FAILED ? 0 : p; }
static struct node *path_lookup(struct node *b, const char *p, bool f) { (void)b; (void)f; char n[200]; snprintf(n, 200, "rootfs%s", p); FILE *h = fopen(n, "rb"); if (!h || fault == 1) { if (h) fclose(h); return 0; } struct node *k = calloc(1, sizeof *k); fseek(h, 0, 2); k->size = ftell(h); rewind(h); k->b = malloc(k->size); if (fread(k->b, 1, k->size, h) != k->size) abort(); fclose(h); if (fault == 2 && strstr(p, "RAM")) memset(k->b + k->size - 36 - 20, 0xff, 4); return k; }
static void node_put(struct node *n) { free(n->b); free(n); }
static s64 node_read(struct node *n, void *b, u64 len, u64 off) { if (off >= n->size) return 0; if (len > n->size - off) len = n->size - off; memcpy(b, n->b + off, len); return len; }
static u32 rr(u32); static void wr(u32, u32);
#include "../kernel/wifi.c"

static u32 base, done16, done17, evat[2], want, got, regions, patched, running, protected_, dl[16][2]; static u64 sum;
static void event(u8 id, u8 s, const void *body, u32 n, u32 at) {     // the chip answers on the early ring until its firmware runs, then on the other
    int k = running > 1; u32 q = DMA + (k ? 0x540 : 0x500); struct desc *d = (struct desc *)(u64)R[q / 4]; u32 i = evat[k], sz = R[q / 4 + 1]; if (!d || i == R[q / 4 + 2]) { CHECK(0, "no room for an answer"); return; }
    CHECK(!(d[i].ctrl >> 31) && d[i].ctrl >> 16 == RXLEN, "receive buffer %u not handed over", i); u8 *b = (u8 *)(u64)d[i].buf0; memset(b, 0, at); *(u32 *)b = 7u << 27 | (at + n); b[28] = id; b[29] = s; memcpy(b + at, body, n); d[i].ctrl = 1u << 31 | (at + n) << 16 | 1u << 30; evat[k] = (i + 1) % sz; if (running == 1) running = 2;
}
static u32 domain, ifs, dataat, rounds;
static void receive(const u8 *f, u32 n) {
    u32 q = DMA + 0x520; struct desc *d = (struct desc *)(u64)R[q / 4]; if (dataat == R[q / 4 + 2]) return; memcpy((void *)(u64)d[dataat].buf0, f, n); d[dataat].ctrl = 1u << 31 | n << 16; dataat = (dataat + 1) % R[q / 4 + 1];
}
static void beacon(const char *name, u8 last, u8 ch, u8 rcpi, const char *ies, u32 n) {
    u8 f[600] = { 0 }; u32 *w = (u32 *)f; w[1] = 1 << 13; w[3] = ch << 8; f[28] = rcpi; f[29] = rcpi - 6; u8 *h = f + 32; h[0] = 0x80; h[21] = last; h[34] = 16; u32 k = strlen(name); h[36] = 0; h[37] = k; memcpy(h + 38, name, k); memcpy(h + 38 + k, ies, n); n += 32 + 38 + k; w[0] = 2u << 27 | n; receive(f, n);
}
#define RSN(akm) "\x30\x14\1\0\0\x0f\xac\4\1\0\0\x0f\xac\4\1\0\0\x0f\xac" akm "\0\0"
static void beacons(void) {
    beacon("Quán cà phê", 1, 6, 120, RSN("\2") "\x3d\1\6", 25); beacon("Nhà 5G", 2, 36, 160, RSN("\x08") "\xbf\1\0\xff\1\x23", 28); beacon("", 3, 11, 90, "", 0); beacon("bad\x1b[2J", 4, 1, 100, "", 0); beacon("Quán cà phê", 1, 6, 130, RSN("\2"), 22); beacon("short", 5, 1, 100, "\x30\xff\1", 3);
    srand(1); for (int i = 0; i < 200000; i++) { u8 f[RXLEN]; u32 n = 25 + rand() % 300; for (u32 k = 0; k < n; k++) f[k] = rand(); *(u32 *)f = 2u << 27 | n; if (i & 1) { ((u32 *)f)[1] &= 0xf800; ((u32 *)f)[2] &= 0xc000; f[24 + (rand() % 60) * 2 % (n - 24)] = 0x80; } u8 *exact = malloc(n); memcpy(exact, f, n); int before = nnets; network(exact, n); free(exact); if (nnets > before) nnets = before; }   // garbage must never read outside the frame
}
static void unified(u8 *b, u32 len) {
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
    else if (id == 0x0f) { CHECK(len == 64 + 12 + 38 * 8 && b[72] == 13 && b[73] == 25, "channel list"); for (int i = 0; i < 38; i++) CHECK(b[64 + 12 + i * 8 + 4] == 2, "channel %d may transmit", i); domain = 1; }
    else if (id == 3) { CHECK(domain && ifs == 3 && len == 64 + 1186, "scan too early"); CHECK(b[66] == 0 && b[69] == 0, "scan would transmit"); if (fault == 10) return; u8 e[16] = { b[64], 0, 0, 0, 38 }; CHECK(b[64] == ++rounds, "scan number"); beacons(); event(0x0d, 0, e, 16, 36); }
    else CHECK(0, "unknown command %x/%x", id, b[41]);
}
static void drain(u32 q, u32 *at, bool fw) { struct desc *d = (struct desc *)(u64)R[q / 4]; while (*at != R[q / 4 + 2]) { u32 c = d[*at].ctrl, n = c >> 16 & 0x3fff; u8 *b = (u8 *)(u64)d[*at].buf0; CHECK((c >> 30) == 1 && n && n <= 4096, "descriptor %x", c); if (fw) { got += n; CHECK(got <= want, "more data than announced"); for (u32 i = 0; i < n; i++) sum = sum * 31 + b[i]; } else command(b, n); d[*at].ctrl |= 1u << 31; *at = (*at + 1) % R[q / 4 + 1]; } R[q / 4 + 3] = *at; }
static u32 unknown(u32 g) { CHECK(0, "chip address %x", g); return 0; }
static u32 at(u32 a) { CHECK(a < 0x100000 && !(a & 3), "register %x", a); return a / 4; }
static u32 rr(u32 a) { now += 500; if (fault == 7) return ~0u; if (a >= 0x40000 && a < 0x50000) { u32 g = base << 16 | (a & 0xffff); return g == 0x70010200 ? 0x7961 : g == 0x18000140 ? R[at(a)] | (R[at(a)] & 1) << 4 : unknown(g); } return R[at(a)]; }
static void wr(u32 a, u32 v) {
    now += 200; CHECK(!(a >= 0x40000 && a < 0x50000 && base << 16 != 0x18000000), "write to %x%04x", base, a & 0xffff); R[at(a)] = v; if (a == 0xfe24c) base = v & 0xffff; if (a == OWN) R[a / 4] = v == 1 ? 4 : 0; if (fault == 8) return;
    bool on = R[GLO / 4] & 1; if (a == DMA + 0x418) { CHECK(on || v == done17, "command before DMA is on"); if (on) drain(DMA + 0x410, &done17, false); } if (a == DMA + 0x408) { CHECK(on || v == done16, "firmware before DMA is on"); if (on) drain(DMA + 0x400, &done16, true); }
}
int main(int argc, char **argv) {
    static const char *name[] = { "normal start", "firmware files missing", "damaged length in firmware file", "firmware start unanswered", "patch lock refused", "firmware never ready", "answer with a wrong length", "chip vanished from the bus", "chip stops taking data", "receiver command unanswered", "scan never ends", "interface refused" };
    if (argc < 2) { int r = 0; for (int i = 0; i < 12; i++) { char c[300]; snprintf(c, 300, "%s %d", argv[0], i); fflush(stdout); r |= system(c); } puts(r ? "FAIL" : "PASS"); return !!r; }
    fault = atoi(argv[1]); bring_up(); printf("%s: %llu ms simulated\n", name[fault], (unsigned long long)now / 1000000); if (!fault || getenv("V")) printf("%s", out);
    if (!fault) { CHECK(regions == 5 && got == want && running == 2 && protected_, "regions %u", regions); CHECK(strstr(out, "02:11:22:33:44:55") && strstr(out, "temperature 47"), "answers"); CHECK(rounds == 2 && strstr(out, "round 2: 38 channels, 5 networks") && strstr(out, "heard 5 networks") && strstr(out, "-30 dBm  channel 36  Wi-Fi 6  WPA3  Nhà 5G") && strstr(out, "-45 dBm  channel 6  Wi-Fi 3  WPA2  Quán cà phê") && strstr(out, "(hidden)") && strstr(out, "bad?[2J") && !strchr(out, 27), "network list"); for (u32 i = 0; i < regions && i < 16; i++) printf("  part at %08x, mode %08x\n", dl[i][0], dl[i][1]); u32 n = seq; CHECK(!mcu(C_EXT, 1, 1, 0, 0, true) && !mcu(C_EXT, 0x21, 1, 0, 0, true) && seq == n, "calibration memory commands must be refused"); }
    else { if (fault == 6) CHECK(strstr(out, "stopped at: address") && !ifs, "went on without an address"); if (fault == 9 || fault == 10 || fault == 11) CHECK(strstr(out, "firmware ____") , "firmware"); CHECK(strstr(out, "stopped at") || strstr(out, "unknown chip"), "failure not reported: %s", out); CHECK(fault == 7 || !(R[GLO / 4] & 5), "DMA left on"); } CHECK(now < 20000000000ull, "took too long"); return bad != 0;
}
