/*
 * /tmp is simple
 */

#include <textos/assert.h>
#include <textos/errno.h>
#include <textos/file.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>
#include <textos/klib/rbtree.h>
#include <textos/klib/string.h>
#include <textos/mm/heap.h>
#include <textos/mm/vmm.h>

/*
 * the value of pdata:
 *   - REG - rbtree_t
 *   - LNK - char *
 */

typedef struct tmpfs_page
{
    size_t idx;
    void *vpage;
    rbnode_t node;
} tmpfs_page_t;

typedef struct tmpfs_sbi
{
    ino_t ino_current;
} tmpfs_sbi_t;

#define tmpfs_foreach(ent) for (node_t *ptr = ent; ptr; ptr = ptr->next)

static int tmpfs_ent_count(node_t *dir)
{
    int count = 0;
    tmpfs_foreach(dir->child)
    {
        count++;
    }
    return count;
}

fs_opts_t __tmpfs_op;

static ino_t tmpfs_inoget(superblk_t *sb)
{
    tmpfs_sbi_t *sbi = sb->sbi;
    return sbi->ino_current++;
}

static node_t *tmpfs_nodenew(superblk_t *sb, const char *name, mode_t mode,
                             dev_t rdev)
{
    unsigned ma = sb->dev->major;
    unsigned mi = sb->dev->minor;

    node_t *chd = malloc(sizeof(node_t));
    chd->name = strdup(name);
    chd->attr = 0;
    chd->siz = 0;
    chd->ino = tmpfs_inoget(sb);
    chd->uid = task_current()->euid;
    chd->gid = task_current()->egid;
    chd->mode = mode & ~task_current()->umask;
    chd->atime = chd->mtime = chd->ctime = arch_time_now();
    chd->nlink = 1;
    chd->dev = makedev(ma, mi);
    chd->rdev = rdev;
    chd->mount = NULL;
    chd->pdata = NULL;
    chd->sb = sb;
    chd->opts = &__tmpfs_op;
    chd->parent = chd->child = chd->next = NULL;
    chd->refer = 0;
    return chd;
}

/*
 * FIXME : name may include '/' or other characters, strip them later!!!
 *         all physical file system interfaces of vrtfs has this bug!!!
 */
static int tmpfs_open(node_t *parent, const char *name, u64 args, int mode,
                      node_t **result)
{
    node_t *node;
    void *data;
    if (~args & O_CREAT) {
        *result = NULL;
        return -ENOENT;
    }

    if (args & O_DIRECTORY) {
        mode |= S_IFDIR;
        data = NULL;
    } else {
        mode |= S_IFREG;
        data = malloc(sizeof(rbtree_t));
        if (!data) return -ENOMEM;
        *(rbtree_t *)data = RBTREE_INIT();
    }
    node = tmpfs_nodenew(parent->sb, name, mode, NODEV);
    node->pdata = data;

    vfs_regst(node, parent);
    *result = node;
    return 0;
}

int tmpfs_mknod(node_t *parent, const char *name, dev_t rdev, int mode,
                node_t **result)
{
    node_t *chd = tmpfs_nodenew(parent->sb, name, mode, rdev);
    vfs_regst(chd, parent);
    *result = chd;
    return 0;
}

int tmpfs_symlink(node_t *parent, const char *name, const char *linkto,
                  node_t **result)
{
    node_t *chd = tmpfs_nodenew(parent->sb, name, S_IFLNK | 0777, NODEV);
    chd->pdata = strdup(linkto);
    vfs_regst(chd, parent);
    return 0;
}

int tmpfs_readlink(node_t *this, char *linkto, size_t *siz)
{
    const char *str = this->pdata;
    assert(!!str);
    int len = strlen(str);
    if (linkto && *siz >= len) {
        memcpy(linkto, str, len);
        return len;
    }
    *siz = len;
    return -ENAMETOOLONG;
}

/**
 * @brief get a page which stores a part of a file from rbtree
 */
