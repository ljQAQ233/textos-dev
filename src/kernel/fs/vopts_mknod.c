#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/task.h>

extern fs_opts_t __vfs_dev_op;

/*
 * if dev is a network device it also mknods, the precondition
 * is that it is called by the kernel... instead of mknod syscall!
 */
int vfs_mknod(const char *path, dev_t dev, int mode)
{
    assert(S_ISCHR(mode) || S_ISBLK(mode) || S_ISFIFO(mode) || S_ISSOCK(mode));
    int ret;
    node_t *nod;
    struct fs_openctx octx = {0};
    octx.sp = task_current()->cwd_space;
    octx.parent = task_current()->cwd;
    octx.path = path;
    ret = vfs_walkd(&octx);
    if (ret < 0) return ret;
    node_t *dir = octx.node;
    const char *name = octx.path;

    octx.parent = dir;
    ret = vfs_open(&octx);
    if (ret >= 0) return -EEXIST;
    ret = dir->sb->op->mknod(dir, name, dev, mode, &nod);
    if (ret < 0) return ret;
    nod->opts = &__vfs_dev_op;
    return ret;
}
