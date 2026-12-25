// First process: runs the self-test when asked to, then keeps the desktop alive and reaps orphans.
#include "../lib/u.h"
static void urgent(int pid) { SC(141, 0, pid, -20, 0, 0, 0); }        // the desktop runs before everything else
static int spawn(char *path) { int p = fork(); if (!p) { setsid(); char *a[] = {path, 0}; int e = execve(path, a, environ); dprintf(2, "init: %s: %s\n", path, strerr(e)); exit(127); } return p; }
int main(void) {
    struct stat s; if (!stat("/etc/selftest", &s)) { int p = spawn("/bin/systest"), st; while (waitpid(-1, &st, 0) != p) {} SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }
    if (!stat("/etc/autorun", &s)) { int p = fork(), st; if (!p) { setsid(); char *a[] = {"/bin/sh", "/etc/autorun", 0}; sleep_ms(5); execve(a[0], a, environ); exit(127); } urgent(p); while (waitpid(-1, &st, 0) != p) {} dprintf(1, "autorun: exit %d\n", st >> 8 & 255); SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }   // used by tools/vmrun.sh
    for (;;) { u64 t = now_ns(); int p = spawn("/bin/desk"), st; urgent(p); while (waitpid(-1, &st, 0) != p) {} if (now_ns() - t < 1000000000) sleep_ms(1000); }
}
