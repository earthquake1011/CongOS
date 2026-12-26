#pragma once
// Processes, address spaces, files. The user-visible interface follows the Linux x86-64 syscall ABI.
#include "k.h"
enum { EDEADLK = 35, EPERM = 1, ENOENT = 2, ESRCH = 3, EINTR = 4, EIO = 5, ENXIO = 6, E2BIG = 7, ENOEXEC = 8, EBADF = 9, ECHILD = 10, EAGAIN = 11, ENOMEM = 12, EACCES = 13,
    EFAULT = 14, EBUSY = 16, EEXIST = 17, EXDEV = 18, ENODEV = 19, ENOTDIR = 20, EISDIR = 21, EINVAL = 22, EMFILE = 24, ENOTTY = 25, EFBIG = 27, ENOSPC = 28, ESPIPE = 29,
    EROFS = 30, EPIPE = 32, ERANGE = 34, ENAMETOOLONG = 36, ENOSYS = 38, ENOTEMPTY = 39, ELOOP = 40, ENOTSOCK = 88, EDESTADDRREQ = 89, EMSGSIZE = 90, ENOPROTOOPT = 92, EPROTONOSUPPORT = 93,
    EOPNOTSUPP = 95, EAFNOSUPPORT = 97, EADDRINUSE = 98, EADDRNOTAVAIL = 99, ENETUNREACH = 101, ECONNRESET = 104, EISCONN = 106, ENOTCONN = 107, ETIMEDOUT = 110,
    ECONNREFUSED = 111, EHOSTUNREACH = 113, EALREADY = 114, EINPROGRESS = 115, ERESTART = 512 };
#define IS_ERR(p) ((u64)(p) >= (u64)-4095)
#define ERR(e) ((void *)(s64)-(e))

// Events: one queue serves blocking calls, poll and epoll.
struct pollent { struct pollent *next; struct evq *q; void (*fn)(struct pollent *); void *arg; };
struct evq { struct waitq w; struct pollent *ents; };
void ev_wake(struct evq *); void ev_add(struct evq *, struct pollent *); void ev_del(struct pollent *);
bool sig_pending(void);
// Sleep until cond is true; evaluates to 0 or -ERESTART when a signal arrives.
#define EV_WAIT(q, cond) ({ int r_ = 0; while (!(cond)) { if (sig_pending()) { r_ = -ERESTART; break; } wait_on(&(q)->w, 0); } r_; })
enum { POLLIN = 1, POLLPRI = 2, POLLOUT = 4, POLLERR = 8, POLLHUP = 16, POLLNVAL = 32, POLLRDHUP = 0x2000 };

