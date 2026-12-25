// fetch URL [FILE]: download over HTTP or HTTPS. Without FILE the text goes to standard output.
#include "../lib/tls.h"
static bool sink(void *f, const void *d, u64 n, u64 done, s64 tot) { static u64 last; u64 now = now_ns(); int fd = *(int *)f; if (fd != 1 && now - last > 100000000) { last = now; if (tot > 0) dprintf(2, "\r%3lu%%  %lu of %lu MB ", done * 100 / tot, done >> 20, (u64)tot >> 20); else dprintf(2, "\r%lu MB ", done >> 20); } for (const u8 *p = d; n;) { s64 w = write(fd, p, n); if (w <= 0) return false; p += w; n -= w; } return true; }
int main(int c, char **v) {
    if (c < 2) { dprintf(2, "usage: fetch URL [FILE]\n"); return 2; } char err[300], part[1100]; int f = 1; if (c > 2) { snprintf(part, sizeof part, "%s.part", v[2]); if ((f = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) { dprintf(2, "fetch: %s: %s\n", v[2], strerr(f)); return 1; } } u64 t = now_ns(); int r = http_get(v[1], sink, &f, err, sizeof err); if (r != 200) { if (c > 2) unlink(part); dprintf(2, "%sfetch: %s\n", c > 2 ? "\r" : "", err); return 1; }
    if (c > 2) { struct stat s; fstat(f, &s); close(f); rename(part, v[2]); u64 ms = (now_ns() - t) / 1000000; u64 k = (u64)s.size / 100 / MAX(ms, 1); dprintf(2, "\r%s: %lu bytes, %lu.%lu MB/s\n", v[2], s.size, k / 10, k % 10); } return 0;
}
