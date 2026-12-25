#include "net.h"
static u16 bs(u16 v) { return v >> 8 | v << 8; }
static bool dotted(const char *s, u32 *ip) { u8 b[4]; for (int i = 0; i < 4; i++) { char *e; s64 v = strtol(s, &e, 10); if (e == s || v < 0 || v > 255 || *e != (i < 3 ? '.' : 0)) return false; b[i] = v; s = e + 1; } memcpy(ip, b, 4); return true; }
int resolve(const char *h, u32 *ip) {
    if (dotted(h, ip)) return 0;
    if (!strcmp(h, "localhost")) { *ip = 0x0100007f; return 0; }
    char *hs = read_file("/etc/hosts", 0); for (char *l = hs; l && *l;) { char *e = strchr(l, '\n'); if (e) *e = 0; char *w = l; while (*w && *w != ' ' && *w != '\t') w++; char *n = w; while (*n == ' ' || *n == '\t') n++; if (*w && !strcmp(n, h)) { *w = 0; if (dotted(l, ip)) { free(hs); return 0; } } if (!e) break; l = e + 1; } free(hs);
    char *rc = read_file("/etc/resolv.conf", 0), *p = rc ? strstr(rc, "nameserver ") : 0; char ns[32] = {0}; if (p) { p += 11; int i = 0; while (i < 31 && ((p[i] >= '0' && p[i] <= '9') || p[i] == '.')) { ns[i] = p[i]; i++; } } free(rc); struct sockaddr a = {2, bs(53), 0, 0}; if (!dotted(ns, &a.ip)) return -101;
    int f = SC(41, 2, 2 | O_CLOEXEC, 0, 0, 0, 0); if (f < 0) return f; int r = SC(42, f, &a, 16, 0, 0, 0); if (r < 0) { close(f); return r; }
    u8 q[300]; memset(q, 0, sizeof q); u16 id; SC(318, &id, 2, 0, 0, 0, 0); memcpy(q, &id, 2); q[2] = 1; q[5] = 1; int o = 12; for (const char *s = h; *s;) { const char *e = strchr(s, '.'); int l = e ? e - s : (int)strlen(s); if (l < 1 || l > 63 || o + l > 270) { close(f); return -22; } q[o++] = l; memcpy(q + o, s, l); o += l; s += l + !!e; } q[o++] = 0; q[o + 1] = 1; q[o + 3] = 1; o += 4;
    r = -110; for (int t = 0; t < 3; t++) { write(f, q, o); struct pollfd pf = {f, POLLIN, 0}; if (poll(&pf, 1, 700 << t) <= 0) continue; u8 b[1500]; s64 n = read(f, b, sizeof b); if (n < 12 || memcmp(b, &id, 2)) { t--; continue; } int an = b[6] << 8 | b[7], i = 12; if (b[3] & 15) { r = -2; break; } while (i < n && b[i]) i += b[i] + 1; i += 5; r = -2;
        while (an-- && i + 12 <= n) { while (i < n && b[i] && b[i] < 0xc0) i += b[i] + 1; i += b[i] ? 2 : 1; if (i + 10 > n) break; int ty = b[i] << 8 | b[i + 1], l = b[i + 8] << 8 | b[i + 9]; i += 10; if (ty == 1 && l == 4 && i + 4 <= n) { memcpy(ip, b + i, 4); r = 0; break; } i += l; } break; }
    close(f); return r;
}
int tcp_connect(const char *h, int port, int ms) {
    struct sockaddr a = {2, bs(port), 0, 0}; int r = resolve(h, &a.ip); if (r < 0) return r; int f = SC(41, 2, 1 | O_CLOEXEC | O_NONBLOCK, 0, 0, 0, 0); if (f < 0) return f; r = SC(42, f, &a, 16, 0, 0, 0);
    if (r == -115) { struct pollfd p = {f, POLLOUT, 0}; r = poll(&p, 1, ms); if (!r) r = -110; else if (r > 0) { int e = 0; u32 l = 4; SC(55, f, 1, 4, &e, &l, 0); r = -e; } } if (r < 0) { close(f); return r; } fcntl(f, 4, 0); return f;
}
