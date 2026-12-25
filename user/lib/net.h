#pragma once
#include "u.h"
struct sockaddr { u16 fam, port; u32 ip; u64 z; };
int resolve(const char *host, u32 *ip);                             // network byte order; 0 or -errno
int tcp_connect(const char *host, int port, int timeout_ms);        // descriptor or -errno
