#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/internal.h>

static int _vfs_open(struct vfs_mnt_space *sp, node_t *dir, node_t **node,
                     const char *path, u64 args, int mode)
{
    int ret = 0;
    node_t *res;

    if (!path[0] || fs_name_cmp(path, ".")) {
        res = dir;
        goto fini;
    } else if (fs_name_cmp(path, "..")) {
        res = vfs_getprt(sp, dir);
        goto fini;
    }

    res = vfs_exist(dir, path);
    if (!res) {
        ret = dir->sb->op->open(dir, path, args, mode, &res);
        if (ret < 0) goto fini;
    }

    if (vfs_ismount(sp, res)) {
        if (~args & FS_GAINMNT) {
            struct vfs_mnt_entry *e = vfs_mnt_find(sp, res);
            res = e->root;
        }
    }
    if (S_ISLNK(res->mode) && !(args & FS_GAINLNK)) {
        char *linkto;
        size_t linkto_len;
        struct fs_openctx fakectx = {0};
        ret = vfs_readlink_auto(res, &linkto, &linkto_len);
        if (ret < 0) goto fini;
        fakectx.sp = sp;
        fakectx.parent = dir;
        fakectx.path = linkto;
        fakectx.file_flgs = FS_GAIN;
        fakectx.mode = 0;
        ret = vfs_open(&fakectx);
        res = fakectx.node;
        free(linkto);
        if (ret < 0) goto fini;
    }

fini:
    *node = ret < 0 ? NULL : res;
    return ret;
}

int vfs_walkd(struct fs_openctx *octx)
{
    struct vfs_mnt_space *sp = octx->sp;
    const char *p = octx->path;
    node_t *start = octx->parent;
    if (!start) start = __vfs_root;
    if (p[0] == '/') start = __vfs_root;
    while (*p == '/')
        p++;
    int ret = 0;
    node_t *cur = start;
    for (;;) {
        char *nxt = fs_path_next(p);
        node_t *chd;
        if (!nxt[0]) break;
        if (!S_ISDIR(cur->mode)) {
            ret = -ENOTDIR;
            goto end;
        }
        if ((ret = vfs_permission(cur, MAY_EXEC)) < 0) goto end;
        ret = _vfs_open(sp, cur, &chd, p, FS_GAIN, 0);
        if (ret < 0) goto end;

        cur = chd;
        p = nxt;
    }

end:
    octx->path = p;
    octx->node = ret < 0 ? NULL : cur;
    return ret;
}

extern fs_opts_t __vfs_dev_op;
extern fs_opts_t __vfs_pipe_op;

int vfs_open(struct fs_openctx *octx)
{
    int ret = 0;
    const char *path = octx->path;
    node_t *dir = NULL;
    node_t *res = NULL;

    octx->node = NULL;
    ret = vfs_walkd(octx);
    if (ret < 0) goto end;
    dir = octx->node;
    ret =
        _vfs_open(octx->sp, dir, &res, octx->path, octx->file_flgs, octx->mode);
    if (ret < 0) goto end;
    if (res && !(octx->file_flgs & FS_GAIN)) {
        int want = 0;
        switch (octx->file_flgs & O_ACCMODE) {
        case O_RDONLY:
            want = MAY_READ;
            break;
        case O_WRONLY:
            want = MAY_WRITE;
            break;
        case O_RDWR:
            want = MAY_READ | MAY_WRITE;
            break;
        }
        if ((ret = vfs_permission(res, want)) < 0) goto end;
        if (!S_ISDIR(res->mode) && octx->file_flgs & O_DIRECTORY)
            ret = -ENOTDIR;
        else if (S_ISDIR(res->mode) && !(octx->file_flgs & O_DIRECTORY))
            ret = -EISDIR;
        if (S_ISLNK(dir->mode) && (octx->file_flgs & O_NOFOLLOW)) {
            // If path names a symbolic link, fail and set errno to [ELOOP]
            ret = -ELOOP;
        }
    }
end:
    if (ret < 0) {
        DEBUGK(K_INFO, "open '%s' = %d\n", path, ret);
        octx->node = NULL;
        return ret;
    }

    octx->node = res;

    if (S_ISCHR(res->mode) || S_ISBLK(res->mode))
        vfs_drift_cb_dev_open(res, octx->file_flgs);
    else if (S_ISFIFO(res->mode))
        vfs_drift_cb_pipe_open(res, octx->file_flgs);

    octx->pctx = NULL;
    list_init(&octx->l_ctx_all);
    list_init(&octx->r_pollers);
    if (!(octx->file_flgs & FS_NOPCTX)) {
        if (res->opts->_init_pctx) {
            ret = res->opts->_init_pctx(res, octx->file_flgs, &octx->pctx);
            if (ret < 0) octx->node = NULL;
            list_insert(&res->r_ctx_all, &octx->l_ctx_all);
        }
    }
    return ret;
}
