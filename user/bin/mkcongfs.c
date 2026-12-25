// Formats a partition, or an existing, fully written file, as CongFS. Runs on Linux too, because CongOS uses the same system call interface.
#include "../lib/u.h"
#include "../../kernel/congfs.h"
static u32 crc(const void *p, u64 n) { const u8 *b = p; u32 c = ~0u; while (n--) __asm__("crc32b %1,%0" : "+r"(c) : "r"(*b++)); return ~c; }
int main(int n, char **v) {
    bool force = n == 3 && !strcmp(v[1], "-f"); if (n != 2 && !force) { dprintf(2, "usage: mkcongfs [-f] IMAGE-OR-PARTITION\n"); return 2; } const char *p = v[n - 1]; struct stat s; bool dev = !stat(p, &s) && (s.mode & 0170000) == 0060000; int f = open(p, O_RDWR | (dev ? 0200 : 0), 0); if (f < 0) { dprintf(2, "mkcongfs: %s: %s\n", p, strerr(f)); return 1; }
    fstat(f, &s); if (dev) { s.size = lseek(f, 0, 2) & ~4095ull; lseek(f, 0, 0); } u64 blocks = s.size / 4096;      // O_EXCL above: refused while the partition is in use if (s.size % 4096 || blocks < 4096 || blocks >> 32) { dprintf(2, "mkcongfs: the image must be a multiple of 4 KiB and at least 16 MiB\n"); return 1; }
    static u8 b[4096] __attribute__((aligned(8))); read(f, b, 4096); if (((struct cfs_super *)b)->magic == CFS_MAGIC && !force) { dprintf(2, "mkcongfs: %s already holds files; use -f to erase them\n", p); return 1; }
    memset(b, 0, 4096); struct cfs_super *h = (void *)b; h->magic = CFS_MAGIC; h->version = 1; h->blocks = blocks; h->logblocks = CLAMP(MAX(blocks / 128, MIN(blocks / 32, 4096)), 128, 65536); h->loga = 1; h->logb = 1 + h->logblocks; h->data = 1 + 2ull * h->logblocks; SC(318, h->uuid, 16, 0, 0, 0, 0); h->crc = crc(h, sizeof *h);
    static u8 t[4096] __attribute__((aligned(8))); struct cfs_txn *x = (void *)t; bool ok = true;
#define PUT(buf, at) ok = ok && SC(18, f, buf, 4096, (at) * 4096ull, 0, 0) == 4096
    u8 z[4096]; memset(z, 0, 4096); z[0] = 1; PUT(z, 0);     // never all zero: copying tools would turn such a block into a hole
    PUT(z, h->logb); u64 gen; SC(318, &gen, 8, 0, 0, 0, 0); gen = (gen >> 16) + 1;     // random, so that leftovers of an earlier file system never look like a continuation
    *x = (struct cfs_txn){CFS_TXN, 0, gen, 1, 3, 0}; x->crc = crc(x, sizeof *x); PUT(t, h->loga); PUT(b, blocks - 1); ok = ok && !SC(74, f, 0, 0, 0, 0, 0); PUT(b, 0); ok = ok && !SC(74, f, 0, 0, 0, 0, 0);
    if (!ok) { dprintf(2, "mkcongfs: write failed\n"); return 1; } printf("%s: %lu MiB CongFS\n", p, blocks >> 8); return 0;
}
