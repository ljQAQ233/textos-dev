#ifndef MINIX_VER
    #include "minix.h"
    #define MINIX_VER    MINIX_V1
    #define MAX_FILENAME 14
    #define MAX_Z9IDX    9
    #define SUPER_ONDISK V1_SUPER_ONDISK
    #define MINIX_OP     __minix1_op
    #define MINIX_INIT   __fs_init_minix1
    #include "v1_inode.h"
    #include "v1_super.h"
typedef u16 mino_t;
typedef u16 mzone_t;

STATIC_ASSERT(offsetof(minix_super_t, magic) == V1_SUPER_MAGIC_OFFSET,
              "bad minix1 superblock::magic offset");
#endif

/**
 * @brief minix fs v1 implementation
 */
#include <textos/assert.h>
#include <textos/dev/buffer.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>
#include <textos/klib/bitmap.h>
#include <textos/klib/string.h>
#include <textos/mm.h>

typedef struct direct
{
    mino_t ino;
    char name[MAX_FILENAME];
} minix_direct_t;

#define I_SIZE_MAX 0xffffffffU

#define _M                 (BLKSZ / sizeof(mzone_t))
#define z9idx_end_dire(sb) (7)
#define z9idx_end_ind1(sb) (z9idx_end_dire(sb) + _M)
#define z9idx_end_ind2(sb) (z9idx_end_ind1(sb) + _M * _M)
#define z9idx_end_ind3(sb) (z9idx_end_ind2(sb) + _M * _M * _M)

#define z9idx_to_nlevels(z9idx)   ((z9idx) - 6)
#define nlevels_to_z9idx(nlevels) ((nlevels) + 6)

#define minix_boot()    (0)
#define minix_super()   (1)
#define minix_imap(sb)  (2)
#define minix_zmap(sb)  (2 + (sb)->imap_blocks)
#define minix_inode(sb) (2 + (sb)->imap_blocks + (sb)->zmap_blocks)

#define _minix_zidx_path(log_perlevel_entries, idx, level) \
    (idx >> ((level - 1) * log_perlevel_entries)) &        \
        ((1 << log_perlevel_entries) - 1)

#define minix_zidx_path(sb, idx, level) \
    _minix_zidx_path(MINIX_SBI(sb)->v0_log_perlevel_entries, idx, level)

#define MINIX_SBI(sb) ((minix_super_t *)((sb)->sbi))

#ifdef FLEXIBLE_BLKSZ
    #define BLKSZ MINIX_SBI(sb)->v0_block_size
#else
    #define BLKSZ 1024
#endif

#ifdef FLEXIBLE_PERBLK
    #define nodenr_perblk MINIX_SBI(sb)->v0_nodenr_perblk
    #define xmapnr_perblk MINIX_SBI(sb)->v0_xmapnr_perblk
    #define direnr_perblk MINIX_SBI(sb)->v0_direnr_perblk
#else
    #define nodenr_perblk (BLKSZ / sizeof(minix_inode_t))
    #define xmapnr_perblk (BLKSZ * 8)
    #define direnr_perblk (BLKSZ / sizeof(minix_direct_t))
#endif

static inline void init_ctx(dirctx_t *ctx, node_t *dir)
{
    ctx->sb = dir->sb;
    ctx->node = dir;
    ctx->pos = 0;
    ctx->bidx = 0;
    ctx->eidx = 0;
    ctx->stat = ctx_pre;
}

static int minix_dir_emit(dirctx_t *ctx, minix_direct_t *de, minix_inode_t *mi)
{
    uint len = strnlen(de->name, MAX_FILENAME);
    uint type = dir_get_type(mi->mode);
    return dir_emit(ctx, de->name, len, de->ino, type);
}

static minix_inode_t *minix_idup(minix_inode_t *mi)
{
    minix_inode_t *newi = malloc(sizeof(minix_inode_t));
    return memcpy(newi, mi, sizeof(minix_inode_t));
}

