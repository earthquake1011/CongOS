// Test helper for tools/httptest.py, tlstest.py and installtest.py; only in test images. "nettest URL..." fetches everything in one process, "+MS" waits, "nettest -s" checks MSG_NOSIGNAL.
#include "../lib/tls.h"
#include "../lib/net.h"
struct st { sha256 h; u64 n; }; static bool sink(void *x, const void *d, u64 n, u64 done, s64 tot) { struct st *s = x; (void)tot; sha256_add(&s->h, d, n); s->n += n; return s->n == done; }
static int closed(int flags) {                                      // sends after closing the sending side; returns the wait status
    struct sockaddr a = {2, 0x3930, 0x0100007f, 0}; int l = SC(41, 2, 1, 0, 0, 0, 0), one = 1, st = 0; SC(54, l, 1, 2, &one, 4, 0); while (SC(49, l, &a, 16, 0, 0, 0) < 0) a.port += 256; SC(50, l, 4, 0, 0, 0, 0); int c = SC(41, 2, 1, 0, 0, 0, 0); SC(42, c, &a, 16, 0, 0, 0); SC(48, c, 1, 0, 0, 0, 0);
    int p = fork(); if (!p) exit(SC(44, c, "x", 1, flags, 0, 0) == -EPIPE ? 7 : 1); close(c); close(l); waitpid(p, &st, 0); return st; }
int main(int n, char **v) {
    if (n > 1 && !strcmp(v[1], "-s")) { int a = closed(0x4000), b = closed(0); bool ok = a == 7 << 8 && b == SIGPIPE; printf("nosignal: %s (%x %x)\n", ok ? "ok" : "BAD", a, b); return !ok; }
    for (int i = 1; i < n; i++) { if (*v[i] == '+') { sleep_ms(strtol(v[i] + 1, 0, 10)); continue; } char e[400]; struct st s = {.n = 0}; sha256_init(&s.h); int r = http_get(v[i], sink, &s, e, sizeof e); if (r != 200) printf("%d %s\n", r, e); else { u8 h[32]; sha256_end(&s.h, h); printf("200 %lu ", s.n); for (int k = 0; k < 8; k++) printf("%02x", h[k]); printf("\n"); } flush(); } return 0;
}
