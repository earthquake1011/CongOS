// Step 2: opens the command queue of the security processor (PSP 12) and has it check and load AMD's firmware into the engines of the graphics part. The engines stay halted.
//   psp           looks at everything and writes nothing to the chip
//   psp go        does it;  psp queue  only opens the queue and closes it again
// Follows psp_v12_0.c, amdgpu_psp.c and psp_gfx_if.h of Linux's amdgpu driver, Copyright Advanced Micro Devices, Inc., MIT licence (text in kernel/display.c).
#include "lab.h"
#define FW "/D/gpu-reference/firmware/renoir_"
enum { AT = 64 << 20, QUEUE = AT, CMD = AT + 0x1000, FENCE = AT + 0x2000, BUF = AT + 0x100000, BUFSZ = 1 << 20, TMR = 96 << 20, TMRSZ = 4 << 20 };      // places in the chip's memory, behind the picture on the screen
static volatile u32 *vm; static u64 mc, pa; static bool go; static u32 wptr, fence;
static void die(const char *t) { printf("STOP: %s\n", t); quit(); }
static void push(void) { __asm__ volatile("sfence"); (void)vm[CMD / 4 + 1000]; __asm__ volatile("mfence"); sleep_ms(1); }        // what was written through the window has to arrive in memory
static u32 see(u32 off) { wr(0xf20 + 0xd1, 1); __asm__ volatile("mfence"); return vm[off / 4]; }                               // not an old copy of it
static bool answer(void) { for (int i = 0; i < 400; i++) { u32 v = rd(MP0(0x80)); if (v & 0x80000000) { if (v & 0xffff) printf("the processor answers with error %x\n", v & 0xffff); return !(v & 0xffff); } sleep_ms(5); } printf("no answer after 2 s: %08x\n", rd(MP0(0x80))); return false; }
static void queue_open(void) { printf("opening the queue\n"); flush(); for (int i = 0; i < 0x3000 / 4; i++) vm[QUEUE / 4 + i] = 0; push(); wr(MP0(0x85), mc + QUEUE); wr(MP0(0x86), (mc + QUEUE) >> 32); wr(MP0(0x87), 0x1000); wr(MP0(0x80), 2 << 16); sleep_ms(20); if (!answer()) die("the queue did not open"); wptr = rd(MP0(0x83)); printf("queue open, write pointer %x\n", wptr); flush(); }
static void queue_close(void) { wr(MP0(0x80), 3 << 16); sleep_ms(20); printf("queue closed: %s\n", answer() ? "yes" : "NO"); }
static bool command(const char *what, u32 id, const u32 *arg, int n) {
    printf("%-28s ", what); flush(); u32 c = CMD / 4, f = (QUEUE + wptr % 0x400 * 4) / 4; for (int i = 0; i < 256; i++) vm[c + i] = 0; vm[c + 2] = id; for (int i = 0; i < n; i++) vm[c + 7 + i] = arg[i];
    fence++; for (int i = 0; i < 16; i++) vm[f + i] = 0; vm[f] = mc + CMD; vm[f + 1] = (mc + CMD) >> 32; vm[f + 3] = mc + FENCE; vm[f + 4] = (mc + FENCE) >> 32; vm[f + 5] = fence; push(); wptr = (wptr + 16) % 0x400; wr(MP0(0x83), wptr);
    int t = 0; while (see(FENCE) != fence && t < 3000) { sleep_ms(1); t++; } u32 st = see(CMD + 864); if (t == 3000) { printf("no answer after 3 s\n"); flush(); return false; }
    printf("%s, %d ms, status %x, now at %x%08x\n", st ? "REFUSED" : "accepted", t, st, see(CMD + 876), see(CMD + 872)); flush(); return !st; }
