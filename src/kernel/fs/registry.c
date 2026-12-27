#include <textos/fs.h>
#include <textos/fs/registry.h>

extern int __fs_init_fat32(devst_t *dev, superblk_t **super);
extern int __fs_init_minix(devst_t *dev, superblk_t **super);
extern int __fs_init_tmpfs(devst_t *null, superblk_t **super);
extern int __fs_init_procfs(devst_t *null, superblk_t **super);

// clang-format off
static struct fs_registry registry[] = {
    [FS_FAT32]  = { "fat32", 0xc,  __fs_init_fat32, 0},
    [FS_MINIX]  = { "minix", 0x81, __fs_init_minix, 0},
    [FS_TMPFS]  = { "tmp",   -1,   __fs_init_tmpfs, 1},
    [FS_PROCFS] = { "proc",  -1,   __fs_init_procfs, 1},
    [FS_END]    = { "endsym", 0,   NULL},
};
// clang-format on

struct fs_registry *fs_registry_get()
{
    return registry;
}
