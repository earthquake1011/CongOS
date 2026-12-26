#include "gfx.h"
rect rect_and(rect a, rect b) { int x = MAX(a.x, b.x), y = MAX(a.y, b.y), r = MIN(a.x + a.w, b.x + b.w), t = MIN(a.y + a.h, b.y + b.h); return r > x && t > y ? (rect){x, y, r - x, t - y} : (rect){0, 0, 0, 0}; }
rect rect_or(rect a, rect b) { if (!a.w || !a.h) return b; if (!b.w || !b.h) return a; int x = MIN(a.x, b.x), y = MIN(a.y, b.y); return (rect){x, y, MAX(a.x + a.w, b.x + b.w) - x, MAX(a.y + a.h, b.y + b.h) - y}; }
surf surf_wrap(u32 *px, int w, int h, int st) { return (surf){px, w, h, st, {0, 0, w, h}}; }
surf surf_new(int w, int h) { return surf_wrap(malloc((u64)w * h * 4 + 64), w, h, w); }
surf surf_clip(surf s, rect r) { s.clip = rect_and(s.clip, r); return s; }
static inline u32 mix(u32 d, u32 c, u32 a) {                        // a in 0..256
    u32 rb = d & 0xff00ff, g = d & 0xff00; rb += ((c & 0xff00ff) - rb) * a >> 8; g += ((c & 0xff00) - g) * a >> 8; return 0xff000000 | (rb & 0xff00ff) | (g & 0xff00);
}
void fill(surf *s, rect r, u32 c) {
    r = rect_and(r, s->clip); u32 a = c >> 24;
    for (int y = r.y; y < r.y + r.h; y++) { u32 *p = s->px + (s64)y * s->stride + r.x; if (a == 255) for (int x = 0; x < r.w; x++) p[x] = c; else for (int x = 0; x < r.w; x++) p[x] = mix(p[x], c, a + (a >> 7)); }
}
static float fsqrt(float x) { __asm__("sqrtss %0,%0" : "+x"(x)); return x; }
static float corner(rect r, int rad, int x, int y) {                // coverage of a pixel in a rounded rectangle
    float cx = x + .5f, cy = y + .5f, dx = MAX(MAX(r.x + rad - cx, cx - (r.x + r.w - rad)), 0), dy = MAX(MAX(r.y + rad - cy, cy - (r.y + r.h - rad)), 0);
    return dx > 0 && dy > 0 ? CLAMP(rad + .5f - fsqrt(dx * dx + dy * dy), 0, 1) : 1;
}
void round_rect(surf *s, rect r, int rad, u32 c) {
    rad = MIN(rad, MIN(r.w, r.h) / 2); if (rad <= 0) { fill(s, r, c); return; }
    fill(s, (rect){r.x, r.y + rad, r.w, r.h - 2 * rad}, c); fill(s, (rect){r.x + rad, r.y, r.w - 2 * rad, rad}, c); fill(s, (rect){r.x + rad, r.y + r.h - rad, r.w - 2 * rad, rad}, c);
    for (int k = 0; k < 4; k++) {
        rect q = rect_and((rect){k & 1 ? r.x + r.w - rad : r.x, k & 2 ? r.y + r.h - rad : r.y, rad, rad}, s->clip);
        for (int y = q.y; y < q.y + q.h; y++) for (int x = q.x; x < q.x + q.w; x++) { u32 *p = s->px + (s64)y * s->stride + x; *p = mix(*p, c, corner(r, rad, x, y) * ((c >> 24) + (c >> 31))); }
    }
}
void round_frame(surf *s, rect r, int rad, u32 c) {
    fill(s, (rect){r.x + rad, r.y, r.w - 2 * rad, 1}, c); fill(s, (rect){r.x + rad, r.y + r.h - 1, r.w - 2 * rad, 1}, c); fill(s, (rect){r.x, r.y + rad, 1, r.h - 2 * rad}, c); fill(s, (rect){r.x + r.w - 1, r.y + rad, 1, r.h - 2 * rad}, c);
    if (!rad) return;
    for (int k = 0; k < 4; k++) {
        rect q = rect_and((rect){k & 1 ? r.x + r.w - rad : r.x, k & 2 ? r.y + r.h - rad : r.y, rad, rad}, s->clip);
        for (int y = q.y; y < q.y + q.h; y++) for (int x = q.x; x < q.x + q.w; x++) { rect in = {r.x + 1, r.y + 1, r.w - 2, r.h - 2}; float o = corner(r, rad, x, y), i = rect_has(in, x, y) ? corner(in, rad - 1, x, y) : 0; u32 *p = s->px + (s64)y * s->stride + x; *p = mix(*p, c, MAX(o - i, 0) * ((c >> 24) + (c >> 31))); }
    }
}
void blit(surf *d, int x, int y, const surf *s, rect f) {
    rect r = rect_and(rect_and((rect){x, y, f.w, f.h}, (rect){x - f.x, y - f.y, s->w, s->h}), d->clip);
    for (int j = 0; j < r.h; j++) memcpy(d->px + (s64)(r.y + j) * d->stride + r.x, s->px + (s64)(r.y + j - y + f.y) * s->stride + r.x - x + f.x, r.w * 4);
}
void blit_alpha(surf *d, int x, int y, const surf *s, rect f) {     // straight (not premultiplied) alpha
    rect r = rect_and(rect_and((rect){x, y, f.w, f.h}, (rect){x - f.x, y - f.y, s->w, s->h}), d->clip);
    for (int j = 0; j < r.h; j++) { u32 *o = d->px + (s64)(r.y + j) * d->stride + r.x; const u32 *i = s->px + (s64)(r.y + j - y + f.y) * s->stride + r.x - x + f.x; for (int k = 0; k < r.w; k++) { u32 a = i[k] >> 24; o[k] = mix(o[k], i[k], a + (a >> 7)); } }
}
void shadow(surf *s, rect r, int n, int alpha) {                    // soft falloff from a table; the middle is left alone because the window covers it
    static u8 t[33][33]; static int tn; if (n > 32) n = 32; if (tn != n) { tn = n; for (int y = 0; y <= n; y++) for (int x = 0; x <= n; x++) { float d = 1 - fsqrt(x * x + y * y) / n; t[y][x] = d > 0 ? d * d * d * 255 : 0; } }
    rect o = rect_and((rect){r.x - n, r.y - n, r.w + 2 * n, r.h + 2 * n}, s->clip);
    for (int y = o.y; y < o.y + o.h; y++) {
        u32 *p = s->px + (s64)y * s->stride; int dy = MAX(MAX(r.y - y, y - (r.y + r.h - 1)), 0), ey = MIN(y - r.y, r.y + r.h - 1 - y), in = ey >= 12 ? 0 : 12;   // corners are covered too: the box on top is rounded
        for (int x = o.x; x < o.x + o.w; x++) {
            if (!dy && x >= r.x + in && x < r.x + r.w - in) { x = r.x + r.w - in - 1; continue; }
            int a = t[dy][MAX(MAX(r.x - x, x - (r.x + r.w - 1)), 0)] * alpha >> 8; if (a) { u32 q = p[x]; int k = 256 - a; p[x] = 0xff000000 | ((q & 0xff00ff) * k >> 8 & 0xff00ff) | ((q & 0xff00) * k >> 8 & 0xff00); }
        }
    }
}
void surf_blur(surf *d, const surf *s, int rad) {                   // three box passes, close to a gaussian; the cost does not depend on the radius
    int W = s->w, H = s->h; u32 *a = d->px, *tmp = malloc((u64)W * H * 4); for (int y = 0; y < H; y++) memcpy(a + (s64)y * W, s->px + (s64)y * s->stride, W * 4);
    for (int pass = 0; pass < 6; pass++) {
        u32 *i = pass & 1 ? tmp : a, *o = pass & 1 ? a : tmp; int n = W, m = H, k = 2 * rad + 1; if (pass & 1) { n = H; m = W; }   // each pass blurs rows and transposes
        for (int y = 0; y < m; y++) { u32 *l = i + (s64)y * n; int r = 0, g = 0, b = 0; for (int x = -rad; x <= rad; x++) { u32 q = l[CLAMP(x, 0, n - 1)]; r += q >> 16 & 255; g += q >> 8 & 255; b += q & 255; }
            for (int x = 0; x < n; x++) { o[(s64)x * m + y] = 0xff000000 | r / k << 16 | g / k << 8 | b / k; u32 q = l[MIN(x + rad + 1, n - 1)], z = l[MAX(x - rad, 0)]; r += (int)(q >> 16 & 255) - (int)(z >> 16 & 255); g += (int)(q >> 8 & 255) - (int)(z >> 8 & 255); b += (int)(q & 255) - (int)(z & 255); } }
    }
    free(tmp);
}
// A smooth ring around a rounded box: gap pixels away, w wide, and a glow that fades out over the next pixels.
void halo(surf *s, rect r, int rad, float gap, float w, int glow, u32 c) {
    int m = (int)(gap + w) + glow + 2; rect o = rect_and((rect){r.x - m, r.y - m, r.w + 2 * m, r.h + 2 * m}, s->clip); float hw = r.w / 2.f, hh = r.h / 2.f, cx = r.x + hw, cy = r.y + hh; int A = (c >> 24) + (c >> 31);
    for (int y = o.y; y < o.y + o.h; y++) { float qy = MAX(y + .5f - cy, cy - y - .5f) - hh + rad; u32 *p = s->px + (s64)y * s->stride; bool mid = y >= r.y + rad && y < r.y + r.h - rad;
        for (int x = o.x; x < o.x + o.w; x++) { if (mid && x >= r.x && x < r.x + r.w) { x = r.x + r.w - 1; continue; } float qx = MAX(x + .5f - cx, cx - x - .5f) - hw + rad, u = MAX(qx, 0), v = MAX(qy, 0), d = (u > 0 && v > 0 ? fsqrt(u * u + v * v) : MAX(MAX(qx, qy), 0)) - rad - gap, a = CLAMP(MIN(d, w - d) + .5f, 0, 1); if (d > w - .5f) { float g = 1 - (d - w) / MAX(glow, 1); if (g > 0) a = MAX(a, g * g * .42f); } if (a > 0) p[x] = mix(p[x], c, (u32)(a * A)); } }
}
void round_corners(surf *s, rect r, int rad, u32 *save, bool restore) {      // call with restore = false before drawing a box and true afterwards: its corners become see-through
    for (int k = 0; k < 4; k++) for (int y = 0; y < rad; y++) for (int x = 0; x < rad; x++) {
        int px = k & 1 ? r.x + r.w - rad + x : r.x + x, py = k & 2 ? r.y + r.h - rad + y : r.y + y; if (!rect_has(s->clip, px, py)) continue;
        u32 *p = s->px + (s64)py * s->stride + px, *q = save + (k * rad + y) * rad + x; if (!restore) *q = *p; else *p = mix(*q, *p, corner(r, rad, px, py) * 256); }
}
void line(surf *s, float x0, float y0, float x1, float y1, float w, u32 c) {
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy, h = w / 2; int m = (int)w + 2;
    rect r = rect_and((rect){(int)MIN(x0, x1) - m, (int)MIN(y0, y1) - m, (int)MAX(x0, x1) - (int)MIN(x0, x1) + 2 * m, (int)MAX(y0, y1) - (int)MIN(y0, y1) + 2 * m}, s->clip);
    for (int y = r.y; y < r.y + r.h; y++) for (int x = r.x; x < r.x + r.w; x++) {
        float px = x + .5f - x0, py = y + .5f - y0, t = l2 > 0 ? CLAMP((px * dx + py * dy) / l2, 0, 1) : 0, ex = px - t * dx, ey = py - t * dy, a = CLAMP(h + .5f - fsqrt(ex * ex + ey * ey), 0, 1);
        if (a > 0) { u32 *p = s->px + (s64)y * s->stride + x; *p = mix(*p, c, a * ((c >> 24) + (c >> 31))); }
    }
}
void surf_scale(surf *d, const surf *s) {
    float k = MIN((float)s->w / d->w, (float)s->h / d->h), ox = (s->w - d->w * k) / 2, oy = (s->h - d->h * k) / 2; int n = k > 1.5f ? (int)(k + .5f) : 1;
    for (int y = 0; y < d->h; y++) for (int x = 0; x < d->w; x++) {
        u32 r = 0, g = 0, b = 0, c = 0;
        if (n > 1) { int sx = ox + x * k, sy = oy + y * k; for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) { u32 p = s->px[(s64)MIN(sy + j, s->h - 1) * s->stride + MIN(sx + i, s->w - 1)]; r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; c++; } d->px[(s64)y * d->stride + x] = 0xff000000 | r / c << 16 | g / c << 8 | b / c; continue; }
        float fx = MAX(ox + (x + .5f) * k - .5f, 0), fy = MAX(oy + (y + .5f) * k - .5f, 0); int sx = fx, sy = fy, ax = (fx - sx) * 256, ay = (fy - sy) * 256, x2 = MIN(sx + 1, s->w - 1), y2 = MIN(sy + 1, s->h - 1);
        d->px[(s64)y * d->stride + x] = mix(mix(s->px[(s64)sy * s->stride + sx], s->px[(s64)sy * s->stride + x2], ax), mix(s->px[(s64)y2 * s->stride + sx], s->px[(s64)y2 * s->stride + x2], ax), ay);
    }
}

