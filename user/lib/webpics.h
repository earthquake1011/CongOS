// Pictures for the wallpaper from Wikimedia Commons: landscapes that its members voted the best, free to use. Everything runs in child processes that report through a pipe.
#pragma once
#include "tls.h"
struct webpic { char url[700], name[130]; int n; };                  // n: which one, -1 when it failed
static bool web_sink(void *f, const void *d, u64 n, u64 done, s64 tot) { (void)done; (void)tot; for (const u8 *p = d; n;) { s64 w = write(*(int *)f, p, n); if (w <= 0) return false; p += w; n -= w; } return true; }
static bool web_file(const char *url, const char *path) { char err[200], part[400]; snprintf(part, sizeof part, "%s.part", path); int f = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (f < 0) return false; bool ok = http_get(url, web_sink, &f, err, sizeof err) == 200; close(f); if (ok) ok = rename(part, path) >= 0; else unlink(part); return ok; }
static void web_name(const char *t, const char *end, char *o, int cap) {  // "File:A lake.jpg", with \u escapes, becomes a name for a file
    int k = 0; if (!strncmp(t, "File:", 5)) t += 5; const char *dot = end; while (dot > t && *dot != '.') dot--; if (dot == t) dot = end;
    while (t < dot && k < cap - 5) { u32 c = (u8)*t++; if (c == '\\' && *t == 'u') { char h[5] = {0}; memcpy(h, t + 1, 4); c = strtol(h, 0, 16); t += 5; k += utf8_put(o + k, c >= 0xd800 && c < 0xe000 ? '_' : c); continue; } if (c == '\\' && *t) c = *t++; o[k++] = c < 32 || strchr("/:\"\\", c) ? '_' : c; } o[k] = 0; }
#define COMMONS "https://commons.wikimedia.org/w/api.php?action=query&format=json&"
static int web_list(int want, int *kid) {                            // starts it; each picture arrives as a struct webpic, its small version in /tmp/.wall/N.jpg
    int p[2]; if (pipe2(p, O_CLOEXEC) < 0) return -1; if ((*kid = fork())) { close(p[1]); return p[0]; }
    char err[200], *u = malloc(4096); struct webpic w = {.n = -1}; u64 seed; SC(318, &seed, 8, 0, 0, 0, 0); mkdir("/tmp/.wall", 0700); static int id[600]; int n = 0, got = 0;
    snprintf(u, 4096, COMMONS "list=categorymembers&cmtype=file&cmprop=ids&cmlimit=500&cmtitle=Category:Featured_pictures_of_%s", seed % 5 ? "landscapes" : "mountains"); char *t = http_text(u, 0, err, sizeof err); for (char *q = t; q && (q = strstr(q, "\"pageid\":")) && n < 600; q += 9) id[n++] = strtol(q + 9, 0, 10);
    int o = snprintf(u, 4096, COMMONS "prop=imageinfo&iiprop=url%%7Csize&iiurlwidth=330&pageids="); for (int i = 0; i < 50 && n; i++) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; int k = (seed >> 33) % n; o += snprintf(u + o, 4096 - o, "%s%d", i ? "%7C" : "", id[k]); id[k] = id[--n]; } t = t && o > 200 ? http_text(u, 0, err, sizeof err) : 0;
    for (char *q = t; q && got < want && (q = strstr(q, "\"title\":\""));) {
        q += 9; char *e = strchr(q, '"'), *next = strstr(q, "\"title\":\""), *a = strstr(q, "\"width\":"), *b = strstr(q, "\"height\":"), *l = strstr(q, "\"thumburl\":\""); if (!e || !a || !b || !l || (next && l > next)) continue; s64 W = strtol(a + 8, 0, 10), H = strtol(b + 9, 0, 10); if (W < 1920 || H < 1080 || W * 10 < H * 13 || W * 10 > H * 24) continue;      // must fill a wide screen
        l += 12; char *z = l; while (*z && *z != '"' && *z != '?') z++; if (z - l > 690) continue; snprintf(w.url, sizeof w.url, "%.*s", (int)(z - l), l); memset(w.name, 0, sizeof w.name); web_name(q, e, w.name, sizeof w.name); char f[40]; snprintf(f, 40, "/tmp/.wall/%d.jpg", got); if (!web_file(w.url, f)) continue; w.n = got++; if (write(p[1], &w, sizeof w) != sizeof w) exit(0); }
    if (!got) { w.n = -1; write(p[1], &w, sizeof w); } exit(0);
}
static int web_take(const struct webpic *w, int wide, char *path, int cap) { // downloads it in screen size to D: Pictures; the pipe says 1 or 0
    mkdir("/D/Pictures", 0755); snprintf(path, cap, "/D/Pictures/%s.jpg", *w->name ? w->name : "Landscape"); int p[2]; if (pipe2(p, O_CLOEXEC) < 0) return -1; if (fork()) { close(p[1]); return p[0]; }
    char u[720], *k = strstr(w->url, "/330px-"); u8 ok = 0; if (k) { snprintf(u, sizeof u, "%.*s/%dpx-%s", (int)(k - w->url), w->url, wide > 1920 ? 3840 : 1920, k + 7); ok = web_file(u, path); if (!ok && wide > 1920) { snprintf(u, sizeof u, "%.*s/1920px-%s", (int)(k - w->url), w->url, k + 7); ok = web_file(u, path); } } write(p[1], &ok, 1); exit(0);
}
