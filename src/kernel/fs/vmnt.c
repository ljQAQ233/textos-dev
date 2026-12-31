#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/mm.h>
#include <textos/mm/heap.h>

struct vfs_mnt_space *vfs_mnt_space_create()
{
    struct vfs_mnt_space *sp = malloc(sizeof(struct vfs_mnt_space));
    sp->head = NULL;
    return sp;
}

int vfs_mount(struct vfs_mnt_space *sp, node_t *dir, superblk_t *sb)
{
    struct vfs_mnt_entry *e = malloc(sizeof(*e));
    if (!e) return -ENOMEM;
    e->root = sb->root;
    e->mount_point = dir;
    e->next = sp->head;
    sp->head = e;

    return 0;
}

int vfs_mount_to(struct vfs_mnt_space *sp, char *path, superblk_t *sb, int mode)
{
    int ret = 0;
    struct fs_openctx octx = {0};
    octx.sp = sp;
    octx.path = path;
    octx.file_flgs = O_DIRECTORY | O_CREAT;
    octx.mode = mode;

    ret = vfs_open(&octx);
    if (ret < 0) return ret;

    return vfs_mount(sp, octx.node, sb);
}

int vfs_umount(struct vfs_mnt_space *sp, node_t *dir)
{
    struct vfs_mnt_entry **pp = &sp->head;
    while (*pp && (*pp)->mount_point != dir)
        pp = &(*pp)->next;
    if (!*pp) return -EINVAL;

    struct vfs_mnt_entry *e = *pp;
    *pp = e->next;
    free(e);

    return 0;
}

bool vfs_ismount(struct vfs_mnt_space *sp, node_t *n)
{
    /*
     * if we allow a filesystem to be mounted for many times, merely depending
     * on this tag is not sufficient, take an example. we have a fat32 fs 'A':
     * A -> /mnt/a, /mnt/b
     * proc -> /mnt/a/proc
     * what if we access /mnt/b/proc?
     */
    return vfs_mnt_find(sp, n) != NULL;
}

bool vfs_isaroot(struct vfs_mnt_space *sp, node_t *n)
{
    return vfs_mnt_find_root(sp, n) != NULL;
}

struct vfs_mnt_entry *vfs_mnt_find(struct vfs_mnt_space *sp,
                                   node_t *mount_point)
{
    for (struct vfs_mnt_entry *e = sp->head; e; e = e->next)
        if (e->mount_point == mount_point) return e;
    return NULL;
}

struct vfs_mnt_entry *vfs_mnt_find_root(struct vfs_mnt_space *sp,
                                        node_t *root)
{
    for (struct vfs_mnt_entry *e = sp->head; e; e = e->next)
        if (e->root == root) return e;
    return NULL;
}
