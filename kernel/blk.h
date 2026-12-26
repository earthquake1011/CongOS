#pragma once
#include "os.h"
// Block devices work in 4 KiB blocks. A request covers up to BIO_MAX physically scattered pages.
#define BIO_MAX 64
struct blk; struct bio { struct blk *b; u64 block; u32 n; bool write; u64 pa[BIO_MAX]; int err; struct biow *w; void *own; };   // own: set for parts of a split request, see ext4.c
struct biow { int pending, err; struct thread *t; struct bio *up; };
                                                                    // biow: completion counter shared by a group of requests
struct blk { char name[24]; u64 blocks; void (*submit)(struct blk *, struct bio *); int (*flush)(struct blk *); void *priv; struct blk *next; };
extern struct blk *blks; extern u64 disk_in, disk_out;                // bytes read and written since the start
void blk_add(struct blk *); void bio_submit(struct bio *, struct biow *); int bio_wait(struct biow *); void bio_done(struct bio *, int err);
int blk_rw(struct blk *, u64 block, u32 n, void *buf, bool write);  // buf is direct-map memory
void nvme_init(void); void wifi_init(void); void hda_init(void); void nvme_stop(void); void wifi_stop(void); void hda_stop(void); void devices_stop(void);
void nvme_allow(struct blk *, u64 block, u64 n);                    // writes are refused everywhere until a range is allowed
struct blk *ext4_image(struct blk *disk, u64 start, u64 blocks, const char *dir, const char *file, char *why, int whycap);
void fs_init(void);
