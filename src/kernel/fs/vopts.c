#include <textos/errno.h>
#include <textos/fs.h>

int vfs_read(struct fs_openctx *octx, void *buffer, size_t siz, size_t offset)
{
    ASSERTK(octx != NULL);
    return octx->node->opts->read(octx, buffer, siz, offset);
}

int vfs_write(struct fs_openctx *octx, void *buffer, size_t siz, size_t offset)
{
    ASSERTK(octx != NULL);
    return octx->node->opts->write(octx, buffer, siz, offset);
}

void vfs_node_refer(node_t *this)
{
    this->refer++;
}

void vfs_node_unref(node_t *this)
{
    ASSERTK(this->refer > 0);
    if (--this->refer == 0)
        vfs_destroy(this);
}

int vfs_close(struct fs_openctx *octx)
{
    ASSERTK(octx != NULL);
    node_t *this = octx->node;
    int ret = 0;
    if (this->opts->_fini_pctx)
        ret = this->opts->_fini_pctx(this, octx->file_flgs, &octx->pctx);
    list_remove(&octx->l_ctx_all);
    return ret;
}

int vfs_destroy(node_t *this)
{
    return this->opts->destroy(this);
}

int vfs_truncate(struct fs_openctx *octx, size_t offset)
{
    return octx->node->opts->truncate(octx->node, offset);
}

int vfs_remove(struct fs_openctx *octx)
{
    node_t *this = octx->node;
    if (vfs_permission(vfs_getprt(octx->sp, this), MAY_WRITE | MAY_EXEC) < 0)
        return -EPERM;
    this->attr |= FSA_DEAD;
    int ret = this->opts->remove(this);
    if (ret < 0) {
        this->attr &= ~FSA_DEAD;
        return ret;
    }
    vfs_unreg(this);
    vfs_node_unref(this);
    return 0;
}