static buffer_t *minix_zget_indirect(superblk_t *sb, buffer_t *iblk,
                                     uint nlevels, uint idx)
{
    uint path_preset[4] = {
        [0] = minix_zidx_path(sb, idx, 4),
        [1] = minix_zidx_path(sb, idx, 3), // level 3
        [2] = minix_zidx_path(sb, idx, 2), // level 2
        [3] = minix_zidx_path(sb, idx, 1), // level 1
    };
    uint *path = path_preset + 4 - nlevels;
    for (uint i = 0; i < nlevels; i++) {
        mzone_t *ib = iblk->blk;
        mzone_t zno = ib[path[i]];
        brelse(iblk);
        if (!zno)
            return NULL;
        iblk = sb_bread(sb, zno);
    }
    return iblk;
}

static buffer_t *minix_zget(superblk_t *sb, mzone_t *zone, uint idx)
{
    /*
     * zone in `zone[]` 0 - 6 / 7 / 8 ?
     */
    if (idx < z9idx_end_dire(sb)) {
        if (!zone[idx]) return NULL;
        return sb_bread(sb, zone[idx]);
    }
#define _(end, last_end, l)                                        \
    if (idx < end) {                                               \
        buffer_t *iblk0 = sb_bread(sb, zone[nlevels_to_z9idx(l)]); \
        if (!iblk0) return NULL;                                   \
        return minix_zget_indirect(sb, iblk0, l, idx - last_end);  \
    }
    _(z9idx_end_ind1(sb), z9idx_end_dire(sb), 1);
    _(z9idx_end_ind2(sb), z9idx_end_ind1(sb), 2);
    _(z9idx_end_ind3(sb), z9idx_end_ind2(sb), 3);
#undef _
    DEBUGK(K_WARN, "minix : blk idx out of range : %u\n", idx);
    return NULL;
}

static mzone_t minix_zalloc(superblk_t *sb);

// 如果是负数, 说明空间以已经不够, 但是这个负数的值的绝对值表示已经拓展的 zone
// 数量
static int64_t minix_zext_indirect(superblk_t *sb, buffer_t *iblk, uint nlevels,
                                   uint ext)
{
    uint rem = ext;
    mzone_t *ib = iblk->blk;
    bool compromised = false;
    for (int i = 0; i < BLKSZ / sizeof(mzone_t) && rem; i++) {
        mzone_t zno = ib[i];
        if (!zno) {
            zno = ib[i] = minix_zalloc(sb);
            if (!zno) {
                compromised = true;
                break;
            } else {
                buffer_t *nz_blk = sb_bread(sb, zno);
                memset(nz_blk->blk, 0, BLKSZ);
                bdirty(nz_blk, true);
                brelse(nz_blk);
            }
            bdirty(iblk, true);
            if (nlevels == 1) rem -= 1;
        }
        if (nlevels != 1) {
            buffer_t *next_iblk = sb_bread(sb, zno);
            int64_t ret = minix_zext_indirect(sb, next_iblk, nlevels - 1, rem);
            if (ret <= 0) {
                rem += ret;
                if (i == BLKSZ / sizeof(mzone_t) - 1) {
                    compromised = true;
                    break;
                }
            } else {
                rem -= ret;
            }
        }
    }
    brelse(iblk);
    return (compromised ? -1 : 1) * (ext - rem);
}

/**
 * @brief allocate `ext` blocks and extend zone[]
 *
 * @return int number of blockes not allocated
 */
static uint minix_zext(superblk_t *sb, mzone_t zone[MAX_Z9IDX], uint ext)
{
    uint i = 0;
    for (; i < z9idx_end_dire(sb) && ext; i++)
        if (zone[i] == 0) zone[i] = minix_zalloc(sb), ext--;
    if (!ext) return 0;

    for (; i < MAX_Z9IDX && ext; i++) {
        buffer_t *iblk0;
        if (zone[i])
            iblk0 = sb_bread(sb, zone[i]);
        else {
            zone[i] = minix_zalloc(sb);
            iblk0 = sb_bread(sb, zone[i]);
            memset(iblk0->blk, 0, BLKSZ);
            bdirty(iblk0, true);
        }
        int64_t ret = minix_zext_indirect(sb, iblk0, z9idx_to_nlevels(i), ext);
        if (ret <= 0) {
            // FIXME: IS THIS THE LAST ONE?
            ext += ret;
        } else {
            ext -= ret;
        }
    }
    return ext;
}

