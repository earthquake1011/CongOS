// First process: runs the self-test when asked to, then keeps the desktop alive and reaps orphans.
#include "../lib/u.h"
static void urgent(int pid) { SC(141, 0, pid, -20, 0, 0, 0); }        // the desktop runs before everything else
static int spawn(char *path) { int p = fork(); if (!p) { setsid(); char *a[] = {path, 0}; int e = execve(path, a, environ); dprintf(2, "init: %s: %s\n", path, strerr(e)); exit(127); } return p; }
int main(void) {
    struct stat s; if (!stat("/etc/selftest", &s)) { int p = spawn("/bin/systest"), st; while (waitpid(-1, &st, 0) != p) {} SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }
    if (!stat("/etc/autorun", &s)) { int p = fork(), st; if (!p) { setsid(); char *a[] = {"/bin/sh", "/etc/autorun", 0}; sleep_ms(5); execve(a[0], a, environ); exit(127); } urgent(p); while (waitpid(-1, &st, 0) != p) {} dprintf(1, "autorun: exit %d\n", st >> 8 & 255); SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }   // used by tools/vmrun.sh
    if (!fork()) { mkdir("/root/.log", 0755); rename("/root/.log/boot", "/root/.log/boot.previous"); for (int i = 0; i < 40; i++) { sleep_ms(i < 5 ? 2000 : 30000); u64 n; char *t = read_file("/dev/kmsg", &n); int f = open("/root/.log/boot", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (t && f >= 0) write(f, t, n); if (f >= 0) close(f); free(t); } exit(0); }   // so that a failed test on real hardware can be studied afterwards
    if (!fork()) { setsid(); char *a[] = {"/bin/wifi", "auto", 0}; execve(a[0], a, environ); exit(127); }
    for (;;) { u64 t = now_ns(); int p = spawn("/bin/desk"), st; urgent(p); while (waitpid(-1, &st, 0) != p) {} if (now_ns() - t < 1000000000) sleep_ms(1000); }
}
