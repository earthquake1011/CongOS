#include "../lib/net.h"
int main(int c, char **v) {
    if (c < 2) { char *t = read_file("/dev/net", 0); printf("usage: ping HOST\n%s", t ? t : ""); return 1; } u32 ip; int r = resolve(v[1], &ip); if (r < 0) { dprintf(2, "ping: %s: %s\n", v[1], strerr(r)); return 1; } u8 *a = (u8 *)&ip; printf("%s is %u.%u.%u.%u\n", v[1], a[0], a[1], a[2], a[3]); flush(); int f = SC(41, 2, 2, 1, 0, 0, 0); struct sockaddr s = {2, 0, ip, 0}; SC(42, f, &s, 16, 0, 0, 0); int got = 0;
    for (int i = 0; i < 4; i++) { u8 p[64] = {8}; p[7] = i; u64 t = now_ns(); if ((r = write(f, p, 64)) < 0) { dprintf(2, "ping: %s\n", strerr(r)); return 1; } struct pollfd q = {f, POLLIN, 0}; if (poll(&q, 1, 1000) > 0 && read(f, p, 64) > 0) { u64 d = (now_ns() - t) / 1000; printf("reply %d: %lu.%03lu ms\n", i + 1, d / 1000, d % 1000); got++; } else printf("no reply\n"); flush(); if (i < 3) sleep_ms(300); } return !got;
}
