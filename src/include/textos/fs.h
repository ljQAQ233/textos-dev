#ifndef __FILE_SYS_H__
#define __FILE_SYS_H__

struct task;
struct fs_poller;
struct fs_pollee;

struct vfs_mnt_entry;
struct vfs_mnt_space;

enum
{
    FS_FAT32,
    FS_MINIX,
    FS_TMPFS,
    FS_PROCFS,
    FS_END,
};

/*
 * vfs attributes
 */
#define FSA_MNT (1 << 0)
#define FSA_DEAD (1 << 1) // removed from the tree, waiting for the last reference

#include <textos/klib/list.h>

struct fs_openctx
{
    struct vfs_mnt_space *sp; // mount space
    node_t *parent;           // start node for walk/open, NULL means root
    node_t *node;             // result node / target of file operations
    const char *path;
    u64 file_flgs;
    int mode;
    void *pctx;
    list_t l_ctx_all; // link to node_t
    list_t r_pollers; // root of fs_poller
};

#include <textos/file.h>
#include <textos/mm/mman.h>
#include <textos/noopt.h>
#include <textos/time.h>
#include <textos/type.h>

/*
 * structure of open flgs:
 *   - bits 0 ~ 31 - posix / system specified flags passed from user space
 *   - bits 32 ~ 63 - used by vfs, specifying special operations e.g. ignore
 * errors
 */
#define FS_GAIN    (1ull << 32) // ignore checks, ignoring EISDIR / ENOTDIR
#define FS_GAINMNT (1ull << 33) // open the dir mounted to
#define FS_GAINLNK (1ull << 34) // open the symlink itself
#define FS_NOPCTX  (1ull << 35) // pctx not needed / do not run _init_pctx

struct fs_opts
{
    /* node operations */
    int (*open)(node_t *parent, const char *path, u64 args, int mode,
                node_t **result);
    /*
     * NOTE: destroy the node and its pdata (fs-specific node description).
     * called when the last reference is dropped (e.g. by unlink), not on close.
     * pctx is per-open state, torn down by vfs_close instead.
     */
    int (*destroy)(node_t *this);
    int (*_init_pctx)(node_t *this, u64 file_flgs, void **pctx);
    int (*_fini_pctx)(node_t *this, u64 file_flgs, void **pctx);
    int (*_refresh)(node_t *this);
    /*
     * some fs do not support device node. here we create an empty file and bind
     * it with a device only in memory (vfs node_t::rdev). it is certain that
     * `name` is not exist (filtered by vfs before)
     */
    int (*mknod)(node_t *parent, const char *name, dev_t rdev, int mode,
                 node_t **result);
    int (*symlink)(node_t *parent, const char *name, const char *linkto,
                   node_t **result);
    /*
     * returns -ENAMETOOLONG when linkto buffer of siz is too small or linkto is
     * NULL
     */
    int (*readlink)(node_t *this, char *linkto, size_t *siz);
    /*
     * vfs layer handles -1, physical fs gets final uid/gid only. physical fs
     * must update both node's or on-disk inode's ctime, uid/gid and clear SUID
     * bit and SGID bit according to `ap` (appropriate privilege) flag after a
     * successful modification.
     */
    int (*chown)(node_t *this, uid_t owner, gid_t group, bool ap);
    int (*chmod)(node_t *this, mode_t mode, bool clrsgid);
    int (*remove)(node_t *this);
    int (*readdir)(node_t *this, dirctx_t *ctx);
    int (*seekdir)(node_t *this, dirctx_t *ctx, size_t *pos);
    int (*truncate)(node_t *this, size_t offset);

    /* file operations */
    int (*read)(struct fs_openctx *octx, void *buf, size_t siz, size_t offset);
    int (*write)(struct fs_openctx *octx, void *buf, size_t siz, size_t offset);
    void *(*mmap)(struct fs_openctx *octx, vm_region_t *vm);
    int (*ioctl)(struct fs_openctx *octx, int req, void *argp);
    int (*poll_setup)(struct fs_openctx *octx, struct fs_poller *poller);
    int (*poll_teardown)(struct fs_openctx *octx, struct fs_poller *poller);
};

struct node
{
    char *name;
    u64 attr;
    u64 siz;
    ino_t ino;
    uid_t uid;
    gid_t gid;
    mode_t mode;
    time_t atime;
    time_t mtime;
    time_t ctime;
    nlink_t nlink;

    dev_t dev;
    dev_t rdev;

    /*
     * a dir with FSA_MNT uses it to store history directory entries which
     * is attached to this node. Actually a stack in implementation,
     * mount overlay as known
     */
    void *mount;

    void *pdata;
    void *pdata_pipe;
    superblk_t *sb;
    fs_opts_t *opts;

    int refer; // tree link + open file references
    node_t *parent;
    node_t *child;
    node_t *next;
    list_t r_ctx_all;
};

struct superblk
{
    int fstype;
    int refcnt;
    blksize_t blksz;
    devst_t *dev;
    node_t *root;
    fs_opts_t *op;
    void *sbi;
    struct
    {
        u16 dmask;
        u16 fmask;
        uid_t uid;
        uid_t gid;
    } protcap;
};