static tmpfs_page_t *getblk(node_t *ent, size_t idx)
{
    ASSERTK(S_ISREG(ent->mode));

    rbtree_t *t = ent->pdata;
    rbnode_t **pp = &t->root;
    while (*pp) {
        tmpfs_page_t *pg = CR(*pp, tmpfs_page_t, node);
        if (pg->idx < idx)
            pp = &(*pp)->left;
        else if (pg->idx > idx)
            pp = &(*pp)->right;
        else
            return pg;
    }
    return NULL;
}

static void insert(node_t *ent, tmpfs_page_t *ipg)
{
    rbtree_t *t = ent->pdata;
    rbnode_t *p = NULL;
    rbnode_t **pp = &t->root;
    while (*pp) {
        p = *pp;
        tmpfs_page_t *pg = CR(*pp, tmpfs_page_t, node);
        if (pg->idx < ipg->idx)
            pp = &(*pp)->left;
        else if (pg->idx > ipg->idx)
            pp = &(*pp)->right;
        else
            __builtin_unreachable();
    }

    rbtree_link(&ipg->node, pp, p);
    rbtree_fixup(t, &ipg->node);
}

/**
 * @brief extends a file. i.e. allocate free pages. used only when req >= has!!!
 * @retval size_t the size extended to
 */
static size_t extend(node_t *ent, size_t siz)
{
    size_t req = DIV_ROUND_UP(siz, PAGE_SIZ);
    size_t has = DIV_ROUND_UP(ent->siz, PAGE_SIZ);
    ASSERTK(req >= has);
    if (has == req) return ent->siz = siz;

    // TODO: extending limitlessly is not allowed!
    size_t rem = req - has;
    void *vpgs = vmm_allocpages(rem, PE_P | PE_RW);
    while (rem) {
        tmpfs_page_t *pg = malloc(sizeof(tmpfs_page_t));
        pg->idx = has++;
        pg->vpage = vpgs;
        insert(ent, pg);
        vpgs += PAGE_SIZ;
        rem -= 1;
    }
    return ent->siz = siz;
}

// TODO
static int tmpfs_ioctl(struct fs_openctx *octx, int req, void *argp)
{
    return 0;
}

static int tmpfs_chown(node_t *this, uid_t owner, gid_t group, bool ap)
{
    return vfs_m_chown(this, owner, group, ap);
}

static int tmpfs_chmod(node_t *this, mode_t mode, bool clrsgid)
{
    return vfs_m_chmod(this, mode, clrsgid);
}

static int tmpfs_destroy(node_t *this)
{
    return vfs_release(this);
}

static int tmpfs_remove(node_t *this)
{
    if (this->child) return -ENOTEMPTY;
    return 0;
}

static int tmpfs_read(struct fs_openctx *octx, void *buf, size_t siz,
                      size_t offset)
{
    node_t *this = octx->node;
    if (siz == 0) return 0;
    if (offset >= this->siz) return 0;

    // adjust to real size
    siz = MIN(this->siz, offset + siz) - offset;
    size_t rem = siz;
    size_t pidx = offset / PAGE_SIZ; // page index
    size_t boff = offset % PAGE_SIZ; // byte offset
    while (rem) {
        tmpfs_page_t *pg = getblk(this, pidx);
        size_t cpysiz =
            MIN(rem, boff != 0 ? PAGE_SIZ - boff : MIN(rem, PAGE_SIZ));
        memcpy(buf, pg->vpage + boff, cpysiz);
        boff = 0;
        rem -= cpysiz;
        buf += cpysiz;
        pidx += 1;
    }
    this->atime = arch_time_now();
    return siz - rem;
}

