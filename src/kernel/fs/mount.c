#include <textos/dev.h>
#include <textos/dev/blk/part.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/registry.h>
#include <textos/klib/string.h>

/**
 * @brief extract filesystem superblock `super` located in `blkdev`
 *
 * @param blkdev device hosting the fs, null indicating a pseudo fs
 * @param fstype filesystem type string
 * @param super pointer to superblock returned
 * @return zero returned on successful extraction
 */
int fs_super_extract(devst_t *blkdev, const char *fsname, superblk_t **super)
{
    if (!(blkdev || fsname)) return -EINVAL;
    if (blkdev && blkdev->type != DEV_BLK) return -EINVAL;
    if (blkdev && blkdev->subtype != DEV_PART) return -EINVAL;

    int errno = 0;
    struct blk_part_info *bpi = blkdev ? blkdev->pdata : NULL;
    struct fs_registry *look = fs_registry_get();
    struct superblk *sb;
    for (; look->init; look++) {
        bool ok_id = !bpi || look->id == bpi->sysid;
        bool ok_type = !fsname || strcmp(fsname, look->name) == 0;
        if (ok_id && ok_type) {
            errno = look->init(blkdev, &sb);
            if (errno < 0) {
                DEBUGK(K_DEBUG, "mount %s: %s matched but failed = %d\n",
                       blkdev->name, look->name, errno);
                continue;
            }
            *super = sb;
            return 0;
        }
    }
    if (errno < 0) return errno;
    DEBUGK(K_DEBUG, "mount %s: unable to match %s\n", blkdev->name,
           fsname ? fsname : "(auto-detect)");
    return -ENODEV;
}
