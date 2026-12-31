#include "textos/type.h"
#include <textos/boot.h>
#include <textos/cmdline.h>
#include <textos/dev.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>
#include <textos/fs/super.h>

__CMDLINE_USED("root");

extern bool __vfs_rootset(node_t *root);

extern int __fs_init_tmpfs(devst_t *null, superblk_t **);
extern int __fs_init_procfs(devst_t *null, superblk_t **);
extern int __fs_init_sockfs(devst_t *null, superblk_t **);

static devst_t *lookup_fakepath(const char *fake)
{
    const char *p = fake;
    if (strncmp(p, "/dev/", 5) == 0) p += 5;
    return dev_lookup_name(p);
}

void initproc_mnt()
{
    dev_debug_list();
    char *initrd = 0;
    superblk_t *syssb;
    if (initrd) {
        int ret = __fs_init_tmpfs(0, &syssb);
        if (ret < 0) PANIC("temporary rootfs cannot be initialized\n");
    } else {
        char *name = cmdline_get_str_or("root", BOOT_DEV_PATH_ROOT);
        devst_t *blkdev = lookup_fakepath(name);
        if (!blkdev) PANIC("root device (%s) not found\n", name);
        int ret = fs_super_extract(blkdev, NULL, &syssb);
        if (ret < 0) PANIC("no partition recognized on %s\n", name);
        cmdline_free_str(name);
    }
    __vfs_rootset(syssb->root);

#define mount_to(dev, to, init, mode)                                    \
    do {                                                                 \
        superblk_t *sb;                                                  \
        int err = init(dev, &sb);                                        \
        if (err < 0) PANIC("failed mount " #to);                         \
        vfs_mount_to(task_current()->cwd_space, to, sb, mode | S_IFDIR); \
    } while (0)

    mount_to(0, "/tmp", __fs_init_tmpfs, S_IRWXG | S_IRWXU | S_IRWXO);
    mount_to(0, "/dev", __fs_init_tmpfs, S_IRWXG | S_IRWXU | S_IRWXO);
    mount_to(0, "/proc", __fs_init_procfs,
             S_IRGRP | S_IXGRP | S_IRUSR | S_IXUSR | S_IROTH | S_IXOTH);

    {
        superblk_t *sock_sb;
        __fs_init_sockfs(0, &sock_sb);
        (void)sock_sb;
    }
}
