// The improved system next to the built-in one. /boot/next holds its kernel and initrd; `tries` counts the starts since it last proved itself.
// The built-in system always starts first and hands over, unless the other one failed twice in a row.
#pragma once
#include "u.h"
#define NEXT "/boot/next/"
static bool is_next(void) { char *t = read_file("/proc/cmdline", 0); bool y = t && strstr(t, "generation=1"); free(t); return y; }
static int next_tries(void) { char *t = read_file(NEXT "tries", 0); int n = t && *t >= '0' && *t <= '9' ? *t - '0' : 9; free(t); return n; }     // unreadable counts as failed
static bool next_set(int n) { int f = open(NEXT "tries.new", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return false; dprintf(f, "%d\n", n); SC(74, f, 0, 0, 0, 0, 0); close(f); return !rename(NEXT "tries.new", NEXT "tries"); }
static int next_start(void) {                                        // returns only if it cannot start
    struct stat s; if (is_next() || stat(NEXT "kernel", &s) || stat(NEXT "initrd", &s) || next_tries() >= 2 || !next_set(next_tries() + 1)) return 0;
    int k = open(NEXT "kernel", O_RDONLY, 0), i = open(NEXT "initrd", O_RDONLY, 0); int e = SC(320, k, i, 0, 0, 0, 0); close(k); close(i); next_set(9); dprintf(2, "the new system cannot start: %s\n", strerr(e)); return e;
}