static int tmpfs_write(struct fs_openctx *octx, void *buf, size_t siz,
                       size_t offset)
{
    node_t *this = octx->node;
    size_t maxpos = siz + offset;
    if (maxpos > this->siz) this->siz = extend(this, maxpos);

    // because of extending, real size is not used yet not
    size_t rem = siz;
    size_t pidx = offset / PAGE_SIZ; // page index
    size_t boff = offset % PAGE_SIZ; // byte offset
    while (rem) {
        tmpfs_page_t *pg = getblk(this, pidx);
        size_t cpysiz =
            MIN(rem, boff != 0 ? PAGE_SIZ - boff : MIN(rem, PAGE_SIZ));
        memcpy(pg->vpage + boff, buf, cpysiz);
        boff = 0;
        rem -= cpysiz;
        buf += cpysiz;
        pidx += 1;
    }
    this->atime = arch_time_now();
    return siz - rem;
}

static int tmpfs_truncate(node_t *this, size_t len)
{
    if (len == this->siz) return 0;

    if (len > this->siz) {
        this->siz = extend(this, len);
    } else {
        size_t pidx = DIV_ROUND_UP(len, PAGE_SIZ);
        size_t end = DIV_ROUND_UP(this->siz, PAGE_SIZ);
        while (pidx <= end) {
            tmpfs_page_t *pg = getblk(this, pidx);
            rbtree_delete(this->pdata, &pg->node);
            pidx++;
        }
        this->siz = len;
    }
    return 0;
}

static inline void init_ctx(dirctx_t *ctx, node_t *dir)
{
    ctx->sb = dir->sb;
    ctx->node = dir;
    ctx->pos = 0;
    ctx->stat = ctx_pre;
}

static int tmpfs_readdir(node_t *node, dirctx_t *ctx)
{
    if (ctx->stat == ctx_inv) init_ctx(ctx, node);
    if (ctx->stat == ctx_end) return EOF;

    if (ctx->pos == 0) {
        if (!dir_emit_dot(ctx)) goto end;
        ctx->pos++;
    }
    if (ctx->pos == 1) {
        if (!dir_emit_dotdot(ctx)) goto end;
        ctx->pos++;
    }

    tmpfs_foreach(node->child)
    {
        if (!dir_emit(ctx, ptr->name, strlen(ptr->name), ptr->ino,
                      dir_get_type(ptr->mode)))
            goto end;
        ctx->pos++;
    }
    ctx->stat = ctx_end;

end:
    node->atime = arch_time_now();

    return 0;
}

static int tmpfs_seekdir(node_t *this, dirctx_t *ctx, size_t *pos)
{
    size_t subsz = tmpfs_ent_count(this);
    if (subsz + 1 >= *pos) {
        ctx->stat = ctx_pre;
        ctx->pos = *pos;
        return 0;
    }

    ctx->stat = ctx_end;
    ctx->pos = subsz + 1;
    return EOF;
}

/*
 * TODO: may be the easiest mmap...
 */
static void *tmpfs_mmap(struct fs_openctx *octx, vm_region_t *vm)
{
    return (void *)((addr_t)-EINVAL);
}

/*
 * tmpfs initialization
 */
int __fs_init_tmpfs(devst_t *null, superblk_t **super)
{
    node_t *root;
    devst_t *anony = dev_new();
    dev_register_anony(anony);
    superblk_t *sb = malloc(sizeof(superblk_t));
    tmpfs_sbi_t *sbi = malloc(sizeof(tmpfs_sbi_t));
    sbi->ino_current = 1;
    sb->blksz = PAGE_SIZ;
    sb->dev = anony;
    sb->root = NULL;
    sb->op = &__tmpfs_op;
    sb->sbi = sbi;

    root = sb->root = tmpfs_nodenew(sb, "", S_IFDIR | 0777, NODEV);
    root->refer = 1;
    root->parent = root;
    *super = sb;
    return 0;
}

fs_opts_t __tmpfs_op = {
    tmpfs_open,
    tmpfs_destroy,
    NULL,
    NULL,
    NULL,
    tmpfs_mknod,
    tmpfs_symlink, // TODO
    tmpfs_readlink,
    tmpfs_chown,
    tmpfs_chmod,
    tmpfs_remove,
    tmpfs_readdir,
    tmpfs_seekdir,
    tmpfs_truncate,
    tmpfs_read,
    tmpfs_write,
    tmpfs_mmap,
    tmpfs_ioctl,
};
