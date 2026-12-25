/*
 * procfs - an implementation by textos
 *
 * the procfs provides interfaces to create directory or files in this
 * filesystem for the kernel or device drivers or kernel modules which will be
 * implemented here. the procfs exposes info to the user applications through
 * files which are mostly read-only and others can be written to configure a
 * feature or enable a function.
 *
 * `proc_create` - create a file entry
 * `proc_mkdir` - create a dir entry
 * `proc_remove` - remove a entry and its sub-entries
 * all of them are used by kernel layer.
 *
 * procfs allows every entry to use its own operations, including open / read /
 * readdir (dir)... etc. but there's only one condition allowed to do that:
 * initialized by the kernel
 *
 * the code to achieve that may be simple, but let's  think of an inode
 * number... I have a hard time choosing... I'm so indecisive! (´･ω･`) -> refer
 * to `pid entry 设计`
 *
 * every entry in /proc has its unique inode number. the num of entries created
 * by `proc_create` is allocated automatically. `<pid>` entries have the number
 * format of (pid << 32) | (0).
 *
 * kernel makes sure that the entries created by itself to have a fixed inode
 * number util the entry is destroyed. as regards entries created by others,
 * excluding using `proc_create`, the number may be unspecified.
 */

/*
 * NOTE: procfs doesn't guarantee that the inode numbers of files or directories
 * except for the root (ino = 1) are stable, which means if you open them twice,
 * their ino can be distinct, although the backing struct keeps unchanged!!!
 */

/*
 * pid entry 设计:
 *  - 1. pid dir 需要注册到 /proc 即直接挂到 __procfs_root 下面吗
 *      - 不要了吧! 用的时候直接在 procfs_open 里面动手脚就可以了
 *  - 2. 如果 readdir /proc/<pid>, 那么就必须需要一个 inode number,
 *       inode number 该保存到什么地方, 还是直接将 这个 entry 实例化
 *      - 实例化 - 多出了一个 proc_entry (N个)
 *      - hashmap 保存 ino - 好像有点麻烦
 *      - 偷鸡摸狗 : 反正 readdir 是我负责了! 就没有 root 的事了吧? (假的)
 *          反正这里是在内核, 那我直接规定就好了.
 *          ino = (pid << 32) | (pid entry index)
 *          - 考虑 /proc/<pid>/fd/
 *            一层不行再来一层!
 *            ino1 = ino | (1 << 31) | fd
 *          - 如果又出现一个会变的目录?
 *              hash 总治得了你了吧! 冲突了怎么办? 概率那么小!
 *      * 好吧, 显然最后一种适合我 :)
 *      * 那么, proc_create 创建的文件, 就好好地用 自动分配的 ino 吧!
 *  - 3. proc_opts 需要吗? 直接用 fs_opts 有什么好处?
 */

#include <textos/args.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>
#include <textos/fs/procfs.h>
#include <textos/klib/string.h>
#include <textos/klib/vsprintf.h>
#include <textos/mm/heap.h>
#include <textos/noopt.h>
#include <textos/panic.h>

#include "internal.h"

static proc_opts_t procfs_def_op;
extern proc_opts_t procfs_pid_op;
extern proc_opts_t procfs_self_op;
extern proc_opts_t procfs_version_op;
extern proc_opts_t procfs_catmeow_op;
extern proc_opts_t procfs_cmdline_op;

bool procfs_dir_emit(dirctx_t *ctx, const char *name, size_t len, u64 ino,
                     unsigned type)
{
    if (dir_emit(ctx, name, len, ino, type)) {
        ctx->pos++;
        return true;
    }
    return false;
}

bool procfs_dir_emit_ent(dirctx_t *ctx, proc_entry_t *ent)
{
    if (dir_emit(ctx, ent->name, strlen(ent->name), 0,
                 dir_get_type(ent->mode))) {
        ctx->pos++;
        return true;
    }
    return false;
}

static u64 __procfs_ino = 1;
static superblk_t __procfs_super;
static proc_entry_t __procfs_root;

#define proc_foreach(ent) for (proc_entry_t *ptr = ent; ptr; ptr = ptr->next)

proc_entry_t *proc_ent_find(proc_entry_t *dir, const char *name)
{
    proc_foreach(dir->subdir)
    {
        if (strcmp(ptr->name, name) == 0) return ptr;
    }
    return NULL;
}

int proc_count_ent(proc_entry_t *dir)
{
    int count = 0;
    proc_foreach(dir->subdir)
    {
        count++;
    }
    return count;
}

