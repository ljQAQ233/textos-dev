#include <textos/boot.h>
#include <textos/cmdline.h>
#include <textos/dev.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>
#include <textos/fs/mount.h>

__CMDLINE_USED("root");

extern bool __vfs_rootset(node_t *root);

extern superblk_t *__fs_init_tmpfs(devst_t *null);
extern superblk_t *__fs_init_procfs(devst_t *null);
extern superblk_t *__fs_init_sockfs(devst_t *null);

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
        syssb = __fs_init_tmpfs(0);
        if (!syssb) PANIC("temporary rootfs cannot be initialized\n");
    } else {
        char *name = cmdline_get_str_or("root", BOOT_DEV_PATH_ROOT);
        devst_t *blkdev = lookup_fakepath(name);
        if (!blkdev) PANIC("root device (%s) not found\n", name);
        int ret = fs_mount_extract(blkdev, &syssb);
        if (ret < 0) PANIC("no partition recognized on %s\n", name);
        cmdline_free_str(name);
    }
    __vfs_rootset(syssb->root);

    vfs_mount_to("/tmp", __fs_init_tmpfs(0),
                 S_IFDIR | S_IRWXG | S_IRWXU | S_IRWXO);
    vfs_mount_to("/dev", __fs_init_tmpfs(0),
                 S_IFDIR | S_IRWXG | S_IRWXU | S_IRWXO);
    vfs_mount_to("/proc", __fs_init_procfs(0),
                 S_IFDIR | S_IRGRP | S_IXGRP | S_IRUSR | S_IXUSR | S_IROTH |
                     S_IXOTH);
    __fs_init_sockfs(0);
}
