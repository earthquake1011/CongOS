// HID report descriptor parser and the drivers on top of it: keyboard, mouse/tablet, multitouch touchpad.
#include "pci.h"
struct field { u8 id, flags, size, slot; u16 off, page, usage; s32 lmin, lmax; };      // one value per field; slot = finger collection number
struct hid { int modeid; struct field f[256]; int n; bool ids, pad; int nslot; u8 keys[32], mods; u32 btn; int maxx, maxy;
    int lx, ly, lc, startx, starty, travel, sx, sy, fx, fy, gx, gy, wx, wy; bool roll; u64 down, tapped; int maxc; bool again, drag; };
struct glob { u16 page; s32 lmin, lmax; u32 size, count; u8 id; };
struct hid *hid_parse(const u8 *d, int len) {
    struct hid *h = kzalloc(sizeof *h); h->modeid = -1; struct glob g = {0}, st[4]; int sp = 0; u32 us[64], nu = 0, umin = 0, umax = 0; bool range = false; u16 bits[256] = {0}; int depth = 0, fdepth = -1, slot = 0;
    for (int i = 0; i < len;) {
        u8 p = d[i++]; if (p == 0xfe) { i += 2 + d[i]; continue; } int n = (p & 3) == 3 ? 4 : p & 3; if (i + n > len) break; u32 v = 0; for (int k = 0; k < n; k++) v |= (u32)d[i + k] << k * 8; s32 sv = n == 1 ? (s8)v : n == 2 ? (s16)v : (s32)v; i += n;
        switch (p & 0xfc) {
        case 0x04: g.page = v; break; case 0x14: g.lmin = sv; break; case 0x24: g.lmax = g.lmin >= 0 ? (s32)v : sv; break; case 0x74: g.size = v; break; case 0x94: g.count = v; break; case 0x84: g.id = v; h->ids = true; break;
        case 0xa4: if (sp < 4) st[sp++] = g; break; case 0xb4: if (sp) g = st[--sp]; break;
        case 0x08: if (nu < 64) us[nu++] = n == 4 ? v : (u32)g.page << 16 | v; break; case 0x18: umin = n == 4 ? v : (u32)g.page << 16 | v; range = true; break; case 0x28: umax = n == 4 ? v : (u32)g.page << 16 | v; break;
        case 0xa0: { u32 u = nu ? us[nu - 1] : range ? umin : 0; if (u == 0xd0005) h->pad = true; depth++; if (u == 0xd0022 && fdepth < 0) { fdepth = depth; slot++; } nu = 0; range = false; break; }
        case 0xc0: if (depth == fdepth) fdepth = -1; depth--; break;
        case 0x80:
            for (u32 k = 0; k < g.count && k < 512; k++) {
                u32 u = range ? MIN(umin + k, umax) : nu ? us[MIN(k, nu - 1)] : 0;
                if (!(v & 1) && h->n < 256 && (u >> 16) && g.size <= 32) { if (!(v & 2)) u = range ? umin : u; h->f[h->n++] = (struct field){g.id, v, g.size, fdepth >= 0 ? slot : 0, bits[g.id], u >> 16, u, g.lmin, g.lmax}; if (u == 0x10030) h->maxx = g.lmax; if (u == 0x10031) h->maxy = g.lmax; }
                bits[g.id] += g.size;
            }
            nu = 0; range = false; break;
        case 0x90: case 0xb0: if ((p & 0xfc) == 0xb0 && nu && us[0] == 0xd0052) h->modeid = g.id; nu = 0; range = false; break;
        }
    }
    h->nslot = slot; return h;
}
void hid_free(struct hid *h) { kfree(h); }
int hid_input_mode(struct hid *h) { return h->modeid; }
bool hid_is_touchpad(struct hid *h) { return h->pad && h->nslot; }
static s32 get(const u8 *d, int len, struct field *f) {
    u32 v = 0; for (int i = 0; i < f->size; i++) { int b = f->off + i; if (b / 8 >= len) return 0; v |= (u32)(d[b / 8] >> (b & 7) & 1) << i; }
    if (f->lmin < 0 && f->size < 32 && v >> (f->size - 1)) v |= ~0u << f->size;
    return v;
}
static const u8 keymap[256] = {0, 0, 0, 0, 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 28, 1, 14, 15, 57, 12, 13, 26, 27, 43, 43, 39, 40, 41, 51, 52, 53, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 87, 88, 99, 70, 119, 110, 102, 104, 111, 107, 109, 106, 105, 108, 103, 69, 98, 55, 74, 78, 96, 79, 80, 81, 75, 76, 77, 71, 72, 73, 82, 83, 86, 127, 116};
static const u8 modmap[8] = {29, 42, 56, 125, 97, 54, 100, 126};
static void touch(struct hid *h, int n, int x, int y, bool click) { // n fingers; x,y = mean position, scaled so the pad is about 1200 units wide
    u64 t = now_ns(); bool sync = false;
    if (n != h->lc) {
        if (!h->lc) { h->down = t; h->travel = 0; h->maxc = 0; h->again = t - h->tapped < 250000000; }
        h->maxc = MAX(h->maxc, n);
        if (!n && t - h->down < 220000000 && h->travel < 25 && !h->btn) { int b = h->maxc == 1 ? 0x110 : h->maxc == 2 ? 0x111 : 0x112; input_event(1, b, 1); input_event(0, 0, 0); input_event(1, b, 0); sync = true; if (b == 0x110) h->tapped = t; }
        if (h->drag && !n) { input_event(1, 0x110, 0); h->drag = false; sync = true; }
        h->sx = h->sy = h->wx = h->wy = 0; if (h->roll) { h->roll = false; input_event(2, 13, 1); sync = true; }
    } else if (n) {
        int dx = x - h->lx, dy = y - h->ly; h->travel += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        if (n == 1 && h->again && !h->drag && !h->btn && h->travel > 12) { input_event(1, 0x110, 1); input_event(0, 0, 0); h->drag = true; }      // tap, then touch again and move: drags, for example to select text
        if (n > 1 && (h->btn || h->drag)) { dx *= n; dy *= n; }     // one finger holds the button, another moves: the mean goes only part of the way
        if ((n == 1 || h->btn || h->drag) && (h->travel > 6 || t - h->down > 150000000)) { if (dx) input_event(2, 0, dx); if (dy) input_event(2, 1, dy); sync = dx || dy; }
        else if (n == 2 && h->travel > 8) {                         // the page follows the fingers in small steps: codes 11 and 12, 120 for a step of a wheel, up and right; 13: lifted
            int x = h->fx - h->gx, y = h->fy - h->gy; h->wx += x < 0 ? -x : x; h->wy += y < 0 ? -y : y; if (h->wx > h->wy * 2) h->sx -= x * 5; else h->sy += y * 5;
            int a = h->sy / 16, b = h->sx / 16; if (a > 1 || a < -1) { input_event(2, 11, a); h->sy -= a * 16; h->roll = sync = true; } if (b > 1 || b < -1) { input_event(2, 12, b); h->sx -= b * 16; h->roll = sync = true; } }
    }
    if (click) h->travel = 1000;                                    // a pressed button is not also a tap
    h->lx = x; h->ly = y; h->lc = n; h->gx = h->fx; h->gy = h->fy;
    u32 want = click ? h->btn ? h->btn : n >= 2 ? 2 : 1 : 0; for (int i = 0; i < 2; i++) if ((want ^ h->btn) >> i & 1) { input_event(1, 0x110 + i, want >> i & 1); sync = true; } h->btn = want;
    if (sync) input_event(0, 0, 0);
}
void hid_report(struct hid *h, const u8 *d, int len) {
    int id = 0; if (h->ids) { if (len < 1) return; id = *d++; len--; }
    u8 now[32] = {0}, mods = 0; u32 btn = 0; bool kb = false, ms = false, sync = false, pad = false, tip[8] = {0}; int px[8] = {0}, py[8] = {0}; bool click = false, pr = false; for (int i = 0; i < h->n; i++) pr |= h->pad && h->f[i].id == id && h->f[i].slot;   // pr: this report carries fingers; other reports of a touchpad behave like a mouse
    for (int i = 0; i < h->n; i++) {
        struct field *f = &h->f[i]; if (f->id != id) continue;
        s32 v = get(d, len, f);
        if (f->page == 7) { kb = true; if (f->flags & 2) { if (f->usage >= 0xe0 && f->usage < 0xe8) mods |= !!v << (f->usage - 0xe0); else if (v && f->usage < 256) now[f->usage / 8] |= 1 << (f->usage & 7); } else if (v > 3 && v < 256) now[v / 8] |= 1 << (v & 7); else if (v == 1) return; }
        else if (pr && f->slot && f->slot <= 8) { pad = true; int s = f->slot - 1; if (f->page == 13 && f->usage == 0x42) tip[s] = v; if (f->page == 1 && f->usage == 0x30) px[s] = v; if (f->page == 1 && f->usage == 0x31) py[s] = v; }
        else if (f->page == 9 && f->usage && f->usage <= 5) { if (pr) click |= v; else { ms = true; btn |= !!v << (f->usage - 1); } }
        else if (!pr && f->page == 1 && f->usage >= 0x30 && f->usage <= 0x38) {
            if (f->usage == 0x38) { if (v) { input_event(2, 8, v); sync = true; } } else if (f->usage < 0x32) { if (f->flags & 4) { if (v) { input_event(2, f->usage - 0x30, v); sync = true; } } else { input_event(3, f->usage - 0x30, (s64)(v - f->lmin) * 32767 / MAX(f->lmax - f->lmin, 1)); sync = true; } }
        }
    }
    if (pad) { int n = 0, x = 0, y = 0; for (int i = 0; i < 8; i++) if (tip[i]) { n++; x += px[i]; y += py[i]; } int k = MAX(h->maxx, 1); if (n) { h->fx = (s64)x * 19200 / n / k; h->fy = (s64)y * 19200 / n / k; x = h->fx / 16; y = h->fy / 16; } touch(h, n, n ? x : h->lx, n ? y : h->ly, click); return; }
    if (kb) {
        for (int i = 0; i < 8; i++) if ((mods ^ h->mods) >> i & 1) { input_event(1, modmap[i], mods >> i & 1); sync = true; }
        for (int i = 4; i < 256; i++) { bool a = now[i / 8] >> (i & 7) & 1, b = h->keys[i / 8] >> (i & 7) & 1; if (a != b && keymap[i]) { input_event(1, keymap[i], a); sync = true; void key_repeat(int, bool); key_repeat(keymap[i], a); } }
        h->mods = mods; memcpy(h->keys, now, 32);
    }
    if (ms) { for (int i = 0; i < 3; i++) if ((btn ^ h->btn) >> i & 1) { input_event(1, 0x110 + i, btn >> i & 1); sync = true; } h->btn = btn; }
    if (sync) input_event(0, 0, 0);
}
static int rkey; static u64 rat; static struct thread *rthread;     // USB keyboards leave auto-repeat to the host
void key_repeat(int code, bool down) { if (down) { rkey = code; rat = now_ns() + 400000000; if (rthread) thread_wake(rthread); } else if (rkey == code) rkey = 0; }
static void repeater(void *a) { for (;;) { if (!rkey) { wait_on(0, 0); continue; } if (now_ns() < rat) { wait_on(0, rat); continue; } input_event(1, rkey, 2); input_event(0, 0, 0); rat += 33000000; } }
void hid_init(void) { rthread = thread_new("keyrepeat", repeater, 0); thread_ready(rthread); }