enum { S_FIFO = 0010000, S_CHR = 0020000, S_DIR = 0040000, S_BLK = 0060000, S_REG = 0100000, S_LNK = 0120000, S_SOCK = 0140000, S_MT = 0170000 };
struct file; struct node;
struct fops {
    s64 (*read)(struct file *, void *, u64 n, s64 *pos); s64 (*write)(struct file *, const void *, u64 n, s64 *pos);
    int (*poll)(struct file *, struct pollent *); s64 (*ioctl)(struct file *, u32 cmd, u64 arg);
    int (*open)(struct file *); void (*release)(struct file *);
    u64 (*mmap)(struct file *, u64 off, u64 len, u64 *attr);        // device memory: returns the physical address
    struct node *(*backing)(struct file *, u64 *off, u64 len);      // or a file in memory that stands behind this part of the device, and the place in it
};
struct nops {                                                       // file system hooks; NULL for ramfs
    struct node *(*lookup)(struct node *dir, const char *name);
    int (*readdir)(struct node *dir);                               // fill in children
    int (*readpage)(struct node *, u64 idx, void *page);
    int (*writepage)(struct node *, u64 idx, void *page); void (*evict)(struct node *);
};
struct node {
    u32 mode, refs, nlink; u64 ino, size, mtime; struct node *parent, *child, *next; char *name;
    void **pages; u64 npages; char *link; const struct fops *fops; const struct nops *nops; void *priv; u32 rdev; bool unlinked, loaded;
    bool sys, vol, indirty, smap, counted; u32 did, nx; struct cfs_ext *x; u64 *dbits, dcap; struct node *dnext;   // persistence, see congfs.c: sys = from the boot image, vol = memory only
};
enum { O_WRONLY = 1, O_RDWR = 2, O_CREAT = 0100, O_EXCL = 0200, O_NOCTTY = 0400, O_TRUNC = 01000, O_APPEND = 02000, O_NONBLOCK = 04000, O_DIRECTORY = 0200000, O_NOFOLLOW = 0400000, O_CLOEXEC = 02000000, O_PATH = 010000000 };
struct file { int refs; u32 flags; struct node *node; const struct fops *ops; void *priv; s64 pos; };
extern struct node *root;
void vfs_init(void *tar, u64 size);
struct node *node_new(struct node *dir, const char *name, u32 mode);
struct node *node_find(struct node *dir, const char *name);
void node_get(struct node *); void node_put(struct node *); struct bootinfo; void handover_init(struct bootinfo *); s64 sys_handover(int kernel_fd, int initrd_fd); extern int generation;
struct node *path_lookup(struct node *base, const char *path, bool follow);   // returns a reference or ERR
struct node *link_target(struct node *);
struct node *path_parent(struct node *base, const char *path, char *last);
int node_path(struct node *, char *buf, int cap);
void *node_page(struct node *, u64 idx, bool create);
s64 node_read(struct node *, void *, u64 n, u64 off); s64 node_write(struct node *, const void *, u64 n, u64 off);
void node_truncate(struct node *, u64 size); bool node_setpage(struct node *, u64 idx, void *page); void vfs_unlink(struct node *);
void fs_event(struct node *dir, u32 mask, const char *name); void fs_event_file(struct node *, u32 mask); void fs_event_move(void); void fs_event_gone(struct node *);   // inotify hooks
void fs_dirty(struct node *); void fs_page_dirty(struct node *, u64 idx); void fs_adopt(struct node *); void fs_unlinked(struct node *); void fs_moved(struct node *); void fs_evict(struct node *);
void fs_shrunk(struct node *, u64 blocks); int fs_load(struct node *, u64 idx); int fs_sync(void); void fs_throttle(void); void mem_balance(void); bool mem_tight(int cls); void mem_guard(void); extern int nprocs; void notice(const char *kind, struct proc *, u64 pages); bool fs_room(struct node *, u64 idx); bool fs_names_left(struct node *dir); void fs_stat(u64 *total, u64 *avail); bool fs_mounted(void); extern u64 tree_gen;
struct node *dev_add(const char *name, const struct fops *, void *priv);
struct file *file_open(struct node *base, const char *path, u32 flags, u32 mode);
struct file *file_new(const struct fops *, void *priv, u32 flags);
void file_get(struct file *); void file_put(struct file *);
int fd_install(struct file *, bool cloexec, int min); struct file *fd_get(int fd);
int fd_close(int fd);
s64 pipe_create(int *fds, u32 flags);

struct mm;
enum { PROT_READ = 1, PROT_WRITE = 2, PROT_EXEC = 4, MAP_SHARED = 1, MAP_PRIVATE = 2, MAP_FIXED = 16, MAP_ANON = 32, MAP_NOREPLACE = 0x100000, MAP_RO = 1 << 30 };           // MAP_RO: internal, a shared mapping of a file that may only be read
struct vma { u64 start, end; u32 prot, flags; struct node *node; u64 off; u64 phys, attr; struct vma *next; bool dying; };
void mm_lock(struct mm *); void mm_unlock(struct mm *);            // held while the layout changes; page faults do not need it
struct mm { bool busy; struct waitq busyq; u64 rss, faults; u64 cr3; struct vma *vmas, *hint; u64 brk0, brk; int refs, users; };
struct mm *mm_new(void); struct mm *mm_fork(struct mm *); void mm_put(struct mm *);
s64 vm_map(struct mm *, u64 addr, u64 len, u32 prot, u32 flags, struct file *, struct node *, u64 off);
int vm_unmap(struct mm *, u64 addr, u64 len); int vm_protect(struct mm *, u64, u64, u32 prot);
s64 vm_remap(struct mm *, u64 old, u64 osz, u64 nsz, u32 flags, u64 naddr); int vm_advise(struct mm *, u64, u64, int);
bool vm_mapped(struct mm *, u64 addr); bool vm_shared(struct mm *, u64 addr, u64 *obj, u64 *off); bool vm_fault(struct mm *, u64 addr, bool write, bool exec);
bool user_ok(const void *p, u64 len, bool write);
s64 user_str(const char *p, char *buf, u64 cap);                    // copy a path in; length or -errno

