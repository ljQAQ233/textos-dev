#include <textos/dev.h>
#include <textos/dev/blk/part.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/registry.h>

int fs_mount_extract(devst_t *blkdev, node_t **root)
{
    if (blkdev->type != DEV_BLK) return -EINVAL;
    if (blkdev->subtype != DEV_PART) return -EINVAL;
    struct blk_part_info *bpi = blkdev->pdata;
    struct fs_registry *look = fs_registry_get();
    struct superblk *sb;
    for (; look->init; look++) {
        if (look->id == bpi->sysid && (sb = look->init(blkdev))) {
            *root = sb->root;
            return 0;
        }
    }
    return -ENODEV;
}
