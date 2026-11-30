#include <textos/errno.h>
#include <textos/fs.h>

int vfs_read(node_t *this, void *buffer, size_t siz, size_t offset,
             struct fs_openctx *openctx)
{
    ASSERTK(openctx != NULL);
    return this->opts->read(this, buffer, siz, offset, openctx);
}

int vfs_write(node_t *this, void *buffer, size_t siz, size_t offset,
              struct fs_openctx *openctx)
{
    ASSERTK(openctx != NULL);
    return this->opts->write(this, buffer, siz, offset, openctx);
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

int vfs_close(node_t *this, struct fs_openctx *openctx)
{
    ASSERTK(openctx != NULL);
    int ret = 0;
    if (this->opts->_fini_pctx)
        ret = this->opts->_fini_pctx(this, openctx->file_flgs,
                                     &openctx->pctx);
    list_remove(&openctx->l_ctx_all);
    return ret;
}

int vfs_destroy(node_t *this)
{
    return this->opts->destroy(this);
}

int vfs_truncate(node_t *this, size_t offset)
{
    return this->opts->truncate(this, offset);
}

int vfs_remove(node_t *this)
{
    if (vfs_permission(vfs_getprt(this), MAY_WRITE | MAY_EXEC) < 0) //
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
