// libsndio.so for programs made for Linux, Firefox above all: the part of the sndio interface they use, on top of CongOS's /dev/dsp. Playback only.
// Interface after sndio.h, Copyright (c) 2008 Alexandre Ratchov, ISC licence. Built by tools/mkpackages.sh; the C library comes from the program itself.
typedef unsigned u32; typedef unsigned long size_t; struct pollfd { int fd; short events, revents; };
int open(const char *, int, ...); int close(int); int ioctl(int, int, ...); long write(int, const void *, size_t); void *calloc(size_t, size_t); void free(void *); int *__errno_location(void);
struct sio_par { u32 bits, bps, sig, le, msb, rchan, pchan, rate, bufsz, xrun, round, appbufsz; int pad[3]; u32 magic; };
struct sio_hdl { int fd, eof, on; struct sio_par p; void (*move)(void *, int); void *arg; long written, played; };
void sio_initpar(struct sio_par *p) { unsigned char *b = (void *)p; for (size_t i = 0; i < sizeof *p; i++) b[i] = 0xff; }
struct sio_hdl *sio_open(const char *name, u32 mode, int nbio) {
    (void)name; if (mode != 1) return 0; int fd = open("/dev/dsp", 1 | 02000000 | (nbio ? 04000 : 0)); if (fd < 0) return 0; struct sio_hdl *h = calloc(1, sizeof *h); if (!h) { close(fd); return 0; }
    h->fd = fd; h->p = (struct sio_par){ .bits = 16, .bps = 2, .sig = 1, .le = 1, .msb = 1, .rchan = 2, .pchan = 2, .rate = 48000, .bufsz = 2048, .round = 512, .appbufsz = 2048 }; return h;
}
int sio_stop(struct sio_hdl *h) { if (h->on) ioctl(h->fd, 0x5001, 0); h->on = 0; return 1; }     // plays what was written
int sio_flush(struct sio_hdl *h) { if (h->on) ioctl(h->fd, 0x5000, 0); h->on = 0; return 1; }
void sio_close(struct sio_hdl *h) { if (!h) return; sio_flush(h); close(h->fd); free(h); }
int sio_setpar(struct sio_hdl *h, struct sio_par *p) {               // -1 means "you choose"
    if (h->on) return 0; struct sio_par *o = &h->p; u32 no = ~0u; if (p->bits != no) o->bits = p->bits > 24 ? 32 : p->bits > 16 ? 24 : 16; o->bps = o->bits > 16 ? 4 : 2; o->msb = o->bits != 24;
    if (p->pchan != no) o->pchan = p->pchan < 1 ? 1 : p->pchan > 8 ? 8 : p->pchan; if (p->rate != no) o->rate = p->rate < 4000 ? 4000 : p->rate > 192000 ? 192000 : p->rate;
    u32 b = p->appbufsz != no ? p->appbufsz : p->bufsz != no ? p->bufsz : 2048; b = (b + 511) & ~511u; o->bufsz = o->appbufsz = b < 2048 ? 2048 : b > 16384 ? 16384 : b; o->round = 512; o->xrun = 0;
    int f = o->bits == 16 ? 0x10 : o->bits == 24 ? 0x8000 : 0x1000, c = o->pchan, r = o->rate, n = o->bufsz / 512 << 16 | 9; for (u32 k = o->pchan * o->bps; k > 1; k >>= 1) n++; return ioctl(h->fd, (int)0xc0045005, &f) >= 0 && ioctl(h->fd, (int)0xc0045006, &c) >= 0 && ioctl(h->fd, (int)0xc0045002, &r) >= 0 && ioctl(h->fd, (int)0xc004500a, &n) >= 0;
}
int sio_getpar(struct sio_hdl *h, struct sio_par *p) { *p = h->p; return 1; }
void sio_onmove(struct sio_hdl *h, void (*fn)(void *, int), void *arg) { h->move = fn; h->arg = arg; }
int sio_start(struct sio_hdl *h) { h->on = 1; h->written = h->played = 0; return 1; }
int sio_eof(struct sio_hdl *h) { return h->eof; }
size_t sio_write(struct sio_hdl *h, const void *b, size_t n) { u32 fr = h->p.pchan * h->p.bps; n -= n % fr; if (!n) return 0; long r = write(h->fd, b, n); if (r < 0) { int e = *__errno_location(); if (e != 11 && e != 4) h->eof = 1; return 0; } h->written += r / fr; return r; }
size_t sio_read(struct sio_hdl *h, void *b, size_t n) { (void)b; (void)n; h->eof = 1; return 0; }
int sio_nfds(struct sio_hdl *h) { (void)h; return 1; }
int sio_pollfd(struct sio_hdl *h, struct pollfd *p, int events) { p->fd = h->fd; p->events = events & 4; p->revents = 0; return 1; }
int sio_revents(struct sio_hdl *h, struct pollfd *p) {
    int d = 0; if (h->on && ioctl(h->fd, (int)0x80045017, &d) >= 0) { long at = h->written - d / (int)(h->p.pchan * h->p.bps); if (at > h->played) { int k = at - h->played; h->played = at; if (h->move) h->move(h->arg, k); } }
    if (p->revents & 0x18) { h->eof = 1; return 0x10; } return p->revents & 4;
}
int sio_setvol(struct sio_hdl *h, u32 v) { (void)h; (void)v; return 0; } int sio_onvol(struct sio_hdl *h, void (*fn)(void *, u32), void *a) { (void)h; (void)fn; (void)a; return 0; }
