// install NAME: gets a program from the signed CongOS catalogue. See packages/README.md for the format.
#include "../lib/tls.h"
#define PUBKEY "cd5209b6ccdacce68b693dbfd4fde44abfbcd52471c3f995434cd7bb5bb68735"
#define REPO "https://raw.githubusercontent.com/earthquake1011/CongOS/main/packages/"
#define DB "/usr/share/installed"
static char err[400]; static _Noreturn void die(const char *f, ...) { va_list a; va_start(a, f); char b[600]; vsnprintf(b, sizeof b, f, a); va_end(a); flush(); dprintf(2, "\r\033[Kinstall: %s\n", b); exit(1); }
static void unhex(u8 *o, const char *s, int n) { for (int i = 0; i < n; i++) { int v = 0; for (int j = 0; j < 2; j++) { int c = s[i * 2 + j]; v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10); } o[i] = v; } }
static bool hexok(const char *s, int n) { for (int i = 0; i < n; i++) if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false; return true; }
// Catalogue: one block per package, "key value" lines, blank line between blocks.
static char *cat; static char *field(char *blk, const char *k, char *o, int cap) { int l = strlen(k); for (char *p = blk; *p && *p != '\n';) { char *e = strchr(p, '\n'); int n = e ? e - p : (int)strlen(p); if (n > l && !strncmp(p, k, l) && p[l] == ' ') { snprintf(o, cap, "%.*s", n - l - 1, p + l + 1); return o; } if (!e) break; p = e + 1; } *o = 0; return 0; }
static char *find(const char *name) { char b[64]; for (char *p = cat; p && *p;) { while (*p == '\n') p++; if (!*p) break; if (field(p, "name", b, 64) && !strcmp(b, name)) return p; p = strstr(p, "\n\n"); } return 0; }
static void load_catalogue(void) {
    u64 n = 0, sn = 0; const char *dir = getenv("CONGOS_REPO"); char u[300]; if (!dir) dir = REPO; snprintf(u, sizeof u, "%scatalogue", dir); if (!(cat = http_text(u, &n, err, sizeof err))) die("%s", err); snprintf(u, sizeof u, "%scatalogue.sig", dir); char *s = http_text(u, &sn, err, sizeof err); if (!s) die("%s", err);
    u8 pk[32], sg[64]; unhex(pk, PUBKEY, 32); if (sn < 128 || !hexok(s, 128)) die("the catalogue signature is unreadable"); unhex(sg, s, 64); if (!ed25519_verify(pk, cat, n, sg)) die("the catalogue is not signed by CongOS; nothing was installed"); free(s);
    char v[32]; char *old = read_file("/usr/share/catalogue.serial", 0); s64 now = field(cat, "serial", v, 32) ? strtol(v, 0, 10) : 0; if (old && strtol(old, 0, 10) > now) die("the server offers an older catalogue than before; refusing it"); mkdir("/usr/share", 0755); int f = open("/usr/share/catalogue.serial", O_WRONLY | O_CREAT | O_TRUNC, 0644); dprintf(f, "%ld\n", now); close(f);
    cat = strstr(cat, "\n\n"); if (!cat) die("the catalogue is empty");
}
struct dl { int fd; sha256 h; u64 t0, last; const char *name; };
static bool sink(void *x, const void *d, u64 n, u64 done, s64 tot) {
    struct dl *k = x; sha256_add(&k->h, d, n); for (const u8 *p = d; n;) { s64 w = write(k->fd, p, n); if (w <= 0) { snprintf(err, sizeof err, "cannot save the download: %s", strerr(w)); return false; } p += w; n -= w; }
    u64 now = now_ns(); if (now - k->last > 80000000 || (s64)done == tot) { k->last = now; u64 mb = done * 1000 / MAX((now - k->t0) / 1000, 1) / 1000; int bar = tot > 0 ? done * 24 / tot : 0; char b[100] = ""; for (int i = 0; i < 24; i++) strlcat(b, i < bar ? "█" : "░", 100); if (tot > 0) dprintf(2, "\r%s %s %lu/%lu MB  %lu MB/s\033[K", k->name, b, done >> 20, (u64)tot >> 20, mb); else dprintf(2, "\r%s %lu MB\033[K", k->name, done >> 20); } return true;
}
static void download(const char *name, const char *url, const char *sum, const char *file, int mode) {      // the file appears under its name only when the checksum is right
    char part[600]; snprintf(part, sizeof part, "%s.part", file); struct dl k = {.name = name, .t0 = now_ns()}; if (strlen(sum) != 64 || !hexok(sum, 64)) die("%s: bad checksum in the catalogue", name); if ((k.fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, mode)) < 0) die("%s: %s", part, strerr(k.fd));
    sha256_init(&k.h); int r = http_get(url, sink, &k, err, sizeof err); close(k.fd); if (r != 200) { unlink(part); die("%s: %s", name, err); } u8 h[32], w[32]; sha256_end(&k.h, h); unhex(w, sum, 32); if (memcmp(h, w, 32)) { unlink(part); die("%s: the download does not match its checksum; it was deleted", name); } chmod(part, mode); if ((r = rename(part, file)) < 0) die("%s: %s", file, strerr(r)); dprintf(2, "\n");
}
static void mkdirs(const char *p) { char b[600]; strlcpy(b, p, sizeof b); for (char *s = b + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(b, 0755); *s = '/'; } }
static void unpack(const char *name, const char *file, int list) {   // ustar inside gzip; paths are checked, nothing may leave the root or go through links
    u64 n; u8 *z = (u8 *)read_file(file, &n); s64 inflate(const u8 *, u64, u8 *, u64); if (!z || n < 20 || z[0] != 0x1f || z[1] != 0x8b || z[3] & ~8) die("%s: not a package", name); u64 o = 10; if (z[3] & 8) while (o < n && z[o++]) {} u32 size; memcpy(&size, z + n - 4, 4); if (size > 1u << 30) die("%s: package too large", name); u8 *t = malloc(size + 1024); if (inflate(z + o, n - o - 8, t, size) != (s64)size) die("%s: damaged package", name); free(z);
    for (u8 *h = t; h + 512 <= t + size && *h;) { char p[300], q[320]; snprintf(p, sizeof p, "%.155s%s%.100s", h[345] ? (char *)h + 345 : "", h[345] ? "/" : "", h); char num[13]; memcpy(num, h + 124, 12); num[12] = 0; u64 len = strtol(num, 0, 8); memcpy(num, h + 100, 8); num[8] = 0; int mode = strtol(num, 0, 8) & 0777; char *s = p; while (*s == '.' && s[1] == '/') s += 2; int l = strlen(s); if (h + 512 + len > t + size) die("%s: damaged package", name);
        if (*s == '/' || !strncmp(s, "..", 2) || strstr(s, "/..")) die("%s: unsafe path in the package", name); snprintf(q, sizeof q, "/%s", s); if (*s && h[156] == '5') { if (l && q[l] == '/') q[l] = 0; mkdirs(q); mkdir(q, 0755); } else if (*s && (h[156] == '0' || !h[156] || h[156] == '2')) { mkdirs(q); unlink(q); int r; if (h[156] == '2') { char tg[101]; snprintf(tg, 101, "%.100s", h + 157); r = symlink(tg, q); } else { r = open(q, O_WRONLY | O_CREAT | O_EXCL, mode); if (r >= 0) { s64 w = write(r, h + 512, len); close(r); r = w == (s64)len ? 0 : -28; } } if (r < 0) die("%s: %s", q, strerr(r)); dprintf(list, "%s\n", q); }
        h += 512 + ((len + 511) & ~511ull); }
    free(t);
}
static bool json(const char *j, const char *obj, const char *key, char *o, int cap) { char k[80]; snprintf(k, 80, "\"%s\"", obj); const char *p = strstr(j, k), *e; if (!p || !(p = strchr(p, '{')) || !(e = strchr(p, '}'))) return false; snprintf(k, 80, "\"%s\"", key); p = strstr(p, k); if (!p || p > e || !(p = strchr(p, ':'))) return false; p++; while (*p == ' ' || *p == '"') p++; int n = 0; while (p < e && *p != '"' && *p != ',' && *p != '\n' && n < cap - 1) o[n++] = *p++; o[n] = 0; return n; }
static bool installed(const char *n, char *ver, int cap) { char p[200]; snprintf(p, sizeof p, DB "/%s", n); char *t = read_file(p, 0); if (!t) return false; char *e = strchr(t, '\n'); if (e) *e = 0; strlcpy(ver, t, cap); free(t); return true; }
static void get_one(const char *name, int depth, bool force) {
    char v[80], have[80], x[600], kind[32], url[600]; char *b = find(name); if (!b) die("there is no package called \"%s\"; try: install -l", name); if (depth > 5) die("dependency loop at %s", name); field(b, "version", v, 80); field(b, "kind", kind, 32); char deps[300]; if (field(b, "needs", deps, 300)) for (char *p = deps; *p;) { char *e = strchr(p, ' '); if (e) *e = 0; if (*p) get_one(p, depth + 1, false); if (!e) break; p = e + 1; }
    char listp[200]; snprintf(listp, sizeof listp, DB "/%s", name); mkdir("/usr/share", 0755); mkdir(DB, 0755); char base[300], sum[80] = ""; field(b, "url", base, 300);
    if (!strcmp(kind, "claude")) {                                  // the vendor publishes a version number and a manifest with checksums over HTTPS
        snprintf(url, sizeof url, "%s/latest", base); char *t = http_text(url, 0, err, sizeof err); if (!t) die("%s", err); for (char *p = t; *p; p++) if (*p == '\n' || *p == '\r') *p = 0; if (!*t || strlen(t) > 40) die("%s: unexpected version answer", name); for (char *p = t; *p; p++) if (!((*p >= '0' && *p <= '9') || *p == '.' || *p == '-' || (*p >= 'a' && *p <= 'z'))) die("%s: unexpected version answer", name); strlcpy(v, t, 80); if (installed(name, have, 80) && !strcmp(have, v) && !force) { printf("%s %s is already installed\n", name, v); return; }
        snprintf(url, sizeof url, "%s/%s/manifest.json", base, v); char *m = http_text(url, 0, err, sizeof err); if (!m) die("%s", err); char plat[64]; field(b, "platform", plat, 64); if (!json(m, plat, "checksum", sum, 80)) die("%s: no build for this system", name); snprintf(url, sizeof url, "%s/%s/%s/claude", base, v, plat); char dst[200]; field(b, "file", dst, 200); mkdirs(dst); download(name, url, sum, dst, 0755);
        int f = open(listp, O_WRONLY | O_CREAT | O_TRUNC, 0644); dprintf(f, "%s\n%s\n", v, dst); if (field(b, "link", x, 600)) { mkdirs(x); unlink(x); symlink(dst, x); dprintf(f, "%s\n", x); } close(f);
    } else {
        if (installed(name, have, 80) && !strcmp(have, v) && !force) { if (!depth) printf("%s %s is already installed\n", name, v); return; } field(b, "sha256", sum, 80); char tmp[200]; snprintf(tmp, sizeof tmp, "/tmp/%s.tar.gz", name); download(name, base, sum, tmp, 0644); int f = open(listp, O_WRONLY | O_CREAT | O_TRUNC, 0644); dprintf(f, "%s\n", v); unpack(name, tmp, f); close(f); unlink(tmp);
    }
    SC(162, 0, 0, 0, 0, 0, 0); printf("\033[32m✔\033[0m %s %s installed\n", name, v); flush();
}
int main(int n, char **v) {
    bool force = false; int i = 1; if (n > 1 && !strcmp(v[1], "-f")) { force = true; i++; }
    if (n < 2) { dprintf(2, "usage: install NAME...     install or update programs\n       install -l          list what is available\n       install -r NAME     remove a program\n"); return 2; }
    if (!strcmp(v[1], "-r")) { for (i = 2; i < n; i++) { char p[200]; if (strchr(v[i], '/')) die("bad name"); snprintf(p, sizeof p, DB "/%s", v[i]); char *t = read_file(p, 0); if (!t) die("%s is not installed", v[i]); char *l = strchr(t, '\n'); while (l && *++l) { char *e = strchr(l, '\n'); if (e) *e = 0; unlink(l); l = e; } unlink(p); printf("%s removed\n", v[i]); } return 0; }
    load_catalogue(); if (!strcmp(v[1], "-l")) { for (char *p = cat; p && *p; p = strstr(p, "\n\n")) { while (*p == '\n') p++; if (!*p) break; char a[80], d[200], h[80]; field(p, "name", a, 80); field(p, "about", d, 200); bool in = installed(a, h, 80); printf("%s%-14s\033[0m %s%s%s\n", in ? "\033[32m" : "\033[1m", a, d, in ? "  — installed " : "", in ? h : ""); } return 0; }
    for (; i < n; i++) get_one(v[i], 0, force); return 0;
}