static struct part { const char *what; u8 *p; u32 n, type; } part[16]; static int np; static u32 crc(const u8 *p, u32 n) { u32 c = ~0u; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0); } return ~c; }
static void add(const char *w, u8 *p, u32 n, u32 type) { part[np++] = (struct part){w, p, n, type}; }
static u32 *file(const char *n, u8 **code, u32 *len) { char p[120]; snprintf(p, 120, FW "%s.bin", n); u64 l; u32 *h = (void *)read_file(p, &l); if (!h) { printf("%s is missing\n", p); quit(); } if (h[0] != l || h[6] + (u64)h[5] > l) { printf("%s: sizes do not fit\n", p); quit(); } *code = (u8 *)h + h[6]; *len = h[5]; u32 k = crc((u8 *)h + 32, l - 32); printf("%-5s format %u.%u, version %u, %6u bytes, checksum %s\n", n, h[2] & 0xffff, h[2] >> 16, h[4], h[5], !h[7] ? "not given" : k == h[7] ? "right" : "another (also in the list controller's file of a second source)"); return h; }
int main(int argc, char **v) {
    go = argc > 1; bool only = go && !strcmp(v[1], "queue"); if (go && !only && strcmp(v[1], "go")) { printf("usage: psp [queue|go]\n"); return 2; } if (!lab_open()) return 1;
    u64 from = (u64)(rd(MMHUB(0x82c)) & 0xffffff) << 24; mc = from; pa = (u64)rd(MMHUB(0x817)) << 24; u32 mb = rd(NBIO(0xc3)); printf("memory of the chip: %u MiB, seen at %lx, really at %lx\n", mb, mc, pa); if (mb < 128 || mb > 2048 || !mc || !pa || from != (u64)(rd(GC(0x980)) & 0xffffff) << 24) die("these numbers do not fit");
    if (!rd(MP0(0x91))) die("the security processor does not run"); if ((rd(MP0(0x80)) & 0x8000ffff) != 0x80000000) die("its mailbox is not idle"); if (!(rd(GC(0x1b6)) & 0x15000000) || rd(GC1(0x4c00)) & 1) die("the engines are not halted");
    u8 *c; u32 n, *h; h = file("sdma", &c, &n); add("copy engine", c, n, 9); h = file("ce", &c, &n); add("constant engine", c, n, 3); h = file("pfp", &c, &n); add("prefetch parser", c, n, 2); h = file("me", &c, &n); add("micro engine", c, n, 1); h = file("mec", &c, &n); u32 jo = h[9] * 4, jn = h[10] * 4; if (jo + (u64)jn > n) die("jump table outside the file"); add("compute engine", c, n - jn, 4); add("compute, jump table", c + jo, jn, 5);
    h = file("rlc", &c, &n); u32 maj = h[2] & 0xffff, min = h[2] >> 16; if (maj != 2 || min < 1) die("the list controller's file has another format"); printf("      lists: %u, %u and %u bytes\n", h[29], h[33], h[37]);
    if (h[30] + (u64)h[29] > h[0] || h[34] + (u64)h[33] > h[0] || h[38] + (u64)h[37] > h[0]) die("a list lies outside the file"); add("restore list, control", (u8 *)h + h[30], h[29], 22); add("restore list, general", (u8 *)h + h[34], h[33], 20); add("restore list, registers", (u8 *)h + h[38], h[37], 21); add("list controller", c, n, 8);
    for (int i = 0; i < np; i++) if (!part[i].n || part[i].n > BUFSZ) die("a part has a strange size");
    vm = mmap(0, 128 << 20, 3, 1, lab, 0); if ((s64)vm < 0 && (s64)vm > -4096) die("the memory window cannot be mapped"); u32 used = 0; for (u32 o = AT; o < TMR + TMRSZ; o += 4096) { u32 a = vm[o / 4]; if (a) used++; } printf("memory planned for this: %x to %x, %u of %u pages are not empty\n", AT, TMR + TMRSZ, used, (TMR + TMRSZ - AT) / 4096);
    u32 pic = 1920 * 1080 * 4; printf("the picture ends at %x\n", pic); if (!go) { printf("dry run: everything fits, nothing was written\n"); return 0; }
    queue_open(); if (only) { queue_close(); return 0; }
    bool ok = command("protected memory, 4 MiB", 5, (u32[]){mc + TMR, (mc + TMR) >> 32, TMRSZ, 2, pa + TMR, (pa + TMR) >> 32}, 6);
    for (int i = 0; i < np && ok; i++) { for (u32 k = 0; k < (part[i].n + 3) / 4; k++) { u32 w = 0; memcpy(&w, part[i].p + k * 4, MIN(4u, part[i].n - k * 4)); vm[BUF / 4 + k] = w; } push(); ok = command(part[i].what, 6, (u32[]){mc + BUF, (mc + BUF) >> 32, part[i].n, part[i].type}, 4); }
    printf(ok ? "all firmware is loaded\n" : "stopped at the first refusal\n"); queue_close(); return !ok; }
