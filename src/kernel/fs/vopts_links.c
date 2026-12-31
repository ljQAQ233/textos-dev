#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/mm/heap.h>
#include <textos/task.h>

int vfs_symlink(const char *path, const char *linkto, node_t **result)
{
    int ret;
    struct fs_openctx octx = {0};
    octx.sp = task_current()->cwd_space;
    octx.path = path;

    ret = vfs_walkd(&octx);
    if (ret < 0) goto fail;

    ret = octx.node->opts->symlink(octx.node, octx.path, linkto, result);
fail:
    return ret;
}

int vfs_readlink(node_t *this, char *linkto, size_t *siz)
{
    ASSERTK(siz != NULL);
    return this->opts->readlink(this, linkto, siz);
}

int vfs_readlink_auto(node_t *this, char **linkto, size_t *siz)
{
    int ret;
    char *buf = NULL;
    size_t bufsz = 0;

    ret = this->opts->readlink(this, buf, &bufsz);
    if (ret != -ENAMETOOLONG) {
        goto fail_getsize;
    }

    buf = malloc(bufsz + 1);
    if (!buf) {
        ret = -ENOMEM;
        goto fail_malloc;
    }
    ret = this->opts->readlink(this, buf, &bufsz);
    if (ret >= 0) buf[ret] = '\0';

fail_malloc:
    *linkto = buf;
    *siz = bufsz;
fail_getsize:
    return ret;
}
