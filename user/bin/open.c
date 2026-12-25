// open FILE-OR-ADDRESS: with the right application. Web addresses go to the browser, `browser=` in /root/.config/desk or else Firefox. Linux programs call it as xdg-open.
#include "../lib/gui.h"
int main(int c, char **v) {
    if (c == 3 && !strcmp(v[1], "-b") && *v[2] == '/') { static char l[2100]; snprintf(l, sizeof l, "file://%s", v[2]); v[1] = l; c = 2; goto web; }     // a file for the browser
    if (c != 2) { dprintf(2, "usage: open FILE-OR-ADDRESS\n"); return 2; } const char *u = v[1]; if (!strncmp(u, "file://", 7)) u += 7; else if (!strncmp(u, "http://", 7) || !strncmp(u, "https://", 8)) web: {
        u = v[1];
        for (const char *p = u; *p; p++) if (((u8)*p <= 32 && *u != 'f') || *p == 127) return 1; struct stat s; char b[200]; conf_get("browser", b, sizeof b); if (!*b) strlcpy(b, "/usr/bin/firefox", sizeof b);
        if (stat(b, &s)) { setenv("CONGOS_URL", u); char *a[] = {"term", "sh", "-c", "echo No web browser yet. Installing Firefox, then it opens the page.; install firefox && open \"$CONGOS_URL\"; exec sh", 0}; return launch(a) < 0; }
        char *a[] = {"wayrun", b, (char *)u, 0}; int r = launch(a); int d = desk_connect(); if (d >= 0) { msg m = {.type = M_RAISE}; strlcpy(m.s, strstr(b, "firefox") ? "Firefox" : "", 64); desk_send(d, &m, -1); sleep_ms(50); close(d); } return r < 0; }       // one that is already open comes to the front
    if (!open_path(u)) { dprintf(2, "open: cannot open %s\n", u); return 1; } return 0;
}
