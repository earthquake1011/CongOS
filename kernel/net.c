// Ethernet, ARP, IPv4, ICMP, UDP, DHCP client and TCP, plus the AF_INET side of the socket calls.
#include "net.h"
#define CLAMP_RTO(x) MIN(MAX((x), 200000000ull), 60000000000ull)
#define CLAMP_BL(b) MIN(MAX((int)(b), 1), 4096)
struct iov { u8 *base; u64 len; };
struct netif *netifs; static struct { u32 ip; u8 mac[6]; u64 at; bool ok; } arp[32]; static struct pend { struct pend *next; struct netif *nif; u32 ip, len; u64 at; u8 d[]; } *pends;
static const u8 bcast[6] = {255, 255, 255, 255, 255, 255}; static u16 ipid;
static u32 sum(const void *d, u32 n, u32 s) { const u8 *p = d; u64 t = s; while (n >= 8) { u64 v; __builtin_memcpy(&v, p, 8); t += (u32)v; t += v >> 32; p += 8; n -= 8; } while (n > 1) { t += p[0] | p[1] << 8; p += 2; n -= 2; } if (n) t += *p; while (t >> 16) t = (t & 0xffff) + (t >> 16); return t; }
static void eth(struct netif *n, const u8 *mac, u16 type, u8 *f, u32 len) { memcpy(f, mac, 6); memcpy(f + 6, n->mac, 6); f[12] = type >> 8; f[13] = type; n->txb += len + 14; n->txp++; n->send(n, f, len + 14); }
static void arp_send(struct netif *n, int op, u32 ip, const u8 *mac) { u8 f[60] = {0}; static const u8 h[] = {0, 1, 8, 0, 6, 4, 0}; memcpy(f + 14, h, 7); f[21] = op; memcpy(f + 22, n->mac, 6); memcpy(f + 28, &n->ip, 4); if (op == 2) memcpy(f + 32, mac, 6); memcpy(f + 38, &ip, 4); eth(n, op == 1 ? bcast : mac, 0x806, f, 46); }
static void arp_learn(u32 ip, const u8 *mac) {
    int k = 0; for (int i = 0; i < 32; i++) { if (arp[i].ip == ip) { k = i; break; } if (arp[i].at < arp[k].at) k = i; } arp[k].ip = ip; memcpy(arp[k].mac, mac, 6); arp[k].at = now_ns(); arp[k].ok = true;
    for (struct pend **p = &pends; *p;) if ((*p)->ip == ip) { struct pend *q = *p; *p = q->next; eth(q->nif, mac, 0x800, q->d, q->len); kfree(q); } else p = &(*p)->next;
}
static struct netif *route(u32 dst, u32 *hop) { struct netif *g = 0; for (struct netif *n = netifs; n; n = n->next) if (n->up && n->ip) { if (!((dst ^ n->ip) & n->mask)) { *hop = dst; return n; } if (n->gw && !g) g = n; } if (g) *hop = g->gw; return g; }
static void ip_rx(struct netif *, u8 *p, u32 len); static struct lo { struct lo *next; u32 len; u8 d[]; } *loq, **lot = &loq; static struct thread *lothread;
static int ip_out(struct netif *n, u32 src, u32 dst, u8 proto, u8 *f, u32 len) {        // f has 34 bytes of headroom before the payload
    u8 *p = f + 14; u32 hop = dst, tot = len + 20; p[0] = 0x45; p[1] = 0; p[2] = tot >> 8; p[3] = tot; ipid++; p[4] = ipid >> 8; p[5] = ipid; p[6] = 0x40; p[7] = 0; p[8] = 64; p[9] = proto; p[10] = p[11] = 0; memcpy(p + 12, &src, 4); memcpy(p + 16, &dst, 4); u16 c = ~sum(p, 20, 0); memcpy(p + 10, &c, 2);
    bool local = (dst & 255) == 127; for (struct netif *i = netifs; i; i = i->next) local |= i->ip == dst; if (local) { struct lo *l = kmalloc(sizeof *l + tot); l->next = 0; l->len = tot; memcpy(l->d, p, tot); *lot = l; lot = &l->next; thread_wake(lothread); return 0; }
    if (dst == ~0u) { eth(n, bcast, 0x800, f, tot); return 0; } if (!n || dst != hop) n = route(dst, &hop); else { struct netif *r = route(dst, &hop); if (r) n = r; } if (!n) return -ENETUNREACH;
    for (int i = 0; i < 32; i++) if (arp[i].ip == hop && arp[i].ok) { if (now_ns() - arp[i].at > 60000000000ull) { arp_send(n, 1, hop, 0); arp[i].at = now_ns() - 50000000000ull; } eth(n, arp[i].mac, 0x800, f, tot); return 0; }
    struct pend *q = kmalloc(sizeof *q + tot + 14); q->nif = n; q->ip = hop; q->len = tot; q->at = now_ns(); memcpy(q->d, f, tot + 14); q->next = pends; pends = q; arp_send(n, 1, hop, 0); return 0;
}
// --- sockets
enum { CLOSED, LISTEN, SYN_SENT, SYN_RCVD, ESTAB, FIN1, FIN2, CLOSING, TIME_WAIT, CLOSE_WAIT, LAST_ACK };
struct seg { struct seg *next; u32 seq, len; u8 d[]; };
struct dgram { struct dgram *next; u32 ip, len; u16 port; u8 d[]; };
#define TXB (1u << 20)
#define RXB (4u << 20)
struct sock {
    struct sock *next; int type, state, refs; bool fd, icmp, cut; u32 lip, rip; u16 lport, rport; struct evq q; int err; bool shutw, shutr, fin, rfin, reuse, nodelay, keep;
    struct dgram *dg, **dgt; u32 dgq;
    u8 *tx, *rx; u32 una, nxt, wnd, wl1, iss, rcv, txlen, txcap, txhead, rxcap, rxr, rxlen, adv; u8 sws, rws; u16 mss; u32 cwnd, ssth, dup, recover; bool rec; u64 srtt, rttv, rto, rtx, rttat, acktm, pers; u32 rttseq; bool timing; int tries; struct seg *ooo; u32 oooq; int unacked;
    struct sock *par, *acc, *accn; int backlog, nacc;
};
static struct sock *socks; static struct thread *netth; static u16 eph = 0;
static bool lt(u32 a, u32 b) { return (s32)(a - b) < 0; }
static void sput(struct sock *s) { if (--s->refs) return; while (s->dg) { struct dgram *d = s->dg; s->dg = d->next; kfree(d); } while (s->ooo) { struct seg *g = s->ooo; s->ooo = g->next; kfree(g); } kfree(s->tx); kfree(s->rx); kfree(s); }
static void unlist(struct sock *s) { for (struct sock **p = &socks; *p; p = &(*p)->next) if (*p == s) { *p = s->next; sput(s); return; } }
static u16 pickport(int type) { if (!eph) { rng_bytes(&eph, 2); } for (;;) { eph = 32768 + (eph + 1) % 28000; bool used = false; for (struct sock *s = socks; s; s = s->next) used |= s->type == type && s->lport == bs16(eph); if (!used) return bs16(eph); } }
static struct sock *snew(int type) { struct sock *s = kzalloc(sizeof *s); s->type = type; s->refs = 2; s->dgt = &s->dg; s->next = socks; socks = s; s->mss = 1460; s->rto = 1000000000; return s; }   // one reference for the list, one for the descriptor
static int udp_out(struct netif *n, u32 src, u16 sp, u32 dst, u16 dp, const u8 *d, u32 len) { if (len > 1472) return -EMSGSIZE; u8 f[1520]; u8 *u = f + 34; memcpy(u, &sp, 2); memcpy(u + 2, &dp, 2); u16 l = bs16(len + 8); memcpy(u + 4, &l, 2); u[6] = u[7] = 0; memcpy(u + 8, d, len); u32 s = sum(&src, 4, 0); s = sum(&dst, 4, s) + 0x1100 + l; u16 c = ~sum(u, len + 8, s); if (!c) c = 0xffff; memcpy(u + 6, &c, 2); return ip_out(n, src, dst, 17, f, len + 8); }
// --- TCP
static void tcp_send(struct sock *s, u8 fl, u32 seq, const u8 *d, u32 len, bool opt) {
    u8 f[1600]; u8 *t = f + 34; u32 o = 20; memcpy(t, &s->lport, 2); memcpy(t + 2, &s->rport, 2); u32 v = bs32(seq); memcpy(t + 4, &v, 4); v = fl & 16 ? bs32(s->rcv) : 0; memcpy(t + 8, &v, 4);
    u32 w = s->rxcap - s->rxlen; s->adv = s->rcv + w; w = opt ? MIN(w, 65535) : MIN(w >> s->rws, 65535); t[14] = w >> 8; t[15] = w; t[16] = t[17] = t[18] = t[19] = 0; if (opt) { static const u8 op[] = {2, 4, 5, 0xb4, 1, 3, 3, 7}; memcpy(t + 20, op, 8); o = 28; } t[12] = o / 4 << 4; t[13] = fl;
    if (d && len) { u32 a = MIN(len, s->txcap - (u32)(d - s->tx)); memcpy(t + o, d, a); memcpy(t + o + a, s->tx, len - a); } u32 c = sum(&s->lip, 4, 0); c = sum(&s->rip, 4, c) + 0x0600 + bs16(o + len); u16 k = ~sum(t, o + len, c); memcpy(t + 16, &k, 2); s->acktm = 0; s->unacked = 0; ip_out(0, s->lip, s->rip, 6, f, o + len);
}
static void arm(struct sock *s) { s->rtx = now_ns() + s->rto; }
static void tcp_push(struct sock *s) {
    if (s->state != ESTAB && s->state != CLOSE_WAIT && s->state != FIN1 && s->state != LAST_ACK && s->state != CLOSING) return;
    u32 win = MIN(s->wnd, s->cwnd);
    for (;;) { u32 off = s->nxt - s->una; if (off >= s->txlen + 0u) break; u32 n = MIN(s->txlen - off, s->mss); if (off + n > win) { if (win > off && (s->wnd <= off + s->mss)) n = win - off; else break; } if (n < s->mss && off && !s->nodelay && off + n == s->txlen && !s->shutw) break;
        if (!s->timing) { s->timing = true; s->rttseq = s->nxt + n; s->rttat = now_ns(); } tcp_send(s, 16 | (off + n == s->txlen ? 8 : 0), s->nxt, s->tx + (s->txhead + off) % s->txcap, n, false); if (!s->rtx) arm(s); s->nxt += n; }
    if (s->shutw && !s->fin && s->nxt - s->una == s->txlen) { s->fin = true; tcp_send(s, 17, s->nxt, 0, 0, false); s->nxt++; if (!s->rtx) arm(s); s->state = s->state == CLOSE_WAIT ? LAST_ACK : FIN1; }
    if (!s->wnd && s->txlen && s->nxt == s->una && !s->rtx) { arm(s); }
}
static void tcp_die(struct sock *s, int err) { s->state = CLOSED; s->err = err; s->rtx = s->acktm = 0; ev_wake(&s->q); unlist(s); }
static void rst(u32 lip, u32 rip, u16 lp, u16 rp, u32 seq, u32 ack, bool ha) { struct sock t = {.lip = lip, .rip = rip, .lport = lp, .rport = rp, .rcv = ack}; tcp_send(&t, ha ? 20 : 4, seq, 0, 0, false); }
static void opts(struct sock *s, u8 *t, u32 h) { s->sws = 0; bool ws = false; for (u32 i = 20; i < h && t[i];) { if (t[i] == 1) { i++; continue; } if (i + 1 >= h || t[i + 1] < 2) break; if (t[i] == 2) s->mss = MIN(1460, MAX(t[i + 2] << 8 | t[i + 3], 200)); if (t[i] == 3) { s->sws = MIN(t[i + 2], 14); ws = true; } i += t[i + 1]; } s->rws = ws ? 7 : 0; if (!ws) { s->rxcap = MIN(s->rxcap, 65535); } }
static void bufs(struct sock *s) { s->tx = kmalloc(TXB); s->rx = kmalloc(RXB); s->txcap = TXB; s->rxcap = RXB; rng_bytes(&s->iss, 4); s->una = s->nxt = s->iss; s->cwnd = 10 * 1460; s->ssth = 1 << 30; }
static void rxput(struct sock *s, const u8 *d, u32 n) { u32 w = (s->rxr + s->rxlen) % RXB, a = MIN(n, RXB - w); memcpy(s->rx + w, d, a); memcpy(s->rx, d + a, n - a); s->rxlen += n; s->rcv += n; }
static void tcp_rx(u32 src, u32 dst, u8 *t, u32 len) {
    if (len < 20) return;
    u32 c = sum(&src, 4, 0); c = sum(&dst, 4, c) + 0x0600 + bs16(len); if (sum(t, len, c) != 0xffff) return;
    u16 sp, dp; memcpy(&sp, t, 2); memcpy(&dp, t + 2, 2); u32 seq, ack; memcpy(&seq, t + 4, 4); seq = bs32(seq); memcpy(&ack, t + 8, 4); ack = bs32(ack); u32 h = (t[12] >> 4) * 4; u8 fl = t[13]; if (h < 20 || h > len) return; u8 *d = t + h; u32 n = len - h, win = t[14] << 8 | t[15];
    struct sock *s = 0, *l = 0; for (struct sock *k = socks; k; k = k->next) if (k->type == 1 && k->lport == dp && k->state) { if (k->state == LISTEN) { if (!k->lip || k->lip == dst) l = k; } else if (k->rport == sp && k->rip == src && k->lip == dst) { s = k; break; } }
    if (!s) {
        if (l && (fl & 0x17) == 2 && l->nacc < l->backlog) { s = snew(1); s->refs = 1; s->par = l; l->nacc++; s->lip = dst; s->rip = src; s->lport = dp; s->rport = sp; bufs(s); opts(s, t, h); s->rcv = seq + 1; s->wnd = win; s->state = SYN_RCVD; s->nodelay = l->nodelay; tcp_send(s, 18, s->iss, 0, 0, true); s->nxt++; arm(s); return; }
        if (!(fl & 4)) rst(dst, src, dp, sp, fl & 16 ? ack : 0, seq + n + (fl >> 1 & 1) + (fl & 1), !(fl & 16)); return;
    }
    if (s->state == SYN_SENT) {
        if (fl & 16 && ack != s->nxt) { if (!(fl & 4)) rst(dst, src, dp, sp, ack, 0, false); return; } if (fl & 4) { if (fl & 16) tcp_die(s, ECONNREFUSED); return; } if ((fl & 18) != 18) return;
        opts(s, t, h); s->rcv = seq + 1; s->una = ack; s->wnd = win; s->wl1 = seq; s->state = ESTAB; s->rtx = 0; s->tries = 0; if (s->timing) { s->timing = false; u64 r = now_ns() - s->rttat; s->srtt = r; s->rttv = r / 2; s->rto = MAX(r * 3, 200000000); } tcp_send(s, 16, s->nxt, 0, 0, false); ev_wake(&s->q); tcp_push(s); return;
    }
    u32 rw = s->rxcap - s->rxlen; if (fl & 4) { if (seq == s->rcv || (!lt(seq, s->rcv) && lt(seq, s->rcv + rw))) { struct sock *p = s->par; if (p && s->state == SYN_RCVD) p->nacc--; tcp_die(s, s->state == TIME_WAIT ? 0 : ECONNRESET); } return; }
    if (fl & 2) { if (s->state == SYN_RCVD && seq + 1 == s->rcv) tcp_send(s, 18, s->iss, 0, 0, true); else tcp_send(s, 16, s->nxt, 0, 0, false); return; } if (!(fl & 16)) return;
    if (s->state == SYN_RCVD) { if (ack != s->nxt) { rst(dst, src, dp, sp, ack, 0, false); return; } s->state = ESTAB; s->una = ack; s->rtx = 0; s->tries = 0; struct sock *p = s->par; if (!p || p->state != LISTEN) { rst(dst, src, dp, sp, ack, 0, false); tcp_die(s, 0); return; } s->refs++; struct sock **q = &p->acc; while (*q) q = &(*q)->accn; *q = s; ev_wake(&p->q); }
    win <<= s->sws; u32 fly = s->nxt - s->una;
    if (lt(s->una, ack) && !lt(s->nxt, ack)) {
        u32 a = ack - s->una, dat = MIN(a, s->txlen); s->txhead = (s->txhead + dat) % s->txcap; s->txlen -= dat; s->una = ack; s->tries = 0; if (s->timing && !lt(ack, s->rttseq)) { s->timing = false; u64 r = now_ns() - s->rttat; if (!s->srtt) { s->srtt = r; s->rttv = r / 2; } else { u64 e = r > s->srtt ? r - s->srtt : s->srtt - r; s->rttv = (s->rttv * 3 + e) / 4; s->srtt = (s->srtt * 7 + r) / 8; } } s->rto = CLAMP_RTO(s->srtt + 4 * s->rttv);
        if (s->rec) { if (!lt(ack, s->recover)) { s->rec = false; s->cwnd = s->ssth; } else { tcp_send(s, 16, s->una, s->tx + s->txhead, MIN(s->txlen, s->mss), false); s->cwnd = MAX(s->cwnd - a, s->mss) + s->mss; } } else if (s->cwnd < s->ssth) s->cwnd += MIN(a, 2u * s->mss); else s->cwnd += MAX((u64)s->mss * s->mss / s->cwnd, 1); s->cwnd = MIN(s->cwnd, TXB); s->dup = 0;
        if (s->una == s->nxt) s->rtx = 0; else arm(s); if (dat) ev_wake(&s->q); if (s->fin && ack == s->nxt) { if (s->state == FIN1) s->state = FIN2; else if (s->state == CLOSING) s->state = TIME_WAIT; else if (s->state == LAST_ACK) { tcp_die(s, 0); return; } if (s->state == TIME_WAIT || (s->state == FIN2 && !s->fd)) { s->rtx = now_ns() + 10000000000ull; } }
    } else if (ack == s->una && !n && fly && win == s->wnd && !(fl & 1)) { if (++s->dup == 3 && !s->rec) { s->rec = true; s->recover = s->nxt; s->ssth = MAX(fly / 2, 2u * s->mss); s->cwnd = s->ssth + 3 * s->mss; s->timing = false; if (s->txlen) tcp_send(s, 16, s->una, s->tx + s->txhead, MIN(s->txlen, s->mss), false); arm(s); } else if (s->dup > 3) s->cwnd += s->mss; }
    if (lt(s->wl1, seq) || s->wl1 == seq || !lt(seq, s->wl1)) { if (!s->wnd && win && s->rtx && s->nxt == s->una) s->rtx = 0; s->wnd = win; s->wl1 = seq; }
    bool fin = fl & 1, ackn = false; 
    if (n || fin) {
        if (lt(seq, s->rcv)) { u32 cut = s->rcv - seq; if (cut >= n + fin) { if (n || !s->rfin || 1) tcp_send(s, 16, s->nxt, 0, 0, false); goto out; } if (cut > n) cut = n; d += cut; n -= cut; seq = s->rcv; ackn = true; }
        if (seq == s->rcv && !s->rfin) { n = MIN(n, s->rxcap - s->rxlen); if (s->shutr && !s->fd) { s->rcv += n; } else rxput(s, d, n); if (seq + n != seq + (len - h) && fin && n < len - h) fin = false; while (s->ooo && !lt(s->rcv, s->ooo->seq)) { struct seg *g = s->ooo; u32 cut = s->rcv - g->seq; if (cut < g->len) rxput(s, g->d + cut, MIN(g->len - cut, s->rxcap - s->rxlen)); s->oooq -= g->len; s->ooo = g->next; kfree(g); ackn = true; } if (s->ooo) ackn = true;
            if (fin) { s->rcv++; s->rfin = true; ackn = true; if (s->state == ESTAB) s->state = CLOSE_WAIT; else if (s->state == FIN1) s->state = CLOSING; else if (s->state == FIN2) { s->state = TIME_WAIT; s->rtx = now_ns() + 10000000000ull; } } if (n || fin) ev_wake(&s->q); if (++s->unacked >= 2 || ackn) tcp_send(s, 16, s->nxt, 0, 0, false); else if (!s->acktm) s->acktm = now_ns() + 40000000; }
        else { if (n && lt(seq, s->rcv + s->rxcap - s->rxlen) && s->oooq + n < RXB / 2) { struct seg **p = &s->ooo; while (*p && lt((*p)->seq, seq)) p = &(*p)->next; if (!*p || (*p)->seq != seq) { struct seg *g = kmalloc(sizeof *g + n); g->seq = seq; g->len = n; memcpy(g->d, d, n); g->next = *p; *p = g; s->oooq += n; } } tcp_send(s, 16, s->nxt, 0, 0, false); }
    }
out: tcp_push(s); thread_wake(netth);
}
static void tcp_timer(struct sock *s, u64 now) {
    if (s->acktm && s->acktm <= now) tcp_send(s, 16, s->nxt, 0, 0, false);
    if (!s->rtx || s->rtx > now) return;
    if (s->state == TIME_WAIT || s->state == FIN2) { tcp_die(s, 0); return; } if (++s->tries > (s->state == SYN_SENT ? 5 : 10)) { if (s->par && s->state == SYN_RCVD) s->par->nacc--; tcp_die(s, ETIMEDOUT); return; }
    s->rto = MIN(s->rto * 2, 60000000000ull); s->timing = false; arm(s); if (s->state == SYN_SENT) { tcp_send(s, 2, s->iss, 0, 0, true); return; } if (s->state == SYN_RCVD) { tcp_send(s, 18, s->iss, 0, 0, true); return; }
    if (!s->wnd && s->txlen) { tcp_send(s, 16, s->una, s->tx + s->txhead, 1, false); if (s->nxt == s->una) s->nxt++; if (s->tries > 5) s->tries = 5; return; }
    s->ssth = MAX((s->nxt - s->una) / 2, 2u * s->mss); s->cwnd = s->mss; s->rec = false; s->dup = 0; if (s->fin) { s->fin = false; if (s->state == FIN1 || s->state == CLOSING) s->state = s->state == FIN1 ? ESTAB : CLOSE_WAIT; if (s->state == LAST_ACK) s->state = CLOSE_WAIT; } s->nxt = s->una; tcp_push(s);
}
// --- DHCP: one small state machine per interface, driven by the network thread
static struct { struct netif *n; int st; u32 xid, srv, ip; u64 at; int tries; } dh[4];
static void dhcp_send(int i, int type) { u8 m[300] = {1, 1, 6, 0}; memcpy(m + 4, &dh[i].xid, 4); m[10] = 0x80; memcpy(m + 28, dh[i].n->mac, 6); static const u8 ck[] = {99, 130, 83, 99, 53, 1}; memcpy(m + 236, ck, 6); int o = 242; m[o++] = type; if (type == 3) { m[o++] = 50; m[o++] = 4; memcpy(m + o, &dh[i].ip, 4); o += 4; m[o++] = 54; m[o++] = 4; memcpy(m + o, &dh[i].srv, 4); o += 4; } m[o++] = 55; m[o++] = 3; m[o++] = 1; m[o++] = 3; m[o++] = 6; m[o++] = 12; m[o++] = 6; memcpy(m + o, "congos", 6); o += 6; m[o++] = 255; udp_out(dh[i].n, 0, bs16(68), ~0u, bs16(67), m, 300); }
static void dhcp_rx(struct netif *n, u8 *m, u32 len) {
    int i = 0; while (i < 4 && dh[i].n != n) i++; if (i == 4 || len < 241 || m[0] != 2 || memcmp(m + 4, &dh[i].xid, 4)) return; u32 ip, mask = 0, gw = 0, dns = 0, srv = 0, lease = 3600; int type = 0; memcpy(&ip, m + 16, 4);
    for (u32 o = 240; o + 1 < len && m[o] != 255;) { if (!m[o]) { o++; continue; } u8 l = m[o + 1], *v = m + o + 2; if (o + 2 + l > len) break; if (m[o] == 53) type = *v; if (l >= 4) { if (m[o] == 1) memcpy(&mask, v, 4); if (m[o] == 3) memcpy(&gw, v, 4); if (m[o] == 6) memcpy(&dns, v, 4); if (m[o] == 54) memcpy(&srv, v, 4); if (m[o] == 51) { memcpy(&lease, v, 4); lease = bs32(lease); } } o += 2 + l; }
    if (type == 2 && dh[i].st == 1) { dh[i].ip = ip; dh[i].srv = srv; dh[i].st = 2; dh[i].tries = 0; dh[i].at = now_ns() + 2000000000; dhcp_send(i, 3); }
    if (type == 5 && dh[i].st == 2) { bool same = n->ip == ip; n->ip = ip; n->mask = mask; n->gw = gw; n->dns = dns ? dns : gw; dh[i].st = 3; dh[i].at = now_ns() + MAX(lease / 2, 60) * 1000000000ull; u8 *a = (u8 *)&ip; if (!same) kprintf("net: %s is %u.%u.%u.%u\n", n->name, a[0], a[1], a[2], a[3]); struct node *f = path_lookup(root, "etc/resolv.conf", true); if (IS_ERR(f)) { struct node *d = path_lookup(root, "etc", true); f = node_new(d, "resolv.conf", S_REG | 0644); node_put(d); } f->vol = true; char b[64]; a = (u8 *)&n->dns; int l = snprintf(b, 64, "nameserver %u.%u.%u.%u\n", a[0], a[1], a[2], a[3]); node_truncate(f, 0); node_write(f, b, l, 0); node_put(f); arp_send(n, 1, gw, 0); }
    if (type == 6) { dh[i].st = 0; dh[i].at = now_ns(); }
}
void net_link(struct netif *n, bool up) { if (n->up == up) return; n->up = up; kprintf("net: %s link %s\n", n->name, up ? "up" : "down"); int i = 0; while (i < 4 && dh[i].n != n) i++; if (i == 4) { i = 0; while (i < 4 && dh[i].n) i++; if (i == 4) return; } dh[i].n = n; if (!up) n->ip = 0; dh[i].st = up ? 0 : 4; dh[i].tries = 0; dh[i].at = now_ns(); if (netth) thread_wake(netth); }
void net_register(struct netif *n) { struct netif **p = &netifs; while (*p) p = &(*p)->next; *p = n; }
static void worker(void *a) {
    for (;;) {
        u64 now = now_ns(), next = now + 1000000000; bool need = false;
        for (struct sock *s = socks, *x; s; s = x) { x = s->next; if (s->type == 1) tcp_timer(s, now); } for (struct sock *s = socks; s; s = s->next) { if (s->rtx) next = MIN(next, s->rtx), need = true; if (s->acktm) next = MIN(next, s->acktm), need = true; }
        for (int i = 0; i < 4; i++) if (dh[i].n && dh[i].st != 4) { if (dh[i].at <= now) { if (dh[i].st != 1 || dh[i].tries > 4) { dh[i].tries = dh[i].st == 1 ? dh[i].tries : 0; dh[i].st = 1; rng_bytes(&dh[i].xid, 4); } dh[i].at = now + (500000000ull << MIN(dh[i].tries, 5)); dh[i].tries++; dhcp_send(i, 1); } next = MIN(next, dh[i].at); need = true; }
        for (struct pend **p = &pends; *p;) if (now - (*p)->at > 3000000000ull) { struct pend *q = *p; *p = q->next; kfree(q); } else { if (now - (*p)->at > 900000000) arp_send((*p)->nif, 1, (*p)->ip, 0); p = &(*p)->next; } if (pends) need = true;
        u64 f = irq_save(); wait_on(0, need ? MAX(next, now + 1000000) : 0); irq_restore(f);
    }
}
static void loworker(void *a) { for (;;) { struct lo *l = loq; if (!l) { u64 f = irq_save(); if (!loq) wait_on(0, 0); irq_restore(f); continue; } loq = l->next; if (!loq) lot = &loq; ip_rx(0, l->d, l->len); kfree(l); } }
static void ip_rx(struct netif *n, u8 *p, u32 len) {
    if (len < 20 || p[0] >> 4 != 4) return; u32 h = (p[0] & 15) * 4, tot = p[2] << 8 | p[3], src, dst; if (h < 20 || tot < h || tot > len || (p[6] & 0x3f) | p[7] || sum(p, h, 0) != 0xffff) return; memcpy(&src, p + 12, 4); memcpy(&dst, p + 16, 4); u8 *d = p + h; len = tot - h; bool dhcp = p[9] == 17 && len > 8 && d[2] == 0 && d[3] == 68; if (n && !dhcp && dst != n->ip && dst != ~0u && dst != (n->ip | ~n->mask)) return;
    if (p[9] == 6) tcp_rx(src, dst, d, len);
    else if (p[9] == 17 && len >= 8) { u16 sp, dp; memcpy(&sp, d, 2); memcpy(&dp, d + 2, 2); u32 l = d[4] << 8 | d[5]; if (l < 8 || l > len) return; if (dhcp && n) { dhcp_rx(n, d + 8, l - 8); return; } for (struct sock *s = socks; s; s = s->next) if (s->type == 2 && !s->icmp && s->lport == dp && (!s->rip || (s->rip == src && s->rport == sp))) { if (s->dgq > 1 << 20) return; struct dgram *g = kmalloc(sizeof *g + l - 8); g->next = 0; g->ip = src; g->port = sp; g->len = l - 8; memcpy(g->d, d + 8, l - 8); *s->dgt = g; s->dgt = &g->next; s->dgq += g->len; ev_wake(&s->q); return; } }
    else if (p[9] == 1 && len >= 8) { if (d[0] == 8 && len < 1480) { u8 f[1520]; memcpy(f + 34, d, len); f[34] = 0; f[36] = f[37] = 0; u16 c = ~sum(f + 34, len, 0); memcpy(f + 36, &c, 2); ip_out(n, dst, src, 1, f, len); } else if (d[0] == 0) for (struct sock *s = socks; s; s = s->next) if (s->icmp && !memcmp(&s->lport, d + 4, 2)) { struct dgram *g = kmalloc(sizeof *g + len); g->next = 0; g->ip = src; g->port = 0; g->len = len; memcpy(g->d, d, len); *s->dgt = g; s->dgt = &g->next; s->dgq += len; ev_wake(&s->q); } }
}
void net_rx(struct netif *n, const u8 *f, u32 len) {
    n->rxb += len; n->rxp++;
    if (len < 34) return; u16 t = f[12] << 8 | f[13];
    if (t == 0x800) { ip_rx(n, (u8 *)f + 14, len - 14); return; } if (t != 0x806 || len < 42) return; u32 sip, tip; memcpy(&sip, f + 28, 4); memcpy(&tip, f + 38, 4); if (n->ip && tip == n->ip) { arp_learn(sip, f + 22); if (f[21] == 1) arp_send(n, 2, sip, f + 22); }
}
// --- socket calls
static s64 in_send(struct file *f, const u8 *b, u64 n, u32 ip, u16 port, u32 fl) {      // fl: 0x40 do not wait, 0x4000 no SIGPIPE
    struct sock *s = f->priv; bool nb = fl & 0x40 || f->flags & O_NONBLOCK;
    if (s->type == 2) { if (!ip) { ip = s->rip; port = s->rport; } if (!ip) return -EDESTADDRREQ; u32 hop; struct netif *r = route(ip, &hop); u32 src = s->lip ? s->lip : (ip & 255) == 127 ? ip : r ? r->ip : 0; if (!src) return -ENETUNREACH; if (!s->lport) s->lport = pickport(2); if (s->icmp) { if (n < 8 || n > 1472) return -EINVAL; u8 k[1520]; memcpy(k + 34, b, n); memcpy(k + 38, &s->lport, 2); k[36] = k[37] = 0; u16 c = ~sum(k + 34, n, 0); memcpy(k + 36, &c, 2); s64 e = ip_out(r, src, ip, 1, k, n); return e < 0 ? e : (s64)n; } int e = udp_out(r, src, s->lport, ip, port, b, n); return e < 0 ? e : (s64)n; }
    u64 done = 0; while (done < n) { if (s->err) { int e = s->err; if (done) return done; s->err = 0; return -e; } if (s->shutw || (s->state != ESTAB && s->state != CLOSE_WAIT)) { if (s->state == SYN_SENT || s->state == SYN_RCVD) goto wait; if (done) return done; if (s->state == CLOSED && !s->tx) return -ENOTCONN; if (!(fl & 0x4000)) sig_send(PROC, SIGPIPE); return -EPIPE; }
        u32 room = s->txcap - s->txlen; if (!room) { wait: if (nb) return done ? (s64)done : -EAGAIN; int r = EV_WAIT(&s->q, s->err || s->shutw || (s->state != SYN_SENT && s->txcap - s->txlen > s->txcap / 4) || s->state == CLOSED); if (r) return done ? (s64)done : r; continue; }
        u32 c = MIN(room, n - done), w = (s->txhead + s->txlen) % s->txcap, a = MIN(c, s->txcap - w); memcpy(s->tx + w, b + done, a); memcpy(s->tx, b + done + a, c - a); s->txlen += c; done += c; bool idle = !s->rtx; tcp_push(s); if (idle) thread_wake(netth); } return done;
}
static s64 in_recv(struct file *f, u8 *b, u64 n, u32 *ip, u16 *port, bool nb, bool peek, bool all) {
    struct sock *s = f->priv; nb |= !!(f->flags & O_NONBLOCK);
    if (s->type == 2) { if (!s->dg) { if (s->shutr) return 0; if (nb) return -EAGAIN; int r = EV_WAIT(&s->q, s->dg || s->shutr); if (r) return r; if (!s->dg) return 0; } struct dgram *g = s->dg; u64 c = MIN(n, g->len); memcpy(b, g->d, c); if (ip) *ip = g->ip, *port = g->port; if (!peek) { s->dg = g->next; if (!s->dg) s->dgt = &s->dg; s->dgq -= g->len; kfree(g); } return c; }
    if (ip) *ip = s->rip, *port = s->rport; u64 done = 0; if (s->state == LISTEN || !s->rx) return -ENOTCONN;
    while (done < n) { if (!s->rxlen) { if (done && !all) break; if (s->err) { if (done) break; int e = s->err; s->err = 0; return -e; } if (s->rfin || s->shutr || s->state == CLOSED) break; if (nb) return done ? (s64)done : -EAGAIN; int r = EV_WAIT(&s->q, s->rxlen || s->err || s->rfin || s->shutr || s->state == CLOSED); if (r) return done ? (s64)done : r; continue; }
        u32 c = MIN(s->rxlen, n - done), a = MIN(c, RXB - s->rxr); memcpy(b + done, s->rx + s->rxr, a); memcpy(b + done + a, s->rx, c - a); if (peek) return c; s->rxr = (s->rxr + c) % RXB; s->rxlen -= c; done += c; if (s->state != CLOSED && s->rcv + (s->rxcap - s->rxlen) - s->adv >= s->rxcap / 4) tcp_send(s, 16, s->nxt, 0, 0, false); } return done;
}
static s64 so_read(struct file *f, void *b, u64 n, s64 *p) { return in_recv(f, b, n, 0, 0, false, false, false); } static s64 so_write(struct file *f, const void *b, u64 n, s64 *p) { return in_send(f, b, n, 0, 0, 0); }
static int so_poll(struct file *f, struct pollent *e) { struct sock *s = f->priv; ev_add(&s->q, e); if (s->type == 2) return (s->dg ? POLLIN : 0) | POLLOUT; if (s->state == LISTEN) return s->acc ? POLLIN : 0; int m = 0; if (s->rxlen || s->rfin || s->shutr) m |= POLLIN; if (s->rfin) m |= POLLRDHUP; if (s->err) m |= POLLERR | POLLIN | POLLOUT; if (s->state == CLOSED) return m | POLLHUP | POLLOUT; if ((s->state == ESTAB || s->state == CLOSE_WAIT) && !s->shutw && s->txlen < s->txcap * 3 / 4) m |= POLLOUT; return m; }
static void so_release(struct file *f) { struct sock *s = f->priv; s->fd = false; while (s->acc) { struct sock *c = s->acc; s->acc = c->accn; rst(c->lip, c->rip, c->lport, c->rport, c->nxt, 0, false); if (c->state) tcp_die(c, 0); sput(c); } for (struct sock *c = socks; c; c = c->next) if (c->par == s) c->par = 0;
    if (s->type == 1 && s->state > SYN_SENT && s->state != SYN_RCVD) { if (s->rxlen) { rst(s->lip, s->rip, s->lport, s->rport, s->nxt, 0, false); tcp_die(s, 0); } else { s->shutw = s->shutr = true; tcp_push(s); if (s->state == FIN2 && !s->rtx) s->rtx = now_ns() + 30000000000ull; thread_wake(netth); } } else unlist(s); sput(s); }
