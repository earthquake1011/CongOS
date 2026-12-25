// Wi-Fi for programs: what /dev/wifi reports, and the remembered networks. The passwords are in a file only the system can read, but not encrypted.
#pragma once
#pragma clang diagnostic ignored "-Wunused-function"     // not every program needs all of it
#include "u.h"
#define WIFI_SAVED "/root/.wifi"               // not in /root/.config: web pages in Firefox may read that folder
struct wifi_net { int dbm, ch; bool ok, saved; char sec[8], name[33]; };
struct wifi { bool there; char state[12], name[33], problem[80]; int n; struct wifi_net net[64]; };
static int wifi_num(const char *p) { int v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0'; return v; }
#ifdef FAKEWIFI                           // `make FAKEWIFI=1`: made-up networks, to look at the windows in a virtual machine
static char *wifi_text(void) {
    char *c = read_file("/run/wifi.cmd", 0), *t = calloc(1, 1024), *n = c && !strncmp(c, "join\n", 5) ? c + 5 : 0, *p = n ? strchr(n, '\n') : 0; if (p) *p++ = 0;
    snprintf(t, 1024, "state %s\n%s%s%s%snet -48 6 WPA2 1 Nhà mình\nnet -61 36 WPA2 1 Office 5G\nnet -70 11 open 0 Quán cà phê\nnet -78 1 WPA3 0 New router\nnet -88 13 WPA2 1 A network with a very long name 32\n", !n ? "idle" : p && strstr(p, "wrong") ? "failed" : "connected", n ? "name " : "", n ? n : "", n ? "\n" : "", n && p && strstr(p, "wrong") ? "problem wrong password\n" : ""); free(c); return t;
}
static bool wifi_ask(const char *s) { if (!strcmp(s, "scan")) return true; int f = open("/run/wifi.cmd", O_WRONLY | O_CREAT | O_TRUNC, 0600); if (f < 0) return false; bool ok = write(f, s, strlen(s)) > 0; close(f); return ok; }
#else
static char *wifi_text(void) { return read_file("/dev/wifi", 0); }
static bool wifi_ask(const char *s) { int f = open("/dev/wifi", O_WRONLY, 0); if (f < 0) return false; bool ok = write(f, s, strlen(s)) > 0; close(f); return ok; }
#endif
static bool wifi_saved(const char *name, char *pass, int cap) {      // pass may be 0
    char *t = read_file(WIFI_SAVED, 0); int n = strlen(name); bool got = false; for (char *l = t; l && *l && !got;) { char *e = strchr(l, '\n'); if (e) *e = 0; if (!strncmp(l, name, n) && l[n] == '\t') { got = true; if (pass) strlcpy(pass, l + n + 1, cap); } if (!e) break; l = e + 1; } free(t); return got;
}
static void wifi_save(const char *name, const char *pass) {          // pass 0: forget the network
    char *t = read_file(WIFI_SAVED, 0); int f = open(WIFI_SAVED ".new", O_WRONLY | O_CREAT | O_TRUNC, 0600), n = strlen(name); if (f < 0) { free(t); return; }
    for (char *l = t; l && *l;) { char *e = strchr(l, '\n'); if (e) *e = 0; if (strncmp(l, name, n) || l[n] != '\t') dprintf(f, "%s\n", l); if (!e) break; l = e + 1; } if (pass) dprintf(f, "%s\t%s\n", name, pass); SC(74, f, 0, 0, 0, 0, 0); close(f); rename(WIFI_SAVED ".new", WIFI_SAVED); free(t);
}
static bool wifi_join(const char *name, const char *pass) { char b[128]; snprintf(b, sizeof b, "join\n%s\n%s\n", name, pass); bool ok = wifi_ask(b); memset(b, 0, sizeof b); return ok; }
static void wifi_look(struct wifi *w) {                              // one entry per name, the strongest first
    memset(w, 0, sizeof *w); char *t = wifi_text(); w->there = t != 0; for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n'); if (e) *e = 0; if (!strncmp(l, "state ", 6)) strlcpy(w->state, l + 6, sizeof w->state); if (!strncmp(l, "name ", 5)) strlcpy(w->name, l + 5, sizeof w->name); if (!strncmp(l, "problem ", 8)) strlcpy(w->problem, l + 8, sizeof w->problem);
        if (!strncmp(l, "net ", 4) && w->n < 64) { struct wifi_net *n = &w->net[w->n]; char *f[5]; int k = 0; for (char *p = l + 4; k < 5; k++) { f[k] = p; if (k < 4) { p = strchr(p, ' '); if (!p) break; *p++ = 0; } }
            if (k == 5) { n->dbm = -wifi_num(f[0] + 1); n->ch = wifi_num(f[1]); strlcpy(n->sec, f[2], sizeof n->sec); n->ok = *f[3] == '1'; strlcpy(n->name, f[4], sizeof n->name); int i = 0; while (i < w->n && strcmp(w->net[i].name, n->name)) i++; if (i == w->n) { n->saved = wifi_saved(n->name, 0, 0); w->n++; } } }
        if (!e) break; l = e + 1; } free(t);
}
static int wifi_bars(int dbm) { return dbm > -60 ? 4 : dbm > -70 ? 3 : dbm > -80 ? 2 : 1; }