// Who may do what: see sandbox.c.
struct fs { int refs; struct node *root, *cwd; u32 umask; };       // shared by clone(CLONE_FS)
enum { NOBODY = 65534 };
struct idmap { u32 in, first, n, out; bool set; };                 // in: the number the one real user has inside
struct userns { int refs, level; struct userns *up; u32 num; struct idmap id[2]; bool nogroups; };    // id: users, groups
struct pidns { int refs, level, base; struct pidns *up; struct proc *init; u32 num; bool dead; };
struct nsset { struct userns *user; struct pidns *pid, *kids; u32 net, ipc; };                       // kids: where new children go
#define NS_FIRST 4026531835u
#define NET_FIRST (NS_FIRST + 5)
extern const struct nsset ns0;
enum { CAP_SETPCAP = 8, CAP_SYS_CHROOT = 18, CAP_SYS_PTRACE = 19, CAP_SYS_ADMIN = 21, CAP_SYS_BOOT = 22, CAP_LAST = 40 };
#define CAP_ALL ((2ull << CAP_LAST) - 1)
#define SEC_ALLOW 0x7fff0000u
u32 sec_check(const struct filter *, const struct regs *); bool sec_act(struct regs *, u32 verdict); struct filter *sec_get(struct filter *); void sec_put(struct filter *); int sec_count(struct filter *);
bool has_cap(struct userns *, int cap); void cred_exec(void); void cred_full(struct thread *); bool may_inspect(struct proc *);
struct fs *fs_copy(struct fs *); void fs_put(struct fs *);
s64 ns_make(u64 flags, bool child, struct nsset *); void ns_put(struct nsset *); void map_node(struct node *, int pid, int kind);
// Process and thread numbers as the caller's namespace shows them. proc_find() takes real ones, everything that comes from a program goes through these.
bool pid_within(struct pidns *in, struct pidns *n); int pid_num(int real); int pid_real(int v); int pid_seen(struct proc *); struct proc *proc_seen(int v); struct thread *thread_seen(int v);

struct sigact { u64 handler, flags, restorer, mask; };
struct tty;
struct proc {
    int pid, pgid, sid; struct proc *parent, *next; struct mm *mm; struct thread *threads; int nthreads;
    struct file **fds; u8 *cloexec; int nfds; struct node *exe; struct fs *fs; struct nsset ns;
    struct sigact *sig; u64 sigpend; struct evq childq; bool zombie, exiting, stopped, reported; int exit_code, exit_signal;
    struct tty *tty; char *cmdline; int cmdlen; u64 utime, start; bool *vforked; struct waitq vforkq; char name[16];
    u64 alarm_at, alarm_every; u64 rlim_stack; u8 cls, onparent; bool frozen, mayeat;
};
extern struct proc *procs, *init_proc;
#define PROC (cur->proc)
struct proc *proc_find(int pid);
s64 proc_exec(struct regs *, const char *path, char **argv, char **envp);
void proc_spawn_init(const char *path);
s64 do_clone(struct regs *, u64 flags, u64 sp, int *ptid, int *ctid, u64 tls, int exitsig);
_Noreturn void do_exit(int code, bool group); s64 do_wait(int pid, int *status, int opt);
void sig_send(struct proc *, int sig); void sig_send_thread(struct thread *, int sig); void sig_pgrp(int pgid, int sig);
s64 sig_return(struct regs *); bool sig_sys(struct regs *, int data);
s64 do_futex(u32 *, int op, u32 val, u64 timeout, u32 *addr2, u32 val3);
u64 ts_ns(const u64 *ts);
void pty_init(void); void input_init(void); void fb_init(struct bootinfo *); void event_init(void);
void rng_bytes(void *, u64);
enum { SIGHUP = 1, SIGINT = 2, SIGQUIT = 3, SIGILL = 4, SIGABRT = 6, SIGBUS = 7, SIGFPE = 8, SIGKILL = 9, SIGSEGV = 11, SIGPIPE = 13, SIGALRM = 14, SIGTERM = 15, SIGCHLD = 17, SIGCONT = 18, SIGSTOP = 19, SIGTSTP = 20, SIGTTIN = 21, SIGTTOU = 22, SIGURG = 23, SIGWINCH = 28, SIGSYS = 31 };
