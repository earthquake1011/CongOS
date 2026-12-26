#pragma once
#include "os.h"
struct netif { char name[8]; u8 mac[6]; bool up; u32 ip, mask, gw, dns; void (*send)(struct netif *, const void *frame, u32 len); void *priv; struct netif *next; u64 rxb, rxp, txb, txp; };   // addresses in network byte order
void net_register(struct netif *); void net_rx(struct netif *, const u8 *frame, u32 len); void net_link(struct netif *, bool up);
extern struct netif *netifs;
static inline u16 bs16(u16 v) { return v >> 8 | v << 8; } static inline u32 bs32(u32 v) { return __builtin_bswap32(v); }
