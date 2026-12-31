#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/klib/stack.h>
#include <textos/mm.h>

/*
 * 挂载点设计:
 *   - base - 如何挂载?
 *     - dir->child = root, root->parent = dir->parent
 *       - 好处: 查找 .. 的时候可以忽略掉挂载点
 *       - 坏处: 语义混乱 root->name 不方便访问
 *       - 妥协: dir->child = parent, root->parent = dir,
 *               物理文件系统驱动不能直接访问其他 node
 *               readdir 如果要访问 ./.. 交给 vfs_getprt / dir_emit_dot.
 *               这里依靠 node 可以直接获取其父节点的前提是 vfs 树上的节点不会随意回收
 *   - overlay - 被覆盖的挂载点下的目录如果被引用?
 *     - stack_t 驱动
 * 细节:
 *   - stat 挂载点 -> 得到的是 伪根目录 而不是 挂载目录
 */

// mount overlay
typedef struct
{
    stack_t chd;
} mount_t;

struct vfs_mnt_space *vfs_mnt_space_create()
{
    struct vfs_mnt_space *sp = malloc(sizeof(struct vfs_mnt_space));
    sp->mount_point = 0;
    sp->head = 0;
    return sp;
}

int vfs_mount(struct vfs_mnt_space *sp, node_t *dir, superblk_t *sb)
{
    if (!dir->mount) {
        dir->mount = malloc(sizeof(mount_t));
        if (!dir->mount) return -ENOMEM;
    }

    mount_t *mnt = dir->mount;
    stack_push(&mnt->chd, dir->child);
    dir->child = sb->root;
    dir->attr |= FSA_MNT;
    sb->root->parent = dir;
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
    mount_t *mnt = dir->mount;
    node_t *root = dir->child;
    root->parent = root;
    dir->child = stack_top(&mnt->chd),
                 stack_pop(&mnt->chd);
    if (stack_siz(&mnt->chd) == 0)
        dir->attr &= ~FSA_MNT;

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
    if (!(n->attr & FSA_MNT)) return false;
    for (struct vfs_mnt_entry *e = sp->head; e; e = e->next) {
        if (e->dir == n) return true;
    }
    return false;
}

bool vfs_isaroot(struct vfs_mnt_space *sp, node_t *n)
{
    return n->parent == n;
}