static mino_t minix_ialloc(superblk_t *sb)
{
    minix_super_t *msb = sb->sbi;
    for (uint i = 0; i < msb->inodes; i += xmapnr_perblk) {
        uint bidx = minix_imap(msb) + i / xmapnr_perblk;
        buffer_t *blk = sb_bread(sb, bidx);
        bitmap_t bmp;
        bitmap_init(&bmp, blk->blk, xmapnr_perblk);
        size_t ino = bitmap_find(&bmp);
        if (ino != -1) {
            bitmap_set(&bmp, ino);
            bdirty(blk, true);
            brelse(blk);
            return (mino_t)(i + ino + 1);
        }
        brelse(blk);
    }
    return 0;
}

/*
 * zone number (blkno) is a offset from firstdatazone
 */
static mzone_t minix_zalloc(superblk_t *sb)
{
    minix_super_t *msb = sb->sbi;
    for (uint i = 0; i < msb->zones; i += xmapnr_perblk) {
        uint bidx = minix_zmap(msb) + i / xmapnr_perblk;
        buffer_t *blk = sb_bread(sb, bidx);
        bitmap_t bmp;
        bitmap_init(&bmp, blk->blk, xmapnr_perblk);
        size_t blkno = bitmap_find(&bmp);
        if (blkno != -1) {
            bitmap_set(&bmp, blkno);
            bdirty(blk, true);
            brelse(blk);
            return (mzone_t)(msb->firstdatazone + i + blkno);
        }
        brelse(blk);
    }
    return 0;
}

static void minix_ifree(superblk_t *sb, mino_t ino)
{
    uint bidx = ino / xmapnr_perblk + minix_imap(msb);
    uint ii = ino % xmapnr_perblk;
    buffer_t *blk = sb_bread(sb, bidx);
    bitmap_t bmp;
    bitmap_init(&bmp, blk->blk, xmapnr_perblk);
    bitmap_reset(&bmp, ii);
    bdirty(blk, true);
    brelse(blk);
}

static void minix_zfree(superblk_t *sb, mzone_t zno)
{
    minix_super_t *msb = sb->sbi;
    zno -= msb->firstdatazone;
    uint bidx = zno / xmapnr_perblk + minix_zmap(msb);
    uint iidx = zno % xmapnr_perblk;
    buffer_t *blk = sb_bread(sb, bidx);
    bitmap_t bmp;
    bitmap_init(&bmp, blk->blk, xmapnr_perblk);
    bitmap_reset(&bmp, iidx);
    bdirty(blk, true);
    brelse(blk);
}

static minix_inode_t *minix_iget(superblk_t *sb, mino_t ino)
{
    if (ino == 0) return NULL;
    minix_super_t *msb = sb->sbi;
    if (ino > msb->inodes) return NULL;
    ino -= 1;
    uint bidx = ino / nodenr_perblk + minix_inode(msb);
    uint iidx = ino % nodenr_perblk;
    buffer_t *blk = sb_bread(sb, bidx);
    minix_inode_t *itab = blk->blk;
    minix_inode_t *newi = minix_idup(&itab[iidx]);
    brelse(blk);
    return newi;
}

static void minix_isync(superblk_t *sb, minix_inode_t *mi, mino_t ino)
{
    minix_super_t *msb = sb->sbi;
    if (ino > msb->inodes) return;
    ino -= 1;
    uint bidx = ino / nodenr_perblk + minix_inode(msb);
    uint iidx = ino % nodenr_perblk;
    buffer_t *blk = sb_bread(sb, bidx);
    minix_inode_t *itab = blk->blk;
    memcpy(&itab[iidx], mi, sizeof(minix_inode_t));
    bdirty(blk, true);
    brelse(blk);
}

static inline dev_t minix_dev_parse(u16 dev)
{
    uint ma = dev >> 8;
    uint mi = dev & 0xff;
    return makedev(ma, mi);
}

static inline u16 minix_dev_make(dev_t dev)
{
    uint ma = major(dev);
    uint mi = minor(dev);
    if (ma > 0xff || mi > 0xff)
        DEBUGK(K_WARN, "minix: major(%u) or minor(%u) nr too large\n", ma, mi);
    return (ma << 8) | mi;
}