// TrueType: outlines from glyf, rasterised by signed-area accumulation; glyph bitmaps are cached.
struct glyph { u32 code; int size, w, h, ox, oy, adv; u8 *a; };
struct font { u8 *d, *glyf, *loca, *hmtx, *cmap; int upm, asc, desc, nhm, longloc, ng; struct glyph *cache; int ncache, cap; };
font *f_sans, *f_bold, *f_mono; static font *f_sym;
static u16 rd16(const u8 *p) { return p[0] << 8 | p[1]; } static s16 rs16(const u8 *p) { return rd16(p); } static u32 rd32(const u8 *p) { return (u32)rd16(p) << 16 | rd16(p + 2); }
font *font_open(const char *path) {
    font *f = calloc(1, sizeof *f); if (!(f->d = (u8 *)read_file(path, 0))) { free(f); return 0; }
    u8 *cm = 0, *hd = 0, *hh = 0, *mx = 0;
    for (int i = 0; i < rd16(f->d + 4); i++) { u8 *t = f->d + 12 + i * 16, *p = f->d + rd32(t + 8); if (!memcmp(t, "glyf", 4)) f->glyf = p; if (!memcmp(t, "loca", 4)) f->loca = p; if (!memcmp(t, "hmtx", 4)) f->hmtx = p; if (!memcmp(t, "cmap", 4)) cm = p; if (!memcmp(t, "head", 4)) hd = p; if (!memcmp(t, "hhea", 4)) hh = p; if (!memcmp(t, "maxp", 4)) mx = p; }
    if (!f->glyf || !cm || !hd || !hh || !mx) { free(f->d); free(f); return 0; }
    for (int i = 0; i < rd16(cm + 2); i++) { u8 *s = cm + rd32(cm + 4 + i * 8 + 4); if (rd16(s) == 4) f->cmap = s; }
    f->upm = rd16(hd + 18); f->longloc = rd16(hd + 50); f->asc = rs16(hh + 4); f->desc = -rs16(hh + 6); f->nhm = rd16(hh + 34); f->ng = rd16(mx + 4);
    f->cap = 1024; f->cache = calloc(f->cap, sizeof *f->cache); return f;
}
void fonts_init(void) { f_sans = font_open("/usr/fonts/sans.ttf"); f_bold = font_open("/usr/fonts/bold.ttf"); f_mono = font_open("/usr/fonts/mono.ttf"); f_sym = font_open("/usr/fonts/sym.ttf"); if (!f_bold) f_bold = f_sans; if (!f_sans || !f_mono) { dprintf(2, "cannot load fonts\n"); exit(1); } }
static int gid(font *f, u32 c) {
    u8 *m = f->cmap; if (!m || c > 0xffff) return 0;
    int n = rd16(m + 6) / 2; u8 *end = m + 14, *st = end + n * 2 + 2, *dl = st + n * 2, *ro = dl + n * 2;
    int lo = 0, hi = n - 1; while (lo < hi) { int k = (lo + hi) / 2; if (rd16(end + k * 2) < c) lo = k + 1; else hi = k; }
    u32 s = rd16(st + lo * 2); if (c < s || c > rd16(end + lo * 2)) return 0;
    u32 r = rd16(ro + lo * 2); if (!r) return (c + rd16(dl + lo * 2)) & 0xffff;
    int g = rd16(ro + lo * 2 + r + (c - s) * 2); return g ? (g + rd16(dl + lo * 2)) & 0xffff : 0;
}
struct ras { float *a; int w, h; float x, y; };
static void edge(struct ras *r, float x1, float y1) {
    float x0 = r->x, y0 = r->y; r->x = x1; r->y = y1; if (y0 == y1) return;
    float dir = 1; if (y0 > y1) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dir = -1; }
    float dxdy = (x1 - x0) / (y1 - y0), x = x0; if (y0 < 0) { x -= y0 * dxdy; y0 = 0; }
    for (int y = y0; y < r->h && y < y1; y++) {
        float *l = r->a + y * r->w, dy = MIN(y + 1, y1) - MAX(y, y0); if (dy <= 0) continue;
        float xn = x + dxdy * dy, d = dy * dir, a = MIN(x, xn), b = MAX(x, xn); a = MAX(a, 0); b = CLAMP(b, a, r->w - 1.001f); a = MIN(a, b);
        int ai = a, bi = (int)b + (b > (int)b); 
        if (bi <= ai + 1) { float m = (a + b) * .5f - ai; l[ai] += d - d * m; l[ai + 1] += d * m; }
        else { float s = 1 / (b - a), xf = a - ai, a0 = .5f * s * (1 - xf) * (1 - xf), xe = b - bi + 1, am = .5f * s * xe * xe; l[ai] += d * a0;
            if (bi == ai + 2) l[ai + 1] += d * (1 - a0 - am); else { float a1 = s * (1.5f - xf); l[ai + 1] += d * (a1 - a0); for (int i = ai + 2; i < bi - 1; i++) l[i] += d * s; float a2 = a1 + (bi - ai - 3) * s; l[bi - 1] += d * (1 - a2 - am); }
            l[bi] += d * am; }
        x = xn;
    }
}
static void quad(struct ras *r, float cx, float cy, float x, float y) { float x0 = r->x, y0 = r->y, dd = MAX(x0 - 2 * cx + x, -(x0 - 2 * cx + x)) + MAX(y0 - 2 * cy + y, -(y0 - 2 * cy + y)); int n = 1 + (int)fsqrt(dd * 2); n = MIN(n, 16); for (int i = 1; i <= n; i++) { float t = (float)i / n, u = 1 - t; edge(r, u * u * x0 + 2 * u * t * cx + t * t * x, u * u * y0 + 2 * u * t * cy + t * t * y); } }
static u8 *gdata(font *f, int g) { if (g >= f->ng) return 0; u32 a = f->longloc ? rd32(f->loca + g * 4) : rd16(f->loca + g * 2) * 2, b = f->longloc ? rd32(f->loca + g * 4 + 4) : rd16(f->loca + g * 2 + 2) * 2; return b > a ? f->glyf + a : 0; }
static void outline(font *f, int g, struct ras *r, const float *m, int depth) { // m: a b c d e f, maps font units to pixels
    u8 *p = gdata(f, g); if (!p || depth > 5) return;
    int nc = rs16(p); u8 *q = p + 10;
    if (nc < 0) {
        for (u32 fl = 32; fl & 32;) {
            fl = rd16(q); int sub = rd16(q + 2); q += 4; float dx, dy, t[4] = {1, 0, 0, 1};
            if (fl & 1) { dx = rs16(q); dy = rs16(q + 2); q += 4; } else { dx = (s8)q[0]; dy = (s8)q[1]; q += 2; } if (!(fl & 2)) dx = dy = 0;
#define F2(o) (rs16(q + o) / 16384.f)
            if (fl & 8) { t[0] = t[3] = F2(0); q += 2; } else if (fl & 64) { t[0] = F2(0); t[3] = F2(2); q += 4; } else if (fl & 128) { t[0] = F2(0); t[1] = F2(2); t[2] = F2(4); t[3] = F2(6); q += 8; }
            float n[6] = {m[0] * t[0] + m[2] * t[1], m[1] * t[0] + m[3] * t[1], m[0] * t[2] + m[2] * t[3], m[1] * t[2] + m[3] * t[3], m[0] * dx + m[2] * dy + m[4], m[1] * dx + m[3] * dy + m[5]}; outline(f, sub, r, n, depth + 1);
        }
        return;
    }
    int np = nc ? rd16(q + nc * 2 - 2) + 1 : 0; u8 *ends = q; q += nc * 2; q += 2 + rd16(q); if (np > 2000 || !np) return;
    u8 fl[2000]; float xs[2000], ys[2000];
    for (int i = 0; i < np;) { u8 c = *q++; fl[i++] = c; if (c & 8) for (int k = *q++; k-- && i < np;) fl[i++] = c; }
    int v = 0; for (int i = 0; i < np; i++) { if (fl[i] & 2) { int d = *q++; v += fl[i] & 16 ? d : -d; } else if (!(fl[i] & 16)) { v += rs16(q); q += 2; } xs[i] = v; }
    v = 0; for (int i = 0; i < np; i++) { if (fl[i] & 4) { int d = *q++; v += fl[i] & 32 ? d : -d; } else if (!(fl[i] & 32)) { v += rs16(q); q += 2; } ys[i] = v; }
    for (int i = 0; i < np; i++) { float x = xs[i], y = ys[i]; xs[i] = m[0] * x + m[2] * y + m[4]; ys[i] = m[1] * x + m[3] * y + m[5]; }
    for (int c = 0, s = 0; c < nc; c++) {
        int e = rd16(ends + c * 2), n = e - s + 1; if (n < 2) { s = e + 1; continue; }
        float sx, sy; int from = 0;
        if (fl[s] & 1) { sx = xs[s]; sy = ys[s]; from = 1; } else if (fl[e] & 1) { sx = xs[e]; sy = ys[e]; } else { sx = (xs[s] + xs[e]) / 2; sy = (ys[s] + ys[e]) / 2; }
        r->x = sx; r->y = sy; bool have = false; float cx = 0, cy = 0;
        for (int i = from; i < n; i++) { int k = s + i; if (fl[k] & 1) { if (have) quad(r, cx, cy, xs[k], ys[k]); else edge(r, xs[k], ys[k]); have = false; } else { if (have) quad(r, cx, cy, (cx + xs[k]) / 2, (cy + ys[k]) / 2); cx = xs[k]; cy = ys[k]; have = true; } }
        if (have) quad(r, cx, cy, sx, sy); else edge(r, sx, sy);
        s = e + 1;
    }
}
// Letters the small fonts leave out, Cyrillic and Greek for example, come from the full Noto fonts if a package brought them. They are read when the first such letter turns up.
static font *full(font *f) {
    static font *have[3]; static bool tried[3]; int i = f == f_mono ? 2 : f == f_bold ? 1 : 0; if (tried[i]) return have[i]; tried[i] = true;
    return have[i] = font_open((const char *[]){"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf", "/usr/share/fonts/noto/NotoSansMono-Regular.ttf"}[i]);
}
static struct glyph *glyph(font *f, int size, u32 code) {
    if (f->ncache * 2 > f->cap) { struct glyph *o = f->cache; int oc = f->cap; f->cap *= 2; f->cache = calloc(f->cap, sizeof *o); for (int i = 0; i < oc; i++) if (o[i].size) { u32 h = (o[i].code * 31 + o[i].size) & (f->cap - 1); while (f->cache[h].size) h = (h + 1) & (f->cap - 1); f->cache[h] = o[i]; } free(o); }
    u32 h = (code * 31 + size) & (f->cap - 1); struct glyph *g;
    while ((g = &f->cache[h])->size) { if (g->code == code && g->size == size) return g; h = (h + 1) & (f->cap - 1); }
    f->ncache++; g->code = code; g->size = size; int id = gid(f, code);
    if (!id && code > 32 && f_sym && f != f_sym && gid(f_sym, code)) { struct glyph *q = glyph(f_sym, size, code); *g = *q; return g; }   // shared bitmap, never freed
    if (!id && code > 32 && (f == f_sans || f == f_bold || f == f_mono)) { font *b = full(f); if (b && gid(b, code)) { struct glyph *q = glyph(b, size, code); *g = *q; return g; } }
    if (!id && code > 32) id = gid(f, 0xfffd);
    float k = (float)size / f->upm; int hm = MIN(id, f->nhm - 1); g->adv = rd16(f->hmtx + hm * 4) * k + .5f;
    u8 *p = gdata(f, id); if (!p) return g;
    int x0 = rs16(p + 2) * k - 1.99f, y0 = -rs16(p + 8) * k - 1.99f, x1 = rs16(p + 6) * k + 2, y1 = -rs16(p + 4) * k + 2; g->ox = x0; g->oy = y0; g->w = x1 - x0 + 1; g->h = y1 - y0 + 1;
    struct ras r = {calloc((g->w + 2) * (g->h + 1), 4), g->w + 2, g->h, 0, 0}; float m[6] = {k, 0, 0, -k, -x0, -y0}; outline(f, id, &r, m, 0);
    g->a = malloc(g->w * g->h); for (int y = 0; y < g->h; y++) { float acc = 0; for (int x = 0; x < g->w; x++) { acc += r.a[y * r.w + x]; float v = MIN(acc < 0 ? -acc : acc, 1); g->a[y * g->w + x] = 255 * fsqrt(v) * .35f + 255 * v * .65f + .5f; } }   // slight gamma lift
    free(r.a); return g;
}
int glyph_w(font *f, int size, u32 c) { return glyph(f, size, c)->adv; }
void glyph_draw(surf *s, font *f, int size, int x, int base, u32 c, u32 code) {
    struct glyph *g = glyph(f, size, code); if (!g->a) return;
    rect r = rect_and((rect){x + g->ox, base + g->oy, g->w, g->h}, s->clip); u32 ca = (c >> 24) + (c >> 31);
    for (int y = r.y; y < r.y + r.h; y++) { u32 *p = s->px + (s64)y * s->stride; u8 *a = g->a + (y - base - g->oy) * g->w - x - g->ox; for (int i = r.x; i < r.x + r.w; i++) if (a[i]) { u32 v = (a[i] + (a[i] >> 7)) * ca >> 8; p[i] = mix(p[i], c, v); } }
}
int text_n(surf *s, font *f, int size, int x, int base, u32 c, const char *t, int n) { const char *e = t + n; while (t < e) { int u = utf8_get(&t); if (!u) break; if (s) glyph_draw(s, f, size, x, base, c, u); x += glyph_w(f, size, u); } return x; }
int text(surf *s, font *f, int size, int x, int base, u32 c, const char *t) { return text_n(s, f, size, x, base, c, t, strlen(t)); }
int text_w(font *f, int size, const char *t, int n) { return text_n(0, f, size, 0, 0, 0, t, n < 0 ? (int)strlen(t) : n); }
int font_ascent(font *f, int size) { return (f->asc * size + f->upm / 2) / f->upm; } int font_height(font *f, int size) { return ((f->asc + f->desc) * size + f->upm / 2) / f->upm; }