int proc_count_dir(proc_entry_t *dir)
{
    int count = 0;
    proc_foreach(dir->subdir)
    {
        if (S_ISDIR(ptr->mode)) count++;
    }
    return count;
}

int proc_count_dyndir(proc_entry_t *dir)
{
    return dir->op->dyndirs(dir);
}

nlink_t proc_count_nlink(proc_entry_t *ent)
{
    if (S_ISDIR(ent->mode)) {
        // ent -> ino
        // ent/. -> ino
        // ent/A/.. -> ino
        // ent/B/.. -> ino
        return 2 + proc_count_dir(ent) + proc_count_dyndir(ent);
    }
    return 1;
}

static int proc_name_chk(char *name)
{
    // TODO
    return 0;
}

static u64 proc_ino_alloc()
{
    return __procfs_ino++;
}

static bool proc_is_root(proc_entry_t *ent)
{
    return ent == &__procfs_root;
}

static void proc_ent_reg(proc_entry_t *prt, proc_entry_t *chd)
{
    chd->parent = prt;
    chd->next = prt->subdir;
    prt->subdir = chd;
}

/**
 * @brief create a file entry in `dir`
 *
 * @param name file name
 * @param mode unix mode
 * @param prt  parent dir. NULL refers to procfs' root
 * @param op   procfs operation
 * @return proc_entry_t *
 */
proc_entry_t *proc_create(char *name, int mode, proc_entry_t *prt,
                          proc_opts_t *op)
{
    if (!prt) prt = &__procfs_root;
    if (proc_name_chk(name) < 0) return NULL;
    if (proc_ent_find(prt, name)) return NULL;

    proc_entry_t *ent = malloc(sizeof(proc_entry_t));
    if (!ent) return NULL;

    ent->name = name;
    ent->ino = proc_ino_alloc();
    ent->mode = mode;
    ent->op = op;
    proc_ent_reg(prt, ent);
    return ent;
}

/**
 * @brief create a directory entry in `prt`,
 *
 * @param name dir name
 * @param prt  parent
 * @param op   merely `readdir` / `seekdir` are valid
 * @return proc_entry_t*
 */
proc_entry_t *proc_mkdir(char *name, proc_entry_t *prt, proc_opts_t *op)
{
    if (!prt) prt = &__procfs_root;
    if (proc_name_chk(name) < 0) return NULL;
    if (proc_ent_find(prt, name)) return NULL;

    proc_entry_t *dir = malloc(sizeof(proc_entry_t));
    if (!dir) return NULL;

    if (op) {
        op->open = noopt;
        op->ioctl = noopt;
        op->close = noopt;
        op->read = noopt;
        op->write = noopt;
        op->truncate = noopt;
        // func readdir here;
        // func seekdir here;
        op->mmap = noopt;
    } else
        op = &procfs_def_op;

    dir->name = name;
    dir->ino = proc_ino_alloc();
    dir->mode = S_IFDIR | 0555;
    dir->op = op;
    proc_ent_reg(prt, dir);
    return dir;
}

void proc_remove(proc_entry_t *ent)
{
    if (!proc_is_root(ent)) PANIC("not allowed to remove procfs root!\n");

    while (ent->subdir) {
        proc_entry_t *old = ent->subdir;
        ent->subdir = old->next;
        proc_remove(old);
    }

    proc_entry_t **pp = &ent->parent->subdir;
    while (*pp && *pp != ent)
        pp = &(*pp)->next;
    if (*pp == ent) *pp = ent->next;
    free(ent);
}

fs_opts_t __procfs_op;

static node_t *procfs_nodeget(proc_entry_t *ent)
{
    unsigned ma = __procfs_super.dev->major;
    unsigned mi = __procfs_super.dev->minor;

    node_t *node = malloc(sizeof(node_t));
    node->name = strdup(ent->name);
    node->mode = ent->mode;
    node->siz = 0;
    node->ino = ent->ino;
    node->atime = node->mtime = node->ctime = arch_time_now();
    node->nlink = proc_count_nlink(ent);
    node->parent = NULL;
    node->refer = 0;
    node->child = NULL;
    node->next = NULL;
    node->dev = makedev(ma, mi);
    node->rdev = NODEV;
    node->pdata = ent;
    node->sb = &__procfs_super;
    node->mount = NULL;
    node->opts = &__procfs_op;
    return node;
}

static int procfs_open(node_t *parent, const char *name, u64 args, int mode,
                       node_t **result)
{
    proc_entry_t *dir = parent->pdata;
    proc_entry_t *chd = proc_ent_find(dir, name);

    if (!chd) {
        int ret = dir->op->open(dir, name, &chd);
        if (ret < 0) return ret;
    }

    node_t *node = procfs_nodeget(chd);
    vfs_regst(node, parent);
    *result = node;
    return 0;
}