static mino_t minix_lookup(node_t *dir, char *name)
{
    superblk_t *sb = dir->sb;
    minix_inode_t *mdir = dir->pdata;
    uint entmax = mdir->size / sizeof(minix_direct_t);
    for (uint idx = 0; idx < entmax; idx += direnr_perblk) {
        uint zidx = idx / direnr_perblk;
        buffer_t *blk = minix_zget(sb, (mzone_t *)mdir->zone, zidx);
        minix_direct_t *ent = blk->blk;
        for (int eidx = 0; eidx < direnr_perblk; eidx++) {
            minix_direct_t *ptr = &ent[eidx];
            if (strncmp(name, ptr->name, MAX_FILENAME) == 0) {
                mino_t ino = ptr->ino;
                brelse(blk);
                return ino;
            }
        }
        brelse(blk);
    }
    return 0;
}

#define align_up(x, y) ((y) * (((long)(x) + (y) - 1) / (y)))

/**
 * @brief edit entries. insert a directory entry or erase an entry
 * @param ino set as zero to do erasing
 */
static int minix_eddir(node_t *dir, char *name, mino_t ino)
{
    superblk_t *sb = dir->sb;
    minix_inode_t *mdir = dir->pdata;
    uint direnr = mdir->size / sizeof(minix_direct_t);
    for (uint idx = 0; ; idx += direnr_perblk) {
        uint zidx = idx / direnr_perblk;
        buffer_t *blk = minix_zget(sb, (mzone_t *)mdir->zone, zidx);
        if (!blk) {
            if (mdir->size + BLKSZ > I_SIZE_MAX) return -ENOSPC;
            uint rem = minix_zext(sb, (mzone_t *)mdir->zone, 1);
            if (rem != 0) return -ENOSPC;
            blk = minix_zget(sb, (mzone_t *)mdir->zone, zidx);
            if (!blk) return -ENOSPC;
            mdir->size += sizeof(minix_direct_t);
            dir->siz += sizeof(minix_direct_t);
            minix_isync(sb, mdir, dir->ino);
        }
        minix_direct_t *ent = blk->blk;
        for (int eidx = 0; eidx < direnr_perblk; eidx++) {
            minix_direct_t *ptr = &ent[eidx];
            if (!ino && !strncmp(ptr->name, name, MAX_FILENAME)) {
                ptr->ino = 0;
                bdirty(blk, true);
                brelse(blk);
                return 0;
            } else if (ino && (ptr->ino == 0 || idx + eidx + 1 > direnr)) {
                ptr->ino = ino;
                strncpy(ptr->name, name, MAX_FILENAME);
                bdirty(blk, true);
                brelse(blk);
                uint nsize = (idx + eidx + 1) * sizeof(minix_direct_t);
                if (mdir->size < nsize) {
                    mdir->size = nsize;
                    dir->siz = nsize;
                    minix_isync(sb, mdir, dir->ino);
                }
                return 0;
            }
        }
        brelse(blk);
    }
}

/**
 * @param nlevels 1 表示该块存的是数据指针; 大于 1 则为多级间接
 * @param zmax    需要保留的块数 (data index < zmax 保留)
 * @return true 表示此块已无保留内容, 调用方应连块本身一起释放
 */
static bool minix_trunc_after(superblk_t *sb, buffer_t *blk, uint zmax,
                              uint nlevels)
{
    uint lidx = minix_zidx_path(sb, zmax, nlevels);
    mzone_t *ib = blk->blk;
    for (uint i = lidx; i < BLKSZ / sizeof(mzone_t); i++) {
        bool free_current_level = false;
        if (ib[i]) {
            if (nlevels != 1) {
                buffer_t *next_blk = sb_bread(sb, ib[i]);
                free_current_level =
                    minix_trunc_after(sb, next_blk, zmax, nlevels - 1);
                brelse(next_blk);
            } else {
                free_current_level = true;
            }
        }
        if (free_current_level) {
            minix_zfree(sb, ib[i]);
            ib[i] = 0;
            bdirty(blk, true);
        }
    }
    return lidx == 0;
}

