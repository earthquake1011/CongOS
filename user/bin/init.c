// First process: runs the self-test when asked to, then keeps the desktop alive and reaps orphans.
#include "../lib/next.h"
static void urgent(int pid) { SC(141, 0, pid, -20, 0, 0, 0); }        // the desktop runs before everything else
static int spawn(char *path) { int p = fork(); if (!p) { setsid(); char *a[] = {path, 0}; int e = execve(path, a, environ); dprintf(2, "init: %s: %s\n", path, strerr(e)); exit(127); } return p; }
int main(void) {
    next_start();                                                     // an improved system on the disk takes over here
    struct stat s; if (!stat("/etc/selftest", &s)) { int p = spawn("/bin/systest"), st; while (waitpid(-1, &st, 0) != p) {} SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }
    if (!stat("/etc/autorun", &s)) { int p = fork(), st; if (!p) { setsid(); char *a[] = {"/bin/sh", "/etc/autorun", 0}; sleep_ms(5); execve(a[0], a, environ); exit(127); } urgent(p); while (waitpid(-1, &st, 0) != p) {} dprintf(1, "autorun: exit %d\n", st >> 8 & 255); SC(169, 0, 0, 0x4321fedc, 0, 0, 0); }   // used by tools/vmrun.sh
    if (!fork()) { const char *log = is_next() ? "/root/.log/changed" : "/root/.log/boot"; char old[40]; snprintf(old, sizeof old, "%s.previous", log); mkdir("/root/.log", 0755); rename(log, old); for (int i = 0; i < 46; i++) { u64 n; char *t = read_file("/dev/kmsg", &n); int f = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (t && f >= 0) write(f, t, n); if (f >= 0) { SC(74, f, 0, 0, 0, 0, 0); close(f); } free(t); sleep_ms(i < 6 ? 300 : i < 11 ? 2000 : 30000); } exit(0); }   // on the disk at once, so that a failed start on real hardware can be studied afterwards; a changed system has a log of its own
    if (!fork()) { setsid(); char *a[] = {"/bin/wifi", "auto", 0}; execve(a[0], a, environ); exit(127); }
    for (;;) { u64 t = now_ns(); int p = spawn("/bin/desk"), st; urgent(p); static bool told; if (!told && is_next()) { told = true; if (!fork()) { sleep_ms(20000); if (!kill(p, 0)) next_set(0); exit(0); } }      // 20 seconds with a working desktop: this system is good
        while (waitpid(-1, &st, 0) != p) {} if (now_ns() - t < 1000000000) sleep_ms(1000); }
}
