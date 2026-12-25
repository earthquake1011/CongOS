// First process: runs the self-test when asked to, then keeps the desktop alive and reaps orphans.
#include "../lib/u.h"
static int spawn(char *path) { int p = fork(); if (!p) { setsid(); char *a[] = {path, 0}; int e = execve(path, a, environ); dprintf(2, "init: %s: %s\n", path, strerr(e)); exit(127); } return p; }
int main(void) {
    struct stat s; if (!stat("/etc/selftest", &s)) { int p = spawn("/bin/systest"), st; while (waitpid(-1, &st, 0) != p) {} SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }
    if (!stat("/etc/autorun", &s)) { int p = fork(), st; if (!p) { setsid(); char *a[] = {"/bin/sh", "/etc/autorun", 0}; execve(a[0], a, environ); exit(127); } while (waitpid(-1, &st, 0) != p) {} dprintf(1, "autorun: exit %d\n", st >> 8 & 255); SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }   // used by tools/vmrun.sh
    for (;;) { u64 t = now_ns(); int p = spawn("/bin/desk"), st; while (waitpid(-1, &st, 0) != p) {} if (now_ns() - t < 1000000000) sleep_ms(1000); }
}