static int minix_trunc(superblk_t *sb, mzone_t zone[MAX_Z9IDX], uint zmax)
{
    for (uint i = 0; i < MAX_Z9IDX; i++) {
        if (!zone[i]) continue;
        if (i < z9idx_end_dire(sb)) { // 直接块
            if (i >= zmax) {
                minix_zfree(sb, zone[i]);
                zone[i] = 0;
            }
        } else {
            buffer_t *top = sb_bread(sb, zone[i]);
            bool emptied =
                minix_trunc_after(sb, top, zmax, z9idx_to_nlevels(i));
            brelse(top);
            if (emptied) {
                minix_zfree(sb, zone[i]);
                zone[i] = 0;
            }
        }
    }
    return 0;
}

static int minix_setupdir(superblk_t *sb, mzone_t zone[MAX_Z9IDX], mino_t ino,
                          mino_t pino)
{
    zone[0] = minix_zalloc(sb);
    if (!zone[0]) return -ENOSPC;
    buffer_t *blk = minix_zget(sb, zone, 0);
    minix_direct_t *ent = blk->blk;

    ent[0].ino = ino;
    strcpy(ent[0].name, ".");
    ent[1].ino = pino;
    strcpy(ent[1].name, "..");

    bdirty(blk, true);
    brelse(blk);
    return 0;
}

static bool minix_isdev(mode_t mode)
{
    return (S_ISCHR(mode) || S_ISBLK(mode));
}

static node_t *minix_nodeget(superblk_t *sb, minix_inode_t *mi, mino_t ino,
                             char *name)
{
    node_t *node = malloc(sizeof(node_t));
    node->name = strdup(name);
    node->attr = 0;
    node->siz = mi->size;
    node->ino = ino;
    node->uid = mi->uid;
    node->gid = mi->gid;
    node->mode = mi->mode;
    node->atime = node->mtime = node->ctime = mi->mtime;
    node->nlink = mi->nlinks;
    node->dev = makedev(sb->dev->major, sb->dev->minor);
    node->rdev = minix_isdev(mi->mode) ? minix_dev_parse(mi->zone[0]) : NODEV;
    node->mount = NULL;
    node->pdata = mi;
    node->sb = sb;
    node->opts = sb->op;
    node->parent = NULL;
    node->refer = 0;
    node->child = NULL;
    return node;
}

static int minix_namel(char *res, const char *name)
{
    char *p = strchr(name, '/');
    size_t len = 0;
    if (!p)
        len = strlen(name);
    else
        len = p - name;
    if (len > MAX_FILENAME) return -ENAMETOOLONG;
    strncpy(res, name, len);
    res[len] = 0;
    return 0;
}

static int minix_open(node_t *parent, const char *name, u64 args, int mode,
                      node_t **result)
{
    superblk_t *sb = parent->sb;

    char filname[MAX_FILENAME + 1];
    if (minix_namel(filname, name) < 0) return -ENAMETOOLONG;

    mino_t ino = minix_lookup(parent, filname);
    minix_inode_t *mi = minix_iget(sb, ino);
    if (!mi) {
        if (args & O_CREAT) {
            if (vfs_permission(parent, MAY_WRITE) < 0) return -EPERM;
            mode &= ~S_IFMT;
            ino = minix_ialloc(sb);
            if (ino == 0) goto nospace;
            if (minix_eddir(parent, filname, ino) < 0) goto nospace;
            mi = minix_iget(sb, ino);
            mi->mode = mode;
            mi->uid = task_current()->euid;
            mi->size = 0;
            mi->mtime = arch_time_now();
            mi->gid = task_current()->egid;
            mi->nlinks = 1;
            memset(mi->zone, 0, sizeof(mi->zone));
            if (args & O_DIRECTORY) {
                mi->size = 2 * sizeof(minix_direct_t);
                mi->mode |= S_IFDIR;
                if (minix_setupdir(sb, (mzone_t *)mi->zone, ino, parent->ino) < 0)
                    goto nospace;
            } else
                mi->mode |= S_IFREG;
            minix_isync(sb, mi, ino);
        } else
            return -ENOENT;
    }

    node_t *node = minix_nodeget(sb, mi, ino, filname);
    vfs_regst(node, parent);
    *result = node;
    return 0;

nospace:
    if (ino) minix_ifree(sb, ino);
    if (mi) free(mi);
    return -ENOSPC;
}