static s64 so_ioctl(struct file *f, u32 c, u64 a) { struct sock *s = f->priv; if (c == 0x541b) { if (!user_ok((void *)a, 4, true)) return -EFAULT; *(int *)a = s->type == 1 ? s->rxlen : s->dg ? s->dg->len : 0; return 0; } return -ENOTTY; }
static const struct fops so_ops = {.read = so_read, .write = so_write, .poll = so_poll, .release = so_release, .ioctl = so_ioctl};
static int mkfd(struct sock *s, u32 fl) { s->fd = true; return fd_install(file_new(&so_ops, s, O_RDWR | (fl & O_NONBLOCK)), fl & O_CLOEXEC, 0); }
struct sin { u16 fam, port; u32 ip; u64 z; };
static s64 getsin(u64 a, u64 l, struct sin *o) { if (l < 16 || !user_ok((void *)a, 16, false)) return -EFAULT; memcpy(o, (void *)a, 16); return o->fam == 2 ? 0 : -EAFNOSUPPORT; }
static s64 putsin(u64 a, u64 l, u32 ip, u16 port) { if (!a) return 0; if (!user_ok((void *)l, 4, true)) return -EFAULT; u32 n = *(volatile u32 *)l; n = MIN(n, 16u); if (!user_ok((void *)a, n, true)) return -EFAULT; struct sin s = {2, port, ip, 0}; memcpy((void *)a, &s, n); *(u32 *)l = 16; return 0; }
struct msg { u64 name; u32 nl, p; struct iov *iov; u64 n; u64 ctl, cl; int fl, p2; }; struct iov *iov_copy(u64, u64, struct iov *); void iov_free(struct iov *, struct iov *);
static s64 in_msg(struct file *f, struct msg *m, struct msg *u, bool w, u64 c) { struct sock *s = f->priv; struct sin sa; s64 e; sa.ip = 0; sa.port = 0; if (w && m->name && s->type == 2 && (e = getsin(m->name, m->nl, &sa))) return e; s64 t = 0; if (s->type == 2 && m->n > 1 && w) { u8 tmp[1500]; for (u64 i = 0; i < m->n; i++) { if (t + m->iov[i].len > 1472 || !user_ok(m->iov[i].base, m->iov[i].len, false)) return -EMSGSIZE; memcpy(tmp + t, m->iov[i].base, m->iov[i].len); t += m->iov[i].len; } return in_send(f, tmp, t, sa.ip, sa.port, c); } u32 ip = 0; u16 po = 0; for (u64 i = 0; i < m->n; i++) { if (!m->iov[i].len) continue; if (!user_ok(m->iov[i].base, m->iov[i].len, !w)) return -EFAULT; e = w ? in_send(f, m->iov[i].base, m->iov[i].len, sa.ip, sa.port, c) : in_recv(f, m->iov[i].base, m->iov[i].len, &ip, &po, (c & 0x40) || t, c & 2, false); if (e < 0) { if (!t) return e; break; } t += e; if ((u64)e < m->iov[i].len || s->type == 2) break; } if (!w) { if (m->name && m->nl >= 16 && user_ok((void *)m->name, 16, true)) { *(struct sin *)m->name = (struct sin){2, po, ip, 0}; u->nl = 16; } u->cl = 0; u->fl = 0; } return t; }        // m: the kernel's copy of u
s64 inet_syscall(int nr, struct regs *r, struct file *f) {
    u64 a = r->rdi, b = r->rsi, c = r->rdx, d = r->r10; struct sin sa; s64 e;
    if (nr == 41) { int t = b & 15; if (a != 2 || (t != 1 && t != 2)) return -EAFNOSUPPORT; struct sock *s = snew(t); s->cut = PROC->ns.net != NET_FIRST; if (t == 2 && c == 1) { s->icmp = true; s->lport = pickport(2); } return mkfd(s, b); }
    if (f->ops != &so_ops) return -ENOTSOCK; struct sock *s = f->priv;
    if (s->cut && nr != 48 && nr != 51 && nr < 54) return nr == 49 || nr == 50 ? -EADDRNOTAVAIL : -ENETUNREACH;                // made in a namespace without a network
    if (s->cut && nr > 55) return -EINVAL;
    switch (nr) {
    case 42: if (s->type == 2 && user_ok((void *)b, 2, false) && !*(u16 *)b) { s->rip = 0; s->rport = 0; return 0; } if ((e = getsin(b, c, &sa))) return e; if (s->type == 2) { u32 hop; struct netif *n = route(sa.ip, &hop); if (!n && (sa.ip & 255) != 127) return -ENETUNREACH; s->rip = sa.ip; s->rport = sa.port; if (!s->lip) s->lip = n ? n->ip : sa.ip; if (!s->lport) s->lport = pickport(2); return 0; }
        if (s->state == SYN_SENT) return -EALREADY; if (s->state != CLOSED || s->tx) { if (s->err) { e = s->err; s->err = 0; return -e; } return s->state == CLOSED ? -ECONNREFUSED : -EISCONN; } { if (!sa.ip) sa.ip = 0x0100007f; u32 hop; struct netif *n = route(sa.ip, &hop); if (!s->lip) s->lip = (sa.ip & 255) == 127 ? sa.ip : n ? n->ip : 0; if (!s->lip) return -ENETUNREACH; if (!s->lport) s->lport = pickport(1); s->rip = sa.ip; s->rport = sa.port; bufs(s); s->state = SYN_SENT; s->timing = true; s->rttat = now_ns(); tcp_send(s, 2, s->iss, 0, 0, true); s->nxt++; arm(s); thread_wake(netth); }
        if (f->flags & O_NONBLOCK) return -EINPROGRESS; e = EV_WAIT(&s->q, s->state != SYN_SENT); if (e) return -EINTR; if (s->err) { e = s->err; s->err = 0; return -e; } return 0;
    case 49: if ((e = getsin(b, c, &sa))) return e; for (struct sock *k = socks; k; k = k->next) if (k != s && k->type == s->type && k->lport == sa.port && sa.port && (k->state == LISTEN || (k->type == 2) || !s->reuse) && (!k->lip || !sa.ip || k->lip == sa.ip)) return -EADDRINUSE; s->lip = sa.ip; s->lport = sa.port ? sa.port : pickport(s->type); return 0;
    case 50: if (s->type != 1) return -EOPNOTSUPP; if (!s->lport) s->lport = pickport(1); s->backlog = CLAMP_BL(b); s->state = LISTEN; return 0;
    case 43: case 288: { if (s->state != LISTEN) return -EINVAL; if (!s->acc) { if (f->flags & O_NONBLOCK) return -EAGAIN; int q = EV_WAIT(&s->q, s->acc); if (q) return q; } struct sock *k = s->acc; s->acc = k->accn; k->accn = 0; k->par = 0; s->nacc--; putsin(b, c, k->rip, k->rport); return mkfd(k, nr == 288 ? d : 0); }
    case 44: { if (!user_ok((void *)b, c, false)) return -EFAULT; sa.ip = 0; sa.port = 0; if (r->r8 && s->type == 2 && (e = getsin(r->r8, r->r9, &sa))) return e; return in_send(f, (void *)b, c, sa.ip, sa.port, d); }
    case 45: { if (!user_ok((void *)b, c, true)) return -EFAULT; u32 ip = 0; u16 po = 0; e = in_recv(f, (void *)b, c, &ip, &po, d & 0x40, d & 2, d & 0x100); if (e >= 0 && r->r8) putsin(r->r8, r->r9, ip, po); return e; }
    case 46: case 47: if (!user_ok((void *)b, 56, true)) return -EFAULT; { struct msg m; memcpy(&m, (void *)b, 56); struct iov few[8], *v = iov_copy((u64)m.iov, m.n, few); if (IS_ERR(v)) return (s64)v; m.iov = v; e = in_msg(f, &m, (struct msg *)b, nr == 46, c); iov_free(v, few); return e; }
    case 48: if (s->type == 1 && s->state < ESTAB) return -ENOTCONN; if (b != 1) s->shutr = true; if (b) { s->shutw = true; tcp_push(s); thread_wake(netth); } ev_wake(&s->q); return 0;
    case 51: return putsin(b, c, s->lip, s->lport); case 52: if (!s->rip) return -ENOTCONN; return putsin(b, c, s->rip, s->rport);
    // options of UDP (17) are all about many packets in one call: a program that is told yes sends them in one piece, and they would be lost
    case 54: if (b == 17) return -ENOPROTOOPT; { int v = 0; if (d && user_ok((void *)d, 4, false)) v = *(int *)d; if (b == 6 && c == 1) { s->nodelay = v; tcp_push(s); } if (b == 1 && c == 2) s->reuse = v; return 0; }
    case 55: if (b == 17) return -ENOPROTOOPT; { if (!user_ok((void *)r->r8, 4, true) || *(u32 *)r->r8 < 4 || !user_ok((void *)d, 4, true)) return -EFAULT; int v = 0; if (b == 1) { if (c == 4) { v = s->err; s->err = 0; } if (c == 3) v = s->type; if (c == 7) v = TXB; if (c == 8) v = RXB; if (c == 2) v = s->reuse; if (c == 30) v = s->state == LISTEN; } if (b == 6 && c == 1) v = s->nodelay; if (b == 6 && c == 2) v = s->mss; *(int *)d = v; *(u32 *)r->r8 = 4; return 0; }
    }
    return -EOPNOTSUPP;
}
static s64 info_read(struct file *f, void *b, u64 n, s64 *pos) { char t[1024]; int l = 0; if (PROC->ns.net != NET_FIRST) return 0; for (struct netif *i = netifs; i; i = i->next) { u8 *a = (u8 *)&i->ip, *g = (u8 *)&i->gw; l += snprintf(t + l, sizeof t - l, "%s %s %u.%u.%u.%u gw %u.%u.%u.%u mac %02x:%02x:%02x:%02x:%02x:%02x in %lu out %lu\n", i->name, i->up ? "up" : "down", a[0], a[1], a[2], a[3], g[0], g[1], g[2], g[3], i->mac[0], i->mac[1], i->mac[2], i->mac[3], i->mac[4], i->mac[5], i->rxb, i->txb); } if (*pos >= l) return 0; n = MIN(n, (u64)(l - *pos)); memcpy(b, t + *pos, n); *pos += n; return n; }
static const struct fops info_ops = {.read = info_read};
void net_init(void) { netth = thread_new("net", worker, 0); lothread = thread_new("loopback", loworker, 0); thread_ready(netth); thread_ready(lothread); dev_add("net", &info_ops, 0); }
