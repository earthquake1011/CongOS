// git: always there, but not part of the system image. The first use installs the real one from the signed Alpine Linux archive; from then on this only hands over to it.
#include "../lib/u.h"
#define REAL "/usr/bin/git"
#define DONE "/usr/share/installed/git"                              // appears when every file is in place
#define LOCK "/run/git.lock"                                         // a link that names the process which installs: made in one step, and one left behind by a killed process is noticed
static bool ready(void) { struct stat s; return !stat(DONE, &s) && !stat(REAL, &s); }
static int get(void) {
    dprintf(2, "Git is not here yet. Installing it, then your command runs.\n"); int p = fork(), st = 0; if (p < 0) return 1;
    if (!p) { int n = open("/dev/null", O_RDONLY, 0); dup2(n, 0); dup2(2, 1); char *a[] = {"install", "git", 0}; execve("/bin/install", a, environ); exit(127); }      // input and output belong to the command that follows
    waitpid(p, &st, 0); return st; }
int main(int c, char **v) {
    char me[16], b[16]; snprintf(me, sizeof me, "%d", getpid());
    while (!ready()) {
        if (symlink(me, LOCK) < 0) { s64 n = readlink(LOCK, b, sizeof b - 1); if (n > 0) { b[n] = 0; if (kill(strtol(b, 0, 10), 0) < 0) unlink(LOCK); } sleep_ms(100); continue; }
        int bad = ready() ? 0 : get(); unlink(LOCK); if (bad || !ready()) { dprintf(2, "git: could not be installed; is there a network connection?\n"); return 127; } }
    int e = execve(REAL, v, environ); dprintf(2, "git: %s: %s\n", REAL, strerr(e)); return 126;
}