static int minix_mknod(node_t *parent, const char *name, dev_t rdev, int mode,
                       node_t **result)
{
    char filname[MAX_FILENAME + 1];
    if (vfs_permission(parent, MAY_WRITE) < 0) return -EPERM;
    if (minix_namel(filname, name) < 0) return -ENAMETOOLONG;

    superblk_t *sb = parent->sb;
    minix_inode_t *mi = NULL;
    mino_t ino = minix_ialloc(sb);
    if (ino == 0) goto nospace;
    if (minix_eddir(parent, filname, ino) < 0) goto nospace;
    mi = minix_iget(sb, ino);
    mi->mode = mode;
    mi->uid = task_current()->euid;
    mi->size = 0;
    mi->mtime = arch_time_now();
    mi->gid = task_current()->egid;
    mi->nlinks = 1;
    memset(mi->zone, 0, sizeof(mi->zone));
    mi->zone[0] = minix_dev_make(rdev);
    minix_isync(sb, mi, ino);

    node_t *node = minix_nodeget(sb, mi, ino, filname);
    vfs_regst(node, parent);
    *result = node;
    return 0;

nospace:
    if (ino) minix_ifree(sb, ino);
    if (mi) free(mi);
    return -ENOSPC;
}

static int minix_chown(node_t *this, uid_t owner, gid_t group, bool ap)
{
    vfs_m_chown(this, owner, group, ap);
    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;
    mi->uid = owner;
    mi->gid = group;
    minix_isync(sb, mi, this->ino);
    return 0;
}

static int minix_chmod(node_t *this, mode_t mode, bool clrsgid)
{
    /*
     * The mode passed to VFS has already been masked to exclude bits
     * unsupported by Minix v1.
     */
    mode &= 0777;
    vfs_m_chmod(this, mode, clrsgid);
    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;
    mi->mode &= ~0777;
    mi->mode |= mode;
    minix_isync(sb, mi, this->ino);
    return 0;
}

static int minix_destroy(node_t *this)
{
    free(this->pdata);
    this->pdata = NULL;
    return vfs_release(this);
}

/*
 * `this` is not a directory
 */
static int minix_remove(node_t *this)
{
    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;
    if (!minix_isdev(this->mode)) minix_trunc(sb, (mzone_t *)mi->zone, 0);
    minix_eddir(this->parent, this->name, 0);
    minix_ifree(sb, this->ino);

    return 0;
}

#if defined(NATIVE_SYMLINK) || defined(__clangd__)

static int minix_symlink(node_t *parent, const char *name, const char *linkto,
                         node_t **result)
{
    if (vfs_permission(parent, MAY_WRITE) < 0) return -EPERM;
    char filname[MAX_FILENAME + 1];
    int linkto_len = strlen(linkto);
    superblk_t *sb = parent->sb;
    if (minix_namel(filname, name) < 0) return -ENAMETOOLONG;
    if (linkto_len + 1 > BLKSZ) return -ENAMETOOLONG;

    minix_inode_t *mi = NULL;
    mzone_t zno = 0;
    mino_t ino = 0;
    if (!(zno = minix_zalloc(sb))) goto nospace;
    if (!(ino = minix_ialloc(sb))) goto nospace;
    if (minix_eddir(parent, filname, ino) < 0) goto nospace;

    mi = minix_iget(sb, ino);
    /*
     * Note that all the symlinks are of the permission 0777
     * the actual access permission depends on the target file
     */
    mi->mode = S_IFLNK | 0777;
    mi->uid = task_current()->euid;
    mi->size = linkto_len;
    mi->mtime = arch_time_now();
    mi->gid = task_current()->egid;
    mi->nlinks = 1;
    memset(mi->zone, 0, sizeof(mi->zone));
    mi->zone[0] = zno;
    minix_isync(sb, mi, ino);

    buffer_t *linkto_blk = sb_bread(sb, zno);
    memcpy(linkto_blk->blk, linkto, linkto_len);
    bdirty(linkto_blk, true);
    brelse(linkto_blk);

    node_t *node = minix_nodeget(sb, mi, ino, filname);
    vfs_regst(node, parent);
    *result = node;
    return 0;

nospace:
    if (zno) minix_zfree(sb, zno);
    if (ino) minix_ifree(sb, ino);
    if (mi) free(mi);
    return -ENOSPC;
}

