#pragma once
// On-disk format of CongFS, shared by the kernel and mkcongfs. All numbers are little endian, blocks are 4 KiB.
//   block 0            superblock          last block   copy of the superblock
//   log A, log B       metadata logs       rest         file contents
// All metadata lives in memory while mounted. Each change is appended to the active log as a checksummed transaction. When the log
// is full, a complete snapshot starts the other log with a higher generation. File contents always reach the disk before the
// transaction that refers to them, and blocks freed by a transaction are reused only after it is on disk.
#define CFS_MAGIC 0x3153464731534f43ull
struct cfs_super { unsigned long long magic; unsigned version, logblocks; unsigned long long blocks, loga, logb, data; unsigned char uuid[16]; unsigned crc; };
#define CFS_TXN 0x4e585443u
struct cfs_txn { unsigned magic, len; unsigned long long gen, seq; unsigned flags, crc; };   // followed by len bytes of records; flags: 1 = first of a snapshot, 2 = last of a snapshot
enum { CFS_NODE = 1, CFS_DEL = 2 };
struct cfs_rec { unsigned short type, namelen; unsigned id, parent, mode; unsigned long long size, mtime; unsigned linklen, next; };   // then name, link target, extents; padded to 8
struct cfs_ext { unsigned fb, db, n; };                              // file block, disk block, count
