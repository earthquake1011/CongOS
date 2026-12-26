// For programs that try the graphics chip through /dev/gpulab (kernel built with GPULAB=1). Register numbers: base of the part in renoir_ip_offset.h plus the number in the *_offset.h files of
// Linux's amdgpu driver, Copyright Advanced Micro Devices, Inc., MIT licence; the text of the licence is in kernel/display.c.
#pragma once
#include "../../user/lib/u.h"
#define GC(r) (0x2000 + (r))
#define GC1(r) (0xa000 + (r))
#define MMHUB(r) (0x1a000 + (r))
#define MP0(r) (0x16000 + (r))
#define NBIO(r) (0xd20 + (r))
#define IH(r) (0x10a0 + (r))
#define SDMA(r) (0x1260 + (r))
static void quit(void) { flush(); exit(1); }
static int lab = -1; static u64 win_at, win_size, bell_at, bell_size;
static bool lab_open(void) { lab = open("/dev/gpulab", O_RDWR, 0); if (lab < 0) { printf("no /dev/gpulab: this kernel was built without GPULAB=1, or the chip is another one (%d)\n", lab); return false; } u64 a[4] = {0}; SC(16, lab, 1, a, 0, 0, 0); win_at = a[0]; win_size = a[1]; bell_at = a[2]; bell_size = a[3]; return true; }
static u32 rd(u32 r) { u32 v = 0; s64 e = SC(17, lab, &v, 4, (u64)r * 4, 0, 0); if (e != 4) { printf("register %x cannot be read: %ld\n", r, (long)e); quit(); } return v; }
static void wr(u32 r, u32 v) { s64 e = SC(18, lab, &v, 4, (u64)r * 4, 0, 0); if (e != 4) { printf("register %x cannot be written: %ld\n", r, (long)e); quit(); } }
