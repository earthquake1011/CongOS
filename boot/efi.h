#pragma once
// Minimal UEFI definitions, written from the UEFI 2.x specification.
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef u64 efi_status; typedef void *efi_handle;
typedef struct { u32 a; u16 b, c; u8 d[8]; } efi_guid;
typedef struct { u64 sig; u32 rev, size, crc, rsv; } efi_hdr;
typedef struct efi_text { void *reset; efi_status (*puts)(struct efi_text *, const u16 *); } efi_text;
typedef struct { u32 type, pad; u64 phys, virt, pages, attr; } efi_memdesc;
typedef struct {
    efi_hdr h; void *raise_tpl, *restore_tpl;
    efi_status (*alloc_pages)(u32 type, u32 mem, u64 pages, u64 *addr);
    efi_status (*free_pages)(u64, u64);
    efi_status (*get_memory_map)(u64 *size, void *map, u64 *key, u64 *desc, u32 *ver);
    void *alloc_pool, *free_pool, *create_event, *set_timer, *wait_event, *signal_event, *close_event, *check_event;
    void *install_proto, *reinstall_proto, *uninstall_proto, *handle_proto, *rsv, *reg_notify, *locate_handle,
        *locate_path, *install_conf, *load_image, *start_image, *exit, *unload_image;
    efi_status (*exit_boot_services)(efi_handle, u64 key);
    void *next_mono; efi_status (*stall)(u64 us);
    efi_status (*set_watchdog)(u64, u64, u64, void *);
    void *connect, *disconnect, *open_proto, *close_proto, *open_info, *protos_per_handle, *locate_handle_buf;
    efi_status (*locate_protocol)(efi_guid *, void *, void **);
} efi_boot;
typedef struct { efi_guid guid; void *table; } efi_conf;
typedef struct {
    efi_hdr h; u16 *vendor; u32 fwrev, pad; efi_handle hin; void *cin; efi_handle hout; efi_text *out;
    efi_handle herr; void *err; void *rt; efi_boot *bs; u64 nconf; efi_conf *conf;
} efi_system;
typedef struct { u32 ver, w, h, fmt, mask[4], ppsl; } efi_gop_info;
typedef struct { u32 max, mode; efi_gop_info *info; u64 info_size, fb, fb_size; } efi_gop_mode;
typedef struct { void *query, *set, *blt; efi_gop_mode *mode; } efi_gop;
