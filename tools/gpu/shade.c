// Step 4: the shaders run. They draw a full screen of cards with round corners (cards.s) into the chip's memory; every point is compared with the same sums done here, and the picture is saved.
// Needs "psp go" first.   shade CODE:  dry run;  shade CODE go PICTURE.png
#include "ring.h"
#include "../../user/lib/gfx.h"
enum { CODE = 71 << 20, CODE2 = CODE + (512 << 10), PIC = 72 << 20, PW = 1920, PH = 1080 };
static void sh(u32 r, u32 v) { put(P3(0x76, 2)); put(r - 0x2c00); put(v); }
static void dispatch(u64 to) {
    put(P3(0x58, 6)); put(1 << 29 | 1 << 27 | 1 << 22 | 1 << 23 | 1 << 18); put(~0u); put(0xff); put(0); put(0); put(10);       // forget old copies of code and data
    u64 c = (mc + CODE2) >> 8; put(P3(0x76, 3)); put(0x2e0c - 0x2c00); put(c); put(c >> 32); sh(0x2e12, 7 | 3 << 6 | 0xc0 << 12 | 1 << 21); sh(0x2e13, 4 << 1 | 1 << 7 | 1 << 8); sh(0x2e14, 0); sh(0x2e15, 0); sh(0x2e16, ~0u); sh(0x2e17, ~0u); sh(0x2e19, ~0u); sh(0x2e1a, ~0u); sh(0x2e18, 0);
    put(P3(0x76, 4)); put(0x2e07 - 0x2c00); put(64); put(1); put(1); put(P3(0x76, 5)); put(0x2e40 - 0x2c00); put64(to); put(PW); put(PH);
    put(P3(0x15, 4)); put(PW / 64); put(PH); put(1); put(1 | 1 << 2 | 1 << 6); put(P3(0x46, 1)); put(7 | 4 << 8); }
static float fl(float v) { return (float)(int)v; } static float mx(float a, float b) { return a > b ? a : b; } static float mn(float a, float b) { return a < b ? a : b; }
static u32 point(int xi, int yi) { float x = xi + .5f, y = yi + .5f, u = x * .003125f, w = y * 0x1.6c16c2p-9f, n = fl(u), fy = w - fl(w), px = (u - n) * 320 - 160, py = fy * 360 - 180; px = (px < 0 ? -px : px) - 116; py = (py < 0 ? -py : py) - 126;
    float d = mn(mx(px, py), 0), a = mx(px, 0), b = mx(py, 0); float q = a * a + b * b; __asm__("vsqrtss %1, %1, %0" : "=x"(q) : "x"(q)); d += q; float c = mn(mx(24.5f - d, 0), 1), g = .07f + y * 0x1.845c8ap-14f, l = .13f + y * 0x1.4a1bfep-13f, R = .05f + (.2f + .13f * n - .05f) * c, G = g + (.35f + .5f * fy - g) * c, B = l + (.9f - .12f * n - l) * c; return 0xff000000 | (u32)(R * 255 + .5f) << 16 | (u32)(G * 255 + .5f) << 8 | (u32)(B * 255 + .5f); }
int main(int argc, char **v) {
    if (argc < 2) return 2; u64 n; u32 *code = (void *)read_file(v[1], &n); if (!code || n > 65536 || code[0] == 0) { printf("no code\n"); return 1; } go = argc > 2 && !strcmp(v[2], "go"); if (!chip_open()) return 1; gfx_reset(); faults(); if (!hubs_on()) return 1; cp_on();
    printf("shaders\n"); set("all units", GC1(0x2200), 0xe0000000); set("unaligned access", GC(0x30d), 3 << 3); set("apertures", GC(0x30a), 0); printf("  units switched off: %08x %08x\n", rd(GC(0x26f)), rd(GC(0x270))); if (!go) { printf("dry run: nothing was written\n"); return 0; }
    for (u32 i = 0; i < n / 4; i++) vm[CODE2 / 4 + i] = code[i]; for (u32 i = 0; i < PW * PH; i++) vm[PIC / 4 + i] = 0x11111111; settle();
    dispatch(mc + PIC); bool ok = cp_go("one picture by the shaders"); static u32 pic[PW * PH]; fresh(); for (u32 i = 0; i < PW * PH; i++) pic[i] = vm[PIC / 4 + i]; u32 same = 0, near = 0, far = 0, none = 0; u64 t = now_ns(); static u32 want[PW * PH]; for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) want[y * PW + x] = point(x, y); t = now_ns() - t;
    for (u32 i = 0; i < PW * PH; i++) { u32 a = pic[i], b = want[i]; if (a == b) { same++; continue; } int w = 0; for (int s = 0; s < 32; s += 8) { int d = (int)(a >> s & 255) - (int)(b >> s & 255); w = MAX(w, d < 0 ? -d : d); } if (a == 0x11111111) none++; else if (w < 2) near++; else far++; }
    printf("  points: %u the same, %u differ by 1 of 255, %u wrong, %u never drawn\n  the same picture by one thread of the processor: %lu us\n", same, near, far, none, t / 1000);
    if (ok) { for (int i = 0; i < 100; i++) dispatch(mc + PIC); ok = cp_go("100 pictures in one go"); }
    faults(); cp_off(); if (argc > 3) { surf p = surf_wrap(pic, PW, PH, PW); u64 l; u8 *q = png_make(&p, &l); int f = open(v[3], O_WRONLY | O_CREAT | O_TRUNC, 0644); write(f, q, l); close(f); } return !(ok && !far && !none); }