static int procfs_ioctl(node_t *this, int req, void *argp,
                        struct fs_openctx *openctx)
{
    proc_entry_t *ent = this->pdata;
    if (ent->op->ioctl) return ent->op->ioctl(ent, req, argp);
    return -EINVAL;
}

// TODO: I am thinking about refactoring vfs_destroy
// the intention to build a vfs tree is to cache it by to some extent
// but fat32_destroy releases the node at once. （；へ：）
static int procfs_destroy(node_t *this)
{
    proc_entry_t *ent = this->pdata;
    if (ent->op->close) {
        int ret = ent->op->close(ent);
        if (ret < 0) return ret; // XXX
    }
    return 0;
}

static int procfs__refresh(node_t *this)
{
    if (S_ISDIR(this->mode)) {
        proc_entry_t *ent = this->pdata;
        this->nlink = proc_count_nlink(ent);
    }
    return 0;
}

static int procfs_readlink(node_t *this, char *linkto, size_t *siz)
{
    // math.log10(2 ** 32) is less than 10
    char str[16];
    int len = sprintf(str, "%d", task_current()->pid);
    if (linkto && len <= *siz) {
        memcpy(linkto, str, len);
        return len;
    }
    *siz = len;
    return -ENAMETOOLONG;
}

static int procfs_read(node_t *this, void *buf, size_t siz, size_t offset,
                       struct fs_openctx *openctx)
{
    proc_entry_t *ent = this->pdata;
    if (ent->op->read) return ent->op->read(ent, buf, siz, offset);
    return -EINVAL;
}

static int procfs_write(node_t *this, void *buf, size_t siz, size_t offset,
                        struct fs_openctx *openctx)
{
    proc_entry_t *ent = this->pdata;
    if (ent->op->write) return ent->op->write(ent, buf, siz, offset);
    return -EINVAL;
}

static inline void init_ctx(dirctx_t *ctx, node_t *dir)
{
    ctx->sb = dir->sb;
    ctx->node = dir;
    ctx->pos = 0;
    ctx->bidx = 0;
    ctx->eidx = 0;
    ctx->stat = ctx_pre;
}

static int procfs_readdir(node_t *node, dirctx_t *ctx)
{
    if (ctx->stat == ctx_inv) init_ctx(ctx, node);

    proc_entry_t *dir = node->pdata;
    // .
    if (ctx->pos == 0) {
        goto_if(!dir_emit_dot(ctx), end);
        ctx->pos++;
    }
    // ..
    if (ctx->pos == 1) {
        goto_if(!dir_emit_dotdot(ctx), end);
        ctx->pos++;
    }

    // subdir
    size_t subpos = 2;
    proc_foreach(dir->subdir)
    {
        if (subpos == ctx->pos) goto_if(!procfs_dir_emit_ent(ctx, ptr), end);
        subpos++;
    }

    // custom
    if (ctx->pos >= subpos)
        if (dir->op->readdir(dir, ctx, ctx->pos - subpos) < 0)
            ctx->stat = ctx_end;

end:
    return 0;
}

static int procfs_seekdir(node_t *this, dirctx_t *ctx, size_t *pos)
{
    ctx->stat = ctx_pre;
    if (*pos == 0 || *pos == 1) {
        ctx->pos = *pos;
        return 0;
    }

    size_t rela_pos = *pos - 2;
    proc_entry_t *dir = this->pdata;
    size_t subents = proc_count_ent(dir);
    if (rela_pos < subents) {
        ctx->pos = *pos;
        return 0;
    }

    rela_pos -= subents;
    if (dir->op->seekdir) {
        /*
         * In output, rela_pos indicates the count of elems
         */
        if (dir->op->seekdir(dir, ctx, &rela_pos) < 0)
            ctx->stat = ctx_end;
    } else {
        rela_pos = 0;
        ctx->stat= ctx_end;
    }

    ctx->pos = 2 + subents + rela_pos - 1;
    return ctx->stat == ctx_end ? EOF : 0;
}

static void *procfs_mmap(node_t *this, vm_region_t *vm,
                         struct fs_openctx *openctx)
{
    proc_entry_t *ent = this->pdata;
    if (ent->op->mmap) return ent->op->mmap(ent, vm);
    return (void *)((addr_t)-EINVAL);
}

