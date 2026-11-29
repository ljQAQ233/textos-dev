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

int vfs_destroy(node_t *this, struct fs_openctx *openctx)
{
    ASSERTK(openctx != NULL);
    if (this->opts->_fini_pctx)
        this->opts->_fini_pctx(this, openctx->file_flgs, &openctx->pctx);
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
    return this->opts->remove(this);
}
