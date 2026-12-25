// webrelay PORT VNC-SOCKET CLIP-SOCKET [NAME]: runs in the container next to the virtual machine, on Linux, and joins the web page to it over WebSocket.
//   /      the screen: a WebSocket in front of QEMU's VNC socket, both directions
//   /clip  text copied in CongOS, one binary message each; a text message instead gives the size of a text that was too long. Nothing the page sends here goes anywhere.
// A browser lets every web site open connections to this computer, so only pages that came from this computer itself are served: see allowed().
#include "../lib/net.h"
#include "../lib/crypto.h"
#define MAXC (128u << 10)
static struct { u32 seq, len; u8 text[MAXC]; } *clip; static const char *extra = "";
static bool put(int f, const void *b, u64 n) { const u8 *p = b; while (n) { s64 k = SC(44, f, p, n, 0x4000, 0, 0); if (k == -EINTR) continue; if (k <= 0) return false; p += k; n -= k; } return true; }
static bool frame(int f, int op, const void *b, u64 n) { u8 h[10] = {0x80 | op}; int l = 2; if (n < 126) h[1] = n; else if (n < 65536) { h[1] = 126; h[2] = n >> 8; h[3] = n; l = 4; } else { h[1] = 127; for (int i = 0; i < 8; i++) h[2 + i] = n >> (56 - 8 * i); l = 10; } return put(f, h, l) && put(f, b, n); }
static int local(const char *path) { struct { u16 f; char p[100]; } a = {1, ""}; strlcpy(a.p, path, 100); int f = SC(41, 1, 1 | O_CLOEXEC, 0, 0, 0, 0), r = SC(42, f, &a, 2 + strlen(path) + 1, 0, 0, 0); if (r < 0) { close(f); return r; } return f; }
static char *field(char *req, const char *k, char *o, int cap) { int n = strlen(k); *o = 0; for (char *l = strchr(req, '\n'); l; l = strchr(l, '\n')) { l++; int i = 0; while (i < n && (l[i] >= 'A' && l[i] <= 'Z' ? l[i] + 32 : l[i]) == k[i]) i++; if (i < n || l[i] != ':') continue; for (l += i + 1; *l == ' '; l++) {} for (i = 0; l[i] > 32 && l[i] < 127 && i < cap - 1; i++) o[i] = l[i]; o[i] = 0; break; } return o; }
static void noport(char *h) { char *e = *h == '[' ? strchr(h, ']') : 0; if (e) e[1] = 0; else if ((e = strchr(h, ':'))) *e = 0; }
// The page must have the same host name as this connection, and that name must be localhost or a bare address: any other name could be pointed at this computer by the site that owns it.
static bool allowed(const char *origin, char *host) { char o[256]; const char *p = !strncmp(origin, "http://", 7) ? origin + 7 : !strncmp(origin, "https://", 8) ? origin + 8 : 0; if (!p) return false; strlcpy(o, p, sizeof o); noport(o); noport(host); if (!*o || strcmp(o, host)) return false; if (!strcmp(o, "localhost") || *o == '[' || (*extra && !strcmp(o, extra))) return true; int dots = 0; for (char *c = o; *c; c++) { if (*c == '.') dots++; else if (*c < '0' || *c > '9') return false; } return dots == 3; }
static bool hello(int f, char *path, int cap) {                     // the WebSocket handshake
    char q[8192], o[256], h[256], key[80], ans[256]; int n = 0; q[0] = 0; u64 end = now_ns() + 5000000000ull; while (!strstr(q, "\r\n\r\n")) { struct pollfd p = {f, POLLIN, 0}; u64 now = now_ns(); s64 k; if (n == sizeof q - 1 || now > end || poll(&p, 1, (end - now) / 1000000 + 1) <= 0 || (k = read(f, q + n, sizeof q - 1 - n)) <= 0) return false; n += k; q[n] = 0; }
    if (strncmp(q, "GET ", 4)) return false; int i = 0; for (char *p = q + 4; *p > 32 && i < cap - 1; p++) path[i++] = *p; path[i] = 0; field(q, "origin", o, sizeof o); field(q, "host", h, sizeof h); field(q, "sec-websocket-key", key, sizeof key);
    if (!allowed(o, h) || !*key) { static const char no[] = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"; put(f, no, sizeof no - 1); dprintf(1, "webrelay: refused a page from %s (open http://localhost:6080 instead)\n", *o ? o : "nowhere"); return false; }
    char t[160], b[40]; u8 d[21] = {0}; n = snprintf(t, sizeof t, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key); sha1(t, n, d); static const char al[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; for (i = 0; i < 7; i++) { u32 v = d[i * 3] << 16 | d[i * 3 + 1] << 8 | d[i * 3 + 2]; for (int j = 0; j < 4; j++) b[i * 4 + j] = al[v >> (18 - 6 * j) & 63]; } b[27] = '='; b[28] = 0;
    char pr[80]; field(q, "sec-websocket-protocol", pr, sizeof pr); n = snprintf(ans, sizeof ans, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n%s\r\n", b, !strncmp(pr, "binary", 6) ? "Sec-WebSocket-Protocol: binary\r\n" : ""); return put(f, ans, n);
}
struct in { u8 h[14], mask[4], ctl[125]; int hn, op; u64 left, at; };
static bool feed(struct in *s, int f, int to, u8 *b, s64 n) {       // unpacks what the page sent; its data goes to "to", or nowhere when that is -1. False = goodbye
    while (n > 0) {
        if (!s->left) { s->h[s->hn++] = *b++; n--; if (s->hn < 2) continue; if (!(s->h[1] & 128)) return false; int l = s->h[1] & 127, need = 6 + (l == 126 ? 2 : l == 127 ? 8 : 0); if (s->hn < need) continue;
            u64 v = l; if (l > 125) { v = 0; for (int i = 2; i < need - 4; i++) v = v << 8 | s->h[i]; } memcpy(s->mask, s->h + need - 4, 4); s->op = s->h[0] & 15; s->hn = 0; s->at = 0; s->left = v; if (s->op == 8 || (s->op > 8 && v > 125)) return false; if (s->op == 9 && !v && !frame(f, 10, "", 0)) return false; continue; }
        u64 k = MIN(s->left, (u64)n); for (u64 i = 0; i < k; i++) b[i] ^= s->mask[(s->at + i) & 3]; if (s->op > 8) memcpy(s->ctl + s->at, b, k); else if (to >= 0 && !put(to, b, k)) return false;
        s->at += k; s->left -= k; b += k; n -= k; if (s->op == 9 && !s->left && !frame(f, 10, s->ctl, s->at)) return false;
    } return true;
}
static u8 buf[2 * (MAXC + 12)]; static struct in in;
static void screen(int f, const char *path) { int q = local(path); if (q < 0) return; for (;;) { struct pollfd p[2] = {{f, POLLIN, 0}, {q, POLLIN, 0}}; if (poll(p, 2, -1) < 0) return; s64 n; if (p[1].revents) { if ((n = read(q, buf, 65536)) <= 0 || !frame(f, 2, buf, n)) return; } if (p[0].revents && ((n = read(f, buf, 65536)) <= 0 || !feed(&in, f, q, buf, n))) return; } }
static void copies(int f) {                                         // hands on every text copied from now on
    u32 seen = __atomic_load_n(&clip->seq, __ATOMIC_ACQUIRE); for (;;) {
        u64 t[2] = {1, 0}; SC(202, &clip->seq, 0, seen, t, 0, 0); struct pollfd p = {f, POLLIN, 0}; if (poll(&p, 1, 0) > 0) { s64 n = read(f, buf, 65536); if (n <= 0 || !feed(&in, f, -1, buf, n)) return; }
        u32 s = __atomic_load_n(&clip->seq, __ATOMIC_ACQUIRE); if (s == seen || s & 1) { if (s & 1) sleep_ms(1); continue; } u32 n = clip->len; if (n <= MAXC) memcpy(buf, clip->text, n); __atomic_thread_fence(__ATOMIC_ACQUIRE); if (__atomic_load_n(&clip->seq, __ATOMIC_ACQUIRE) != s) continue; seen = s;      // seq is odd while the text is being replaced
        char m[16]; if (n > MAXC ? !frame(f, 1, m, snprintf(m, sizeof m, "%u", n)) : !frame(f, 2, buf, n)) return; } }
static void collect(const char *path) {                             // reads what kernel/hostclip.c sends and publishes the newest text
    for (;;) { int q = local(path); if (q < 0) { sleep_ms(300); continue; } u64 n = 0; s64 k; while ((k = read(q, buf + n, sizeof buf - n)) > 0) {
        n += k; u64 o = 0; while (n - o >= 12) { u32 len, want, sum = 0; if (memcmp(buf + o, "CLIP", 4)) { o++; continue; } memcpy(&len, buf + o + 4, 4); memcpy(&want, buf + o + 8, 4); u32 body = len > MAXC ? 0 : len; if (n - o < 12 + body) break; for (u32 i = 0; i < body; i++) sum += buf[o + 12 + i]; if (sum != want) { o++; continue; }
            __atomic_fetch_add(&clip->seq, 1, __ATOMIC_SEQ_CST); memcpy(clip->text, buf + o + 12, body); clip->len = len; __atomic_fetch_add(&clip->seq, 1, __ATOMIC_SEQ_CST); SC(202, &clip->seq, 1, 1 << 30, 0, 0, 0); o += 12 + body; }
        memmove(buf, buf + o, n - o); n -= o; } close(q); sleep_ms(300); } }
int main(int n, char **v) {
    if (n < 4) { dprintf(2, "usage: webrelay PORT VNC-SOCKET CLIP-SOCKET [NAME]\n"); return 2; } if (n > 4) extra = v[4]; clip = mmap(0, sizeof *clip, 3, 0x21, -1, 0); int port = strtol(v[1], 0, 10), one = 1, kids = 0; struct sockaddr a = {2, port >> 8 | (port & 255) << 8, 0, 0}; int l = SC(41, 2, 1 | O_CLOEXEC, 0, 0, 0, 0); SC(54, l, 1, 2, &one, 4, 0); int r = SC(49, l, &a, 16, 0, 0, 0); if (r < 0 || (r = SC(50, l, 16, 0, 0, 0, 0)) < 0) { dprintf(2, "webrelay: port %d: %s\n", port, strerr(r)); return 1; }
    if (!fork()) { close(l); collect(v[3]); }
    for (;;) { while (waitpid(-1, 0, 1) > 0) kids--; struct pollfd p = {l, POLLIN, 0}; if (kids >= 32 || poll(&p, 1, 2000) <= 0) { if (kids >= 32) sleep_ms(100); continue; } int f = SC(288, l, 0, 0, O_CLOEXEC, 0, 0); if (f < 0) continue; int c = fork(); if (!c) { close(l); SC(54, f, 6, 1, &one, 4, 0); char path[64]; if (hello(f, path, sizeof path)) { if (!strcmp(path, "/clip")) copies(f); else screen(f, v[2]); } exit(0); } if (c > 0) kids++; close(f); }
}
