#include <textos/dev.h>
#include <textos/dev/buffer.h>
#include <textos/errno.h>

#include "minix.h"

int __fs_init_minix(devst_t *dev, superblk_t **super)
{
    buffer_t *blk;
    u16 *pmagic;
    int ret;
    blk = bread(dev, 1024, 1);
    if (blk == NULL) {
        DEBUGK(K_ERROR, "cannot read minix superblock\n");
        return -EIO;
    }

    pmagic = (u16 *)(blk->blk + V1_SUPER_MAGIC_OFFSET);
    if (*pmagic == MINIX_V1) {
        ret = __fs_init_minix1(dev, blk, super);
    } else if (*pmagic == MINIX_V2) {
        ret = -ENODEV;
    } else {
        pmagic = (u16 *)(blk->blk + V3_SUPER_MAGIC_OFFSET);
        if (*pmagic == MINIX_V3)
            ret = __fs_init_minix3(dev, blk, super);
        else
            ret = -EINVAL;
    }
    brelse(blk);
    return ret;
}
