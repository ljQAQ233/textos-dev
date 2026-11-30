#include <textos/fs.h>
#include <textos/mm.h>
#include <textos/dev.h>
#include <textos/errno.h>
#include <textos/fs/internal.h>
#include <textos/dev/buffer.h>
#include <textos/klib/stack.h>
#include <textos/klib/string.h>

static inline devst_t *dev_extract(node_t *node)
{
    uint ma = major(node->rdev);
    uint mi = minor(node->rdev);
    return dev_lookup_nr(ma, mi);
}

static int dev_ioctl(node_t *this, int req, void *argp, struct fs_openctx *openctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    return dev->op->ioctl(dev, req, argp, openctx);
}

static int dev_read(node_t *this, void *buf, size_t siz, size_t offset,
                    struct fs_openctx *openctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    if (dev->type == DEV_CHAR) // chardev
        return dev->op->read(dev, buf, siz, openctx);

    int blksiz;
    dev->op->ioctl(dev, BLKSSZGET, &blksiz);
    int blk = offset / blksiz;
    int off = offset % blksiz;

    // 在 fat32 中写过这样的代码
    // off 是 src 在块中的偏移, 只有第一个读取的块可能 off != 0
    // 每一次最大读取的字节数就是块的大小
    // 对于最后一个块, 可能不会完全读取, 所以取最小 siz
    buffer_t *b;
    for (int rem = siz ; rem ; blk++) {
        b = bread(dev, blksiz, blk);

        int cpy = MIN(off != 0 ? blksiz - off : blksiz, rem);
        memcpy(buf, b->blk + off, cpy);
        rem -= cpy;
        off = 0;

        brelse(b);
    }
    return siz;
}

static int dev_write(node_t *this, void *buf, size_t siz, size_t offset,
                     struct fs_openctx *openctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    if (dev->type == DEV_CHAR) // chardev
        return dev->op->write(dev, buf, siz, openctx);

    int blksiz;
    dev->op->ioctl(dev, BLKSSZGET, &blksiz);
    int blk = offset / blksiz;
    int off = offset % blksiz;

    buffer_t *b;
    for (int rem = siz ; rem ; blk++) {
        b = bread(dev, blksiz, blk);

        int cpy = MIN(off != 0 ? blksiz - off : blksiz, rem);
        memcpy(b->blk + off, buf, cpy);
        rem -= cpy;
        off = 0;

        bdirty(b, true);
        brelse(b);
    }
    return siz;
}

static int dev_destroy(node_t *this)
{
    return vfs_release(this);
}

static int dev_init_pctx(node_t *this, u64 file_flgs, void **pctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    if (!dev->op->_init_pctx) return 0;
    return dev->op->_init_pctx(dev, pctx);
}

static int dev_fini_pctx(node_t *this, u64 file_flgs, void **pctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    if (!dev->op->_fini_pctx) return 0;
    return dev->op->_fini_pctx(dev, pctx);
}

static void *dev_mmap(node_t *this, vm_region_t *vm, struct fs_openctx *openctx)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return MRET(-EINVAL);
    return dev->op->mmap(dev, vm);
}

static int dev_poll_setup(node_t *this, struct fs_poller *poller)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    return dev->op->poll_setup(dev, poller);
}

static int dev_poll_teardown(node_t *this, struct fs_poller *poller)
{
    devst_t *dev = dev_extract(this);
    if (!dev) return -EINVAL;
    return dev->op->poll_teardown(dev, poller);
}

fs_opts_t __vfs_dev_op = {
    .open = NULL, /* open */
    dev_destroy,  /* destroy */
    dev_init_pctx,
    dev_fini_pctx,
    NULL,
    noopt, /* mknod */
    noopt, /* symlink */
    noopt, /* readlink */
    noopt, /* chown */
    noopt, /* chmod */
    noopt, /* remove */
    noopt, /* readdir */
    noopt, /* seekdir */
    noopt, /* truncate */
    dev_read,
    dev_write,
    dev_mmap,
    dev_ioctl,
    dev_poll_setup,
    dev_poll_teardown,
};

int vfs_drift_cb_dev_open(node_t *this, u64 args)
{
    this->opts = &__vfs_dev_op;
    return 0;
}