static int minix_readlink(node_t *this, char *linkto, size_t *siz)
{
    minix_inode_t *mi = this->pdata;
    superblk_t *sb = this->sb;

    if (!mi->zone[0]) return -EIO;
    buffer_t *linkto_blk = sb_bread(sb, mi->zone[0]);
    if (!linkto_blk) return -EIO;
    size_t linkto_len = mi->size;
    if (linkto_len > BLKSZ) {
        DEBUGK(K_ERROR, "minix symlink (%s) size exceeds BLKSZ\n", this->name);
        return -EIO;
    }

    if (linkto && *siz >= linkto_len) {
        memcpy(linkto, linkto_blk->blk, linkto_len);
        return linkto_len;
    }
    *siz = linkto_len;
    return -ENAMETOOLONG;
}

#endif

static int minix_read(struct fs_openctx *octx, void *buf, size_t siz,
                      size_t offset)
{
    node_t *this = octx->node;
    if (offset >= this->siz) return 0;

    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;

    size_t rem = siz;
    size_t tot = 0;
    while (rem > 0 && offset < mi->size) {
        uint zidx = offset / BLKSZ;
        uint boff = offset % BLKSZ;
        buffer_t *blk = minix_zget(sb, (mzone_t *)mi->zone, zidx);
        if (!blk) break;

        size_t cpysiz = BLKSZ - boff;
        if (cpysiz > rem) cpysiz = rem;
        if (cpysiz > mi->size - offset) cpysiz = mi->size - offset;

        memcpy(buf, blk->blk + boff, cpysiz);
        brelse(blk);
        buf += cpysiz;
        offset += cpysiz;
        tot += cpysiz;
        rem -= cpysiz;
    }
    this->atime = arch_time_now();

    return tot;
}

static int minix_write(struct fs_openctx *octx, void *buf, size_t siz,
                       size_t offset)
{
    node_t *this = octx->node;
    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;

    size_t rem = siz;
    size_t tot = 0;
    char *src = buf;

    while (rem > 0) {
        uint zidx = offset / BLKSZ;
        uint boff = offset % BLKSZ;
        if (zidx >= z9idx_end_ind2(sb)) break;

        buffer_t *blk = minix_zget(sb, (mzone_t *)mi->zone, zidx);
        if (!blk) {
            uint err = minix_zext(sb, (mzone_t *)mi->zone, 1);
            if (err != 0) break;
            blk = minix_zget(sb, (mzone_t *)mi->zone, zidx);
        }

        size_t cpysiz = BLKSZ - boff;
        if (cpysiz > rem) cpysiz = rem;

        memcpy(blk->blk + boff, src, cpysiz);
        bdirty(blk, true);
        brelse(blk);

        src += cpysiz;
        offset += cpysiz;
        tot += cpysiz;
        rem -= cpysiz;
    }

    if (offset > mi->size) {
        this->siz = mi->size = offset;
        mi->mtime = arch_time_now();
        minix_isync(sb, mi, this->ino);
    }

    return tot > 0 ? (int)tot : -ENOSPC;
}

/*
 * sparse file
 *   - trunc - free data immediately
 *   - extend - record size only
 */
static int minix_truncate(node_t *this, size_t len)
{
    superblk_t *sb = this->sb;
    minix_inode_t *mi = this->pdata;
    uint zmax = DIV_ROUND_UP(len, BLKSZ);
    uint zhas = DIV_ROUND_UP(mi->size, BLKSZ);
    if (zmax == zhas)
        return 0;
    else if (zmax < zhas)
        minix_trunc(sb, (mzone_t *)mi->zone, zmax);
    this->siz = mi->size = len;
    minix_isync(sb, mi, this->ino);
    this->mtime = arch_time_now();
    return 0;
}

