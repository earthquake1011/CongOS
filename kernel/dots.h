// The yin and yang made of dots that turns while CongOS starts and stops. The kernel (swirl.c) and the desktop (user/lib/swirl.h) draw it with the same lines, so that nobody sees who does. Everything
// follows from the time T in ms, and whole numbers are enough: angles have 65536 for a full turn, lengths 4096 for the radius of the symbol, places on the screen 16 for a pixel.
#pragma once
struct dots { u32 *px; int stride, w, h; bool swap; };               // where to; swap: red and blue are the other way round
#define DOTS_BACK 0x0c0c11                                           // what lies behind them
#define DOTS_REACH 9800                                              // how far the arms go
static int dots_sin(int a) { bool neg = a & 32768; a &= 32767; if (a > 16384) a = 32768 - a; s64 z = a, q = z * z >> 14, s = z * (25733 - (q * (10538 - (q * 1191 >> 14)) >> 14)) >> 14; return neg ? -s : s; }      // times 16384
static u32 dots_mix(u32 i) { i *= 2654435761u; i ^= i >> 15; i *= 2246822519u; return i ^ i >> 13; }      // the same accident every time
static void dots_one(const struct dots *o, int x, int y, int r, u32 col, int a) {      // one soft dot is added to what is there. a: 0 to 256
    int x0 = (x - r) >> 4, x1 = (x + r) >> 4, y0 = (y - r) >> 4, y1 = (y + r) >> 4, r2 = r * r; if (a <= 0 || r < 4 || x0 < 0 || y0 < 0 || x1 >= o->w || y1 >= o->h) return; if (o->swap) col = (col & 0xff00) | col >> 16 | (col & 255) << 16;
    u32 inv = (256u << 14) / r2; for (int v = y0; v <= y1; v++) { u32 *p = o->px + (s64)v * o->stride; int dy = v * 16 + 8 - y; for (int h = x0; h <= x1; h++) { int dx = h * 16 + 8 - x, d = r2 - dx * dx - dy * dy; if (d <= 0) continue; u32 q = (u32)(((u64)d * inv) >> 14), k = (q * q >> 8) * a >> 8, b = p[h];
        u32 R = (b >> 16 & 255) + ((col >> 16) * k >> 8), G = (b >> 8 & 255) + ((col >> 8 & 255) * k >> 8), B = (b & 255) + ((col & 255) * k >> 8); p[h] = (R > 255 ? 255 : R) << 16 | (G > 255 ? 255 : G) << 8 | (B > 255 ? 255 : B); } } }
// R: the symbol's radius in pixels. loose: 0 everybody in their place, 4096 all blown away. a: brightness, 256 is all
static void dots_draw(const struct dots *o, int cx, int cy, int R, u32 T, int loose, int a) {
    enum { N = 3400, RIM = 300, ALL = (int)((s64)N * DOTS_REACH / 4096 * DOTS_REACH / 4096) }; int turn = (int)(T * 24), dot = R * 16 * 17 / 1000; if (dot < 18) dot = 18; int far = 0;      // far: distance of the seed before, it only grows
    for (u32 i = 0; i < ALL + RIM; i++) {
        u32 k = i - RIM, id = i < N + RIM ? i : k + T, z, col; int ang, rad = 0, r = dot, b = 0; if (i < N || i >= N + RIM) { u32 sq = (u32)((2 * (i < N ? i : k) + 1) * 16777216ull / (2 * N)); while ((u32)((far + 1) * (far + 1)) <= sq) far++; rad = far; }
        if (i >= N + RIM) {                                          // the same seeds go on outside and drift to the middle, none ever nearer to the next one. Two arms are where they shine
            if (rad < 4400) continue; ang = id * 1640531527u >> 16; int t = (ang + (rad - 4096) * 6 + 6000) & 65535, d = t & 32767, in = rad - 4400; d = 13000 - (d < 16384 ? 16384 - d : d - 16384); if (d <= 0) continue;
            b = d * d / 13000 * 290 / 13000; b = b * (DOTS_REACH - rad) / (DOTS_REACH - 4400); if (in < 300) b = b * in / 300; if (b < 5) continue; if (b > 250) b = 250; col = t & 32768 ? 0x86a0ff : 0xf2f4ff; r = r * 15 / 16; ang += turn; }
        z = dots_mix(id + 1); int glint = dots_sin((int)(T * 20 + (z & 65535))); if (i >= N + RIM) b += b * (glint >> 6) >> 10;
        if (i < N) {                                                 // the symbol: as a sunflower lays its seeds, so they are equally close everywhere
            ang = i * 1640531527u >> 16; int x = rad * dots_sin(ang + 16384) >> 14, y = rad * dots_sin(ang) >> 14, up = x * x + (y + 2048) * (y + 2048), dn = x * x + (y - 2048) * (y - 2048), eye = 436208, half = 2048 * 2048;
            bool li = up < eye ? false : dn < eye ? true : up < half ? true : dn < half ? false : x > 0; col = li ? 0xf6f7ff : 0x6478b4; b = li ? 236 + (glint * 20 >> 14) : 112 + (glint * 34 >> 14); if (!li) r = r * 7 / 8; rad += rad * dots_sin(rad * 6 - (int)T * 30) >> 21; ang += turn; }
        else if (i < N + RIM) { ang = (i - N) * 65536 / RIM + turn; rad = 4260; col = 0xc8d2f0; b = 150 + (glint * 40 >> 14); r = r * 3 / 4; }
        int l = 2 * loose - (int)(z >> 20); l = l < 0 ? 0 : l > 4096 ? 4096 : l; if (l) { int e = l * l >> 12; rad += e * (int)(8 + (z >> 8 & 15)) >> 2; ang += e * 5; b = b * (4096 - l) >> 12; r += r * e >> 12; }
        dots_one(o, cx * 16 + (int)((s64)rad * R * dots_sin(ang + 16384) >> 22), cy * 16 + (int)((s64)rad * R * dots_sin(ang) >> 22), r, col, b * a >> 8); } }