enum
{
    ctx_inv = 0, // invalid
    ctx_pre,     // prepared
    ctx_end,     // end of dir
};

struct dirctx
{
    superblk_t *sb;
    struct vfs_mnt_space *space;
    node_t *node;
    int stat;
    size_t pos;
    addr_t bidx;
    addr_t eidx;
    size_t perblk;

    // emit info, DO NOT CHANGE IT EXCEPT
    // IN __readdir AND FS readdir !!!
    void *buf;
    size_t bufmx;
    size_t bufused;
    size_t bufents;
};

#define MAY_READ  (1 << 0)
#define MAY_WRITE (1 << 1)
#define MAY_EXEC  (1 << 2)

// vutils.c
void vfs_initops(fs_opts_t *opts);
void vfs_regst(node_t *n, node_t *p);
void vfs_unreg(node_t *n);
node_t *vfs_getprt(struct vfs_mnt_space *sp, node_t *n);
node_t *vfs_exist(node_t *dir, const char *path);
int vfs_release(node_t *this);
void vfs_listnode(node_t *start);

// vgetpath.c
/**
 * @brief get null-terminated absolute path of n
 *
 * @param n    node
 * @param buf  buffer
 * @param size on input, the size of buffer passed into
 *             on output, size is the minimum size needed to store the path
 * @return int size (including '\0') written to buf or an errno
 */
int vfs_getpath(struct vfs_mnt_space *sp, node_t *n, char *buf, size_t *size);

// vperm.c
int vfs_permission(node_t *n, int want);

// vopenwalk.c
int vfs_walkd(struct fs_openctx *octx);
int vfs_open(struct fs_openctx *octx);

// vopts.c
int vfs_read(struct fs_openctx *octx, void *buf, size_t siz, size_t offset);
int vfs_write(struct fs_openctx *octx, void *buf, size_t siz, size_t offset);
int vfs_destroy(node_t *this);
void vfs_node_refer(node_t *this);
void vfs_node_unref(node_t *this);
int vfs_close(struct fs_openctx *octx);
int vfs_truncate(struct fs_openctx *octx, size_t offset);
int vfs_remove(struct fs_openctx *octx);

/*
 * Dynamic file systems might need refresh vfs node before reading meta data.
 * Accessing meta data in external scope should call it first.
 */
int vfs_refresh_node(node_t *n);

// vopts_chmod.c
int vfs_chmod(node_t *file, mode_t mode);

// vopts_links.c
int vfs_symlink(const char *path, const char *linkto, node_t **result);
int vfs_readlink(node_t *this, char *linkto, size_t *siz);
/**
 * @brief automatically allocate a buffer and read link, which will be
 * saved in `buf` with a null terminated, siz excludes the final '\0'
 */
int vfs_readlink_auto(node_t *this, char **linkto, size_t *siz);

// vopts_chown.c
int vfs_chown(node_t *file, uid_t owner, gid_t group);

// vopts_mknod.c
int vfs_mknod(const char *path, dev_t dev, int mode);

// vopts_mmap.c
void *vfs_generic_mmap(struct fs_openctx *octx, vm_region_t *v);

// vopts_poll.c
/**
 * @brief set up a poller
 *
 * @param this node
 * @param poller poller meta-data with info_* set up by the caller
 * @return get zero on success, positive values means data is already available
 */
int vfs_poll_setup(struct fs_openctx *octx, struct fs_poller *poller);
int vfs_poll_teardown(struct fs_openctx *octx, struct fs_poller *poller);

int vfs_generic_poll_setup(struct fs_openctx *octx,
                           struct fs_poller *poller);
int vfs_generic_poll_teardown(struct fs_openctx *octx,
                              struct fs_poller *poller);

// mnt.c
struct vfs_mnt_entry
{
    node_t *root;
    node_t *mount_point;
    struct vfs_mnt_entry *next;
};

struct vfs_mnt_space
{
    struct vfs_mnt_entry *head;
};

struct vfs_mnt_space *vfs_mnt_space_create();
int vfs_mount(struct vfs_mnt_space *sp, node_t *dir, superblk_t *sb);
int vfs_mount_to(struct vfs_mnt_space *sp, char *path, superblk_t *sb,
                 int mode);
int vfs_umount(struct vfs_mnt_space *sp, node_t *dir);

/**
 * @brief is n a mount point whose `child` is a fs root?
 */
bool vfs_ismount(struct vfs_mnt_space *sp, node_t *n);

/**
 * @brief is n a mounted root of a fs? (excluding vfs' root)
 */
bool vfs_isaroot(struct vfs_mnt_space *sp, node_t *n);

struct vfs_mnt_entry *vfs_mnt_find(struct vfs_mnt_space *, node_t *mount_point);
struct vfs_mnt_entry *vfs_mnt_find_root(struct vfs_mnt_space *, node_t *root);

int vfs_drift_cb_dev_open(node_t *this, u64 args);
int vfs_drift_cb_pipe_open(node_t *this, u64 args);

#endif
