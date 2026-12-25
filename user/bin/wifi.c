// wifi: lists the networks, joins and forgets them. `wifi auto` runs in the background from the start and joins remembered networks.
#include "../lib/wifi.h"
#define OFF "/run/wifi.off"               // exists after the user disconnected on purpose
static struct wifi w;
static void password(char *p, int cap) { u8 t[64], o[64]; bool tty = ioctl(0, 0x5401, t) >= 0; memcpy(o, t, 64); if (tty) { t[12] &= ~8; ioctl(0, 0x5402, t); } dprintf(1, "Password: "); int n = 0; char c; while (read(0, &c, 1) == 1 && c != '\n') if (n < cap - 1) p[n++] = c; p[n] = 0; if (tty) ioctl(0, 0x5402, o); dprintf(1, "\n"); }
static bool busy(void) { return !strcmp(w.state, "connecting") || !strcmp(w.state, "scanning") || !strcmp(w.state, "starting"); }
static _Noreturn void stay_connected(void) {
    char bad[33] = ""; u64 scanned = now_ns(); struct stat s; for (;; sleep_ms(!strcmp(w.state, "connected") ? 15000 : 3000)) {
        wifi_look(&w); if (!w.there) exit(0); if (busy() || !strcmp(w.state, "connected") || !stat(OFF, &s)) continue; bool failed = !strcmp(w.state, "failed"); if (failed && !strcmp(w.problem, "wrong password")) strlcpy(bad, w.name, sizeof bad);
        int k = -1; for (int i = 0; i < w.n && k < 0; i++) if (w.net[i].saved && w.net[i].ok && strcmp(w.net[i].name, bad)) k = i;
        char p[64]; if (k >= 0 && (!failed || strcmp(w.net[k].name, w.name)) && wifi_saved(w.net[k].name, p, sizeof p)) { wifi_join(w.net[k].name, p); memset(p, 0, sizeof p); }
        else if (!failed && !stat(WIFI_SAVED, &s) && now_ns() - scanned > 60000000000) { scanned = now_ns(); wifi_ask("scan"); } }
}
int main(int c, char **v) {
    if (c > 1 && !strcmp(v[1], "auto")) stay_connected(); wifi_look(&w); if (!w.there) { dprintf(2, "wifi: no Wi-Fi adapter that CongOS supports\n"); return 1; }
    if (c == 1) { printf("%s%s%s%s%s\n", w.state, *w.name ? ": " : "", w.name, *w.problem ? ", " : "", w.problem); for (int i = 0; i < w.n; i++) { struct wifi_net *n = &w.net[i]; printf("%c %.*s%.*s  %-4s  channel %3d  %s%s\n", !strcmp(n->name, w.name) ? '*' : ' ', wifi_bars(n->dbm), "||||", 4 - wifi_bars(n->dbm), "....", n->sec, n->ch, n->name, n->saved ? "  (remembered)" : ""); } return 0; }
    if (!strcmp(v[1], "scan")) return !wifi_ask("scan"); if (!strcmp(v[1], "leave")) { close(open(OFF, O_WRONLY | O_CREAT, 0600)); return !wifi_ask("leave"); } if (c == 3 && !strcmp(v[1], "forget")) { wifi_save(v[2], 0); return 0; }
    if (c == 3 && !strcmp(v[1], "join")) {
        char p[64] = ""; if (!wifi_saved(v[2], p, sizeof p)) password(p, sizeof p); unlink(OFF); if (!wifi_join(v[2], p)) { dprintf(2, "wifi: the name or the password is too long\n"); return 1; }
        for (int i = 0; i < 100; i++) { sleep_ms(300); wifi_look(&w); if (!strcmp(w.state, "connected")) { wifi_save(v[2], p); printf("connected to %s\n", v[2]); return 0; } if (!strcmp(w.state, "failed")) break; } dprintf(2, "wifi: %s\n", *w.problem ? w.problem : "no answer"); return 1; }
    dprintf(2, "usage: wifi [join NAME | leave | forget NAME | scan]\n"); return 2;
}
