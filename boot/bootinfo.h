#pragma once
// Contract between the UEFI loader and the kernel. All addresses are physical.
#define BOOT_MAGIC 0x534f474e4f43ull /* "CONGOS" */
#define DIRECT_MAP 0xffff800000000000ull
#define KERNEL_VMA 0xffffffff80000000ull
struct bootinfo {
    unsigned long long magic;
    unsigned long long fb_phys, fb_size;
    unsigned int fb_w, fb_h, fb_pitch, fb_bgr;   // pitch in pixels; bgr=1: 0x00RRGGBB little endian
    unsigned long long mmap, mmap_size, mmap_desc;
    unsigned long long rsdp;
    unsigned long long initrd, initrd_size;
    unsigned long long kphys, ksize;
    unsigned long long map_top;                  // direct map covers [0, map_top)
    unsigned int gen;                            // 0 from the loader, 1 from another CongOS kernel (kernel/handover.c)
};
