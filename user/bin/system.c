// system: tries out a changed CongOS and goes back to the built-in one. The built-in one is never changed.
#include "../lib/next.h"
static bool copy(const char *from, const char *to) { u64 n; char *d = read_file(from, &n); if (!d) { dprintf(2, "system: cannot read %s\n", from); return false; } int f = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0644); bool ok = f >= 0; for (u64 at = 0; ok && at < n;) { s64 r = write(f, d + at, n - at); ok = r > 0; at += ok ? r : 0; } if (f >= 0) { ok = ok && !SC(74, f, 0, 0, 0, 0, 0); close(f); } free(d); if (!ok) dprintf(2, "system: cannot write %s\n", to); return ok; }
static _Noreturn void restart(void) { SC(162, 0, 0, 0, 0, 0, 0); SC(169, 0, 0, 0x1234567, 0, 0, 0); exit(1); }
int main(int c, char **v) {
    struct stat s; bool have = !stat(NEXT "kernel", &s);
    if (c == 4 && !strcmp(v[1], "try")) {
        u64 n; char *k = read_file(v[2], &n); bool elf = k && n > 64 && !memcmp(k, "\177ELF", 4); free(k); if (!elf) { dprintf(2, "system: %s is not a kernel\n", v[2]); return 1; } mkdir("/boot", 0755); mkdir("/boot/next", 0755); unlink(NEXT "tries");       // without it, a half-copied system never starts
        if (!copy(v[2], NEXT "kernel") || !copy(v[3], NEXT "initrd") || !next_set(0)) return 1; printf("Restarting into the new system. If it fails twice, the built-in one stays.\n"); sleep_ms(1000); if (is_next()) restart(); return next_start() != 0; }
    if (c == 2 && !strcmp(v[1], "back")) { if (!have) { printf("The built-in system is already the only one.\n"); return 0; } next_set(9); printf("Restarting into the built-in system.\n"); sleep_ms(1000); restart(); }
    if (c == 2 && !strcmp(v[1], "start")) return next_start() != 0;
    if (c == 1) { int t = have ? next_tries() : 0; printf("Running: %s\n", is_next() ? "the changed system" : "the built-in system"); if (have) printf("Changed system: %s\n", t == 0 ? "works, starts by itself" : t < 2 ? "being tried" : "switched off (it failed, or you went back)"); return 0; }
    dprintf(2, "usage: system                      which system is running\n       system try KERNEL INITRD    start a changed system\n       system back                 return to the built-in system\n"); return 2;
}