size_t proc_submit_buf(void *output, size_t osz, void *buf, size_t bsz,
                       size_t off)
{
    if (off >= bsz) return 0;
    size_t rem = bsz - off;
    if (rem > osz) rem = osz;
    memcpy(output, buf + off, rem);
    return rem;
}

int proc_printf(void *buf, size_t siz, size_t off, const char *format, ...)
{
    char _[128];
    int n;
    va_list args;
    va_start(args, format);
    n = vsprintf(_, format, args);
    va_end(args);
    return proc_submit_buf(buf, siz, _, n, off);
}

/*
 * procfs root readdir!
 *  - /proc/.
 *  - /proc/..
 *  - /proc/uptime [fixed]
 *  - /proc/<pid>  [dynamic]
 */

static int root_open(struct proc_entry *root, const char *name,
                     struct proc_entry **res)
{
    int pid = 0;
    for (const char *p = name; *p && *p != '/'; p++) {
        if (*p < '0' || *p > '9') return -ENOENT;
        pid = pid * 10 + *p - '0';
    }

    task_t *task = task_get(pid);
    if (!task) return -ENOENT;

    proc_entry_t *ent = malloc(sizeof(proc_entry_t));
    ent->name = strdup(name);
    ent->ino = ((u64)pid << ISHIFT_PID) | 0;
    ent->mode = S_IFDIR | 0555;
    ent->parent = root;
    ent->subdir = NULL;
    ent->next = NULL;
    ent->op = &procfs_pid_op;
    *res = ent;
    return 0;
}

static int root_readdir(struct proc_entry *root, dirctx_t *ctx,
                        int relative_pos)
{
    int count = 0;
    for (int i = 0; i < 16; i++) {
        if (table[i]) {
            if (!relative_pos) {
                char name[16];
                sprintf(name, "%d", table[i]->pid);
                if (!procfs_dir_emit(ctx, name, strlen(name), 0, S_IFDIR))
                    break;
                count++;
            } else
                relative_pos--;
        }
    }
    return !count ? EOF : 0;
}

static int root_seekdir(struct proc_entry *root, dirctx_t *ctx,
                        size_t *relative_pos)
{
    int count = 0;
    for (int i = 0; i < 16; i++)
        if (table[i]) count++;
    if (*relative_pos < count) return 0;
    *relative_pos = count;
    return -ENOENT;
}

static int root_dyndirs(struct proc_entry *root)
{
    int count = 0;
    for (int i = 0; i < 16; i++)
        if (table[i]) count++;
    return count;
}

static proc_opts_t root_op = {
    .open = root_open,
    .readdir = root_readdir,
    .seekdir = root_seekdir,
    .dyndirs = root_dyndirs,
};

/*
 * procfs initialization
 */
int __fs_init_procfs(devst_t *null, superblk_t **super)
{
    node_t *node;
    devst_t *anony = dev_new();
    dev_register_anony(anony);
    superblk_t *sb = &__procfs_super;
    sb->blksz = PAGE_SIZ;
    sb->dev = anony;
    sb->root = NULL;
    sb->op = &__procfs_op;
    sb->sbi = NULL;

    proc_entry_t *root = &__procfs_root;
    root->name = "/proc";
    root->ino = proc_ino_alloc();
    root->mode = S_IFDIR | 0555;
    root->op = &root_op;
    root->parent = NULL;
    root->subdir = NULL;
    root->next = NULL;
    root->pdata = NULL;

    // clang-format off
    proc_create("meow",        IRALL | S_IFREG, NULL, &procfs_catmeow_op);
    proc_create("cmdline",     IRALL | S_IFREG, NULL, &procfs_cmdline_op);
    proc_create("version",     IRALL | S_IFREG, NULL, &procfs_version_op);
    proc_create("cpuinfo",     IRALL | S_IFREG, NULL, &procfs_def_op);
    proc_create("filesystems", IRALL | S_IFREG, NULL, &procfs_def_op);
    proc_create("self", IRALL | IXALL | S_IFLNK, NULL, &procfs_self_op);
    // clang-format on

    node = sb->root = procfs_nodeget(root);
    node->parent = node;
    node->refer = 1;
    *super = sb;
    return 0;
}

fs_opts_t __procfs_op = {
    .open = procfs_open,
    procfs_destroy,
    NULL,
    NULL,
    procfs__refresh,
    noopt,
    noopt,
    procfs_readlink,
    noopt,
    noopt,
    noopt,
    procfs_readdir,
    procfs_seekdir,
    noopt,
    procfs_read,
    procfs_write,
    procfs_mmap,
    procfs_ioctl,
};
