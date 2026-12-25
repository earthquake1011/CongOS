#pragma once
#include "crypto.h"
typedef struct tls tls;
tls *tls_open(const char *host, int port, char *err, int errcap);   // TLS 1.3 with a verified certificate, or NULL and a message
s64 tls_read(tls *, void *, u64); int tls_write(tls *, const void *, u64); void tls_close(tls *);     // read: 0 = clean end, negative = error or cut connection
// HTTP. The sink gets the body in pieces and returns false to stop. total is -1 when unknown.
typedef bool (*http_sink)(void *ctx, const void *d, u64 n, u64 done, s64 total);
int http_get(const char *url, http_sink, void *ctx, char *err, int errcap);     // status code, or negative with a message; follows redirects, continues after a cut connection
void http_close(void);                                              // drops the connection kept for the next request; needed before a fork
char *http_text(const char *url, u64 *len, char *err, int errcap);  // small documents, malloc'd; NULL on failure
bool x509_check(u8 *const *certs, const int *lens, int n, const char *host, u64 now, char *err, int errcap);  // certs[0] is the server's own
typedef struct { const u8 *p; int n; } blob; typedef struct { blob tbs, issuer, subject, spki, sig, san, oid; int alg, hash; bool rsa; int bits; blob key, exp; s64 from, to; bool ca, badcrit, noserver; int pathlen, usage; } cert;
bool x509_parse(const u8 *d, int n, cert *);