static int minix_readdir(node_t *dir, dirctx_t *ctx)
{
    if (ctx->stat == ctx_inv) init_ctx(ctx, dir);
    if (ctx->stat == ctx_end) return EOF;
    dir->atime = arch_time_now();

    superblk_t *sb = dir->sb;
    minix_inode_t *mdir = dir->pdata;
    uint zmax = DIV_ROUND_UP(mdir->size, BLKSZ);
    uint emax = mdir->size / sizeof(minix_direct_t) % direnr_perblk;
    uint zidx = ctx->pos / direnr_perblk;
    uint eidx = ctx->pos % direnr_perblk;
    for (; zidx < zmax; zidx++) {
        buffer_t *blk = minix_zget(sb, (mzone_t *)mdir->zone, zidx);
        minix_direct_t *ent = blk->blk;
        for (; eidx < (zidx + 1 != zmax ? direnr_perblk : emax); eidx++) {
            minix_direct_t *ptr = &ent[eidx];
            minix_inode_t *iptr = minix_iget(sb, ptr->ino);
            if (!ptr->ino) continue;
            if (!minix_dir_emit(ctx, ptr, iptr)) {
                ctx->stat = ctx_end;
                brelse(blk);
                return 0;
            }
            ctx->pos++;
        }
        eidx = 0;
        brelse(blk);
    }

    return 0;
}

static int minix_seekdir(node_t *dir, dirctx_t *ctx, size_t *pos)
{
    if (ctx->stat == ctx_inv) init_ctx(ctx, dir);

    minix_inode_t *mdir = dir->pdata;
    uint entmax = mdir->size / sizeof(minix_direct_t);
    if (*pos < entmax) {
        ctx->pos = *pos;
        return 0;
    }

    ctx->pos = entmax - 1;
    return EOF;
}

static int ulog2(uint x)
{
    for (int i = 31; i>= 0 ; i--)
        if ((x >> i) & 1) return i;
    return -1;
}

fs_opts_t MINIX_OP;

int MINIX_INIT(devst_t *dev, buffer_t *blk, superblk_t **super)
{
    minix_super_t *msb = malloc(sizeof(minix_super_t));
    memcpy(msb, blk->blk, SUPER_ONDISK);

    if (msb->magic != MINIX_VER) goto fail;

    superblk_t *sb = malloc(sizeof(superblk_t));
#ifdef FLEXIBLE_BLKSZ
    sb->blksz = msb->block_size;
#else
    sb->blksz = BLKSZ;
#endif
    sb->dev = dev;
    sb->root = NULL;
    sb->op = &MINIX_OP;
    sb->sbi = msb;

    msb->v0_block_size = sb->blksz;
    msb->v0_nodenr_perblk = nodenr_perblk;
    msb->v0_xmapnr_perblk = xmapnr_perblk;
    msb->v0_direnr_perblk = direnr_perblk;
    msb->v0_zone_size = msb->v0_block_size << msb->log_zone_size;
    msb->v0_perlevel_entries = msb->v0_zone_size / sizeof(mzone_t);
    assert(msb->v0_perlevel_entries > 0);
    msb->v0_log_perlevel_entries = ulog2(msb->v0_perlevel_entries);

#ifdef FLEXIBLE_FIRST_DATA_ZONE
    if (msb->firstdatazone_old == 0) {
        unsigned long long blocks =
            minix_inode(msb) + DIV_ROUND_UP(msb->inodes, nodenr_perblk);
        msb->firstdatazone = DIV_ROUND_UP(blocks, msb->v0_zone_size);
    } else {
        msb->firstdatazone = msb->firstdatazone_old;
    }
#endif

    minix_inode_t *root = minix_iget(sb, 1);
    sb->root = minix_nodeget(sb, root, 1, "/");
    sb->root->parent = sb->root;
    sb->root->refer = 1;
    *super = sb;
    return 0;

fail:
    if (msb) free(msb);
    return -EINVAL;
}

fs_opts_t MINIX_OP = {
    .open = minix_open,
    minix_destroy,
    NULL,
    NULL,
    NULL,
    minix_mknod,
#if defined(NATIVE_SYMLINK)
    minix_symlink,
    minix_readlink,
#else
    noopt,
    noopt,
#endif
    minix_chown,
    minix_chmod,
    minix_remove,
    minix_readdir,
    minix_seekdir,
    minix_truncate,
    minix_read,
    minix_write,
    vfs_generic_mmap,
    noopt,
};
