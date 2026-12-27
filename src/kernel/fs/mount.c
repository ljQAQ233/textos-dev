#include <textos/dev.h>
#include <textos/dev/blk/part.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/registry.h>
#include <textos/fs/super.h>
#include <textos/klib/hlist.h>
#include <textos/klib/string.h>

struct cache
{
    struct fs_registry *reg;
    struct superblk *sb;
    struct hlist_node hlist;
};

// holds all initialized super blocks
static struct hlist_head cache = HLIST_INIT();

static bool find_cache(devst_t *blkdev, struct cache **result)
{
    struct cache *c;
    struct hlist_node *ptr;
    HLIST_FOREACH(ptr, &cache)
    {
        c = CR(ptr, struct cache, hlist);
        bool ok_dev = !blkdev || blkdev == c->sb->dev;
        if (ok_dev) {
            *result = c;
            return true;
        }
    }
    return false;
}

/**
 * @brief extract filesystem superblock `super` located in `blkdev`
 *
 * @param blkdev device hosting the fs, null indicating a pseudo fs
 * @param fsname filesystem type string
 * @param super pointer to superblock returned
 * @return zero returned on successful extraction
 */
int fs_super_extract(devst_t *blkdev, const char *fsname, superblk_t **super)
{
    if (!(blkdev || fsname)) return -EINVAL;
    if (blkdev && blkdev->type != DEV_BLK) return -EINVAL;
    if (blkdev && blkdev->subtype != DEV_PART) return -EINVAL;

    int errno = 0;
    struct cache *c;
    struct superblk *sb;
    struct fs_registry *look;
    struct blk_part_info *bpi = blkdev ? blkdev->pdata : NULL;

    // lookup cache and try to match fsname (filesystemtype)
    if (blkdev && find_cache(blkdev, &c)) {
        bool ok_name = !fsname || strcmp(fsname, c->reg->name) == 0;
        if (ok_name) {
            *super = c->sb;
            return 0;
        } else {
            DEBUGK(K_DEBUG, "mount %s: bad type: expected %s, got %s\n",
                   blkdev->name, c->reg->name, fsname, errno);
            return -EINVAL;
        }
    }

    c = malloc(sizeof(struct cache));
    if (!c) return -ENOMEM;

    look = fs_registry_get();
    for (; look->init; look++) {
        bool ok_id = !bpi || look->id == bpi->sysid;
        bool ok_dev = look->is_pesudo ? true : blkdev != NULL;
        bool ok_name = !fsname || strcmp(fsname, look->name) == 0;
        if (ok_id && ok_dev && ok_name) {
            errno = look->init(blkdev, &sb);
            if (errno < 0) {
                DEBUGK(K_DEBUG, "mount %s: %s matched but failed = %d\n",
                       blkdev->name, look->name, errno);
                continue;
            }
            c->sb = sb;
            c->reg = look;
            hlist_add(&cache, &c->hlist);

            *super = sb;
            return 0;
        }
    }
    free(c);
    if (errno < 0) return errno;
    DEBUGK(K_DEBUG, "mount %s: unable to match %s\n",
           blkdev ? blkdev->name : "pesudo", fsname ? fsname : "(auto-detect)");
    return -ENODEV;
}
