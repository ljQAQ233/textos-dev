#include <textos/dev.h>
#include <textos/errno.h>
#include <textos/file.h>
#include <textos/fs.h>
#include <textos/fs/pipe.h>
#include <textos/klib/string.h>
#include <textos/limits.h>
#include <textos/mm.h>
#include <textos/syscall.h>
#include <textos/task.h>

int fd_get(int min)
{
    file_t **ft = task_current()->files;
    for (int i = min; i < MAX_FILE; i++)
        if (!ft[i]) return i;
    return -EMFILE;
}

int fd_verify(int fd)
{

    if (fd < 0) return -1;
    if (fd >= MAX_FILE) return -1;
    if (!task_current()->files[fd]) return -1;
    return true;
}

int file_get(int *new, file_t **file, int min)
{
    file_t **ft = task_current()->files;
    int fd = fd_get(min);
    if (!(ft[fd] = malloc(sizeof(file_t)))) return -ENOMEM;
    *file = ft[fd];
    return *new = fd;
}

int file_put(int fd)
{
    file_t **ft = task_current()->files;
    if (!ft[fd]) return -EMFILE;
    free(ft[fd]);
    ft[fd] = NULL;
    return 0;
}

#define from_fd(fd, file)                 \
    if (fd_verify(fd) < 0) return -EBADF; \
    file = task_current()->files[fd]

static inline void octx_init_cwd(struct fs_openctx *octx, const char *path,
                                 u64 flgs, int mode)
{
    *octx = (struct fs_openctx){
        .sp = task_current()->cwd_space,
        .parent = task_current()->cwd,
        .path = path,
        .file_flgs = flgs,
        .mode = mode,
    };
}

__SYSCALL_DEFINE3(int, open, char *, path, int, flgs, int, mode)
{
    node_t *node = NULL;
    file_t *file;
    size_t off = 0;
    mode &= 0777;

    int fd;
    int ret;
    if (file_get(&fd, &file, 0) < 0)
        return -EMFILE;

    struct fs_openctx *octx = &file->openctx;
    octx_init_cwd(octx, path, flgs, mode);
    if ((ret = vfs_open(octx)) < 0)
        goto fail;
    node = octx->node;
    vfs_node_refer(node);

    if (flgs & (O_WRONLY | O_RDWR))
    {
        if (flgs & O_TRUNC)
            vfs_truncate(octx, 0);
    }
    else if (flgs & O_APPEND)
    {
        ret = -EINVAL;
        goto fail;
    }

    dirctx_t *dirctx = NULL;
    if (flgs & O_DIRECTORY)
    {
        dirctx = malloc(sizeof(dirctx_t));
        dirctx->space = octx->sp;
        dirctx->stat = ctx_inv;
    }

    file->refer = 1;
    file->offset = off;
    file->node = node;
    file->dirctx = dirctx;
    file->flgs = flgs;
    return fd;

fail:
    if (node) {
        vfs_close(octx);
        vfs_node_unref(node);
    }
    file_put(fd);
    return ret;
}

int dup2(int old, int new);

__SYSCALL_DEFINE3(int, fcntl, int, fd, int, cmd, long, arg)
{
    file_t *file;
    from_fd(fd, file);

    switch (cmd)
    {
    case F_DUPFD:
        {
            int newfd;
            int ret = file_get(&newfd, &file, arg);
            if (ret < 0)
                return fd;
            return dup2(fd, newfd);
        }
    case F_GETFD:
        {
            return file->fdfl;
        }
    case F_SETFD:
        {
            int fdfl = (int)arg;
            file->fdfl = fdfl;
            return 0;
        }
    case F_GETFL:
        {
            return file->flgs;
        }
    case F_SETFL:
        {
            int mask = O_APPEND | 0;
            int flgs = (int)arg & mask;
            file->flgs &= ~mask;
            file->flgs |= flgs;
            file->openctx.file_flgs = file->flgs;
            return 0;
        }
    case F_GETLK:
    case F_SETLK:
    case F_SETLKW:
    case F_SETOWN:
    case F_GETOWN:
    case F_SETSIG:
    case F_GETSIG:
        return -ENOSYS;
    }
    return -EINVAL;
}

/*
 * NOTE: actually the dev file uses the op of the
 *       filesystem in which it locates.
 */
__SYSCALL_DEFINE3(ssize_t, read, int, fd, void *, buf, size_t, cnt)
{
    file_t *file;
    from_fd(fd, file);

    if (file->flgs & O_DIRECTORY)
        return -EISDIR;

    int accm = file->flgs & O_ACCMODE;
    if (accm == O_WRONLY)
        return -EBADF;

    int ret = vfs_read(&file->openctx, buf, cnt, file->offset);
    if (ret < 0)
        return ret;
    
    file->offset += ret;
    return ret;
}

__SYSCALL_DEFINE3(ssize_t, readv, int, fd, const iovec_t *, iov, int, iovcnt)
{
    file_t *file;
    from_fd(fd, file);

    if (file->flgs & O_DIRECTORY)
        return -EISDIR;
    
    if (!iov || iovcnt < 0 || iovcnt >= IOV_MAX)
        return -EINVAL;

    int accm = file->flgs & O_ACCMODE;
    if (accm == O_WRONLY)
        return -EBADF;

    size_t oldoff = file->offset;
    ssize_t sum = 0;
    ssize_t ret = 0;
    for (int i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len == 0) continue;
        if (iov[i].iov_base == NULL) {
            ret = -EINVAL;
            goto rollback;
        }
        ret = vfs_read(&file->openctx, iov[i].iov_base, iov[i].iov_len,
                       file->offset);
        if (ret < 0) goto rollback;
        if (ret == 0) break;
        sum += ret;
        file->offset += ret;
    }

    return sum;

rollback:
    file->offset = oldoff;
    return ret;
}

// todo: max size limited
__SYSCALL_DEFINE3(ssize_t, write, int, fd, void *, buf, size_t, cnt)
{
    file_t *file;
    from_fd(fd, file);

    int accm = file->flgs & O_ACCMODE;
    if (accm == O_RDONLY)
        return -EBADF;

    size_t off;
    if (file->flgs & O_APPEND)
        off = file->node->siz;
    else
        off = file->offset;

    int ret = vfs_write(&file->openctx, buf, cnt, off);
    if (ret < 0)
        return ret;
    
    file->offset = off + ret;
    return ret;
}

__SYSCALL_DEFINE3(ssize_t, writev, int, fd, const iovec_t *, iov, int, iovcnt)
{
    file_t *file;
    from_fd(fd, file);

    if (file->flgs & O_DIRECTORY)
        return -EISDIR;
    
    if (!iov || iovcnt < 0 || iovcnt >= IOV_MAX)
        return -EINVAL;

    int accm = file->flgs & O_ACCMODE;
    if (accm == O_RDONLY)
        return -EBADF;

    size_t off;
    if (file->flgs & O_APPEND)
        off = file->node->siz;
    else
        off = file->offset;
    size_t oldoff = off;
    ssize_t sum = 0;
    int ret = 0;
    for (int i = 0; i < iovcnt; i++) {
        if (iov[i].iov_len == 0) continue;
        if (iov[i].iov_base == NULL) {
            ret = -EINVAL;
            goto rollback;
        }
        ret = vfs_write(&file->openctx, iov[i].iov_base, iov[i].iov_len, off);
        if (ret < 0) {
            if (ret != -ENOSPC) goto rollback;
            ret = 0;
        }
        if (ret == 0) break;
        sum += ret;
        off += ret;
        file->offset += ret;
    }

    return sum;

rollback:
    file->offset = oldoff;
    vfs_truncate(&file->openctx, oldoff);
    return ret;
}

__SYSCALL_DEFINE3(ssize_t, readdir, int, fd, void *, buf, size_t, mx)
{
    file_t *file;
    from_fd(fd, file);

    int accm = file->flgs & O_ACCMODE;
    if (accm == O_WRONLY)
        return -EBADF;

    dirctx_t *ctx = file->dirctx;
    ctx->buf = buf;
    ctx->bufmx = mx;
    ctx->bufused = 0;
    ctx->bufents = 0;

    if (file->node->opts->readdir(file->node, ctx) < 0)
        return EOF;

    file->offset = ctx->pos;
    return ctx->bufused;
}

/**
 * @param ino    unused yet
 * @param type   unused yet
 */
bool dir_emit(dirctx_t *ctx, const char *name, size_t len, u64 ino,
              unsigned type)
{
    size_t siz = sizeof(dir_t) + len + 1;
    if (ctx->bufused + siz > ctx->bufmx) return false;
    dir_t *dir = ctx->buf;
    dir->idx = ctx->pos;
    dir->type = type;
    dir->ino = ino;
    dir->siz = siz;
    memcpy(dir->name, name, len);
    dir->name[len] = '\0';

    // unlikely
    if (len > NAME_MAX)
        DEBUGK(
            K_ERROR,
            "emit: length of dir entry '%s' exceeds NAME_MAX = %d, pid = %d\n",
            name, NAME_MAX, task_current()->pid);

    ctx->bufused += siz;
    ctx->buf += siz;
    return true;
}

unsigned dir_get_type(mode_t mode)
{
    if (S_ISREG(mode))
        return DT_REG;
    else if (S_ISDIR(mode))
        return DT_DIR;
    else if (S_ISLNK(mode))
        return DT_LNK;
    else if (S_ISCHR(mode))
        return DT_CHR;
    else if (S_ISBLK(mode))
        return DT_BLK;
    else if (S_ISFIFO(mode))
        return DT_FIFO;
    else if (S_ISSOCK(mode))
        return DT_SOCK;
    else
        return DT_UNKNOWN;
}

bool dir_emit_node(dirctx_t *ctx, node_t *n)
{
    int type = dir_get_type(n->mode);
    return dir_emit(ctx, n->name, strlen(n->name), n->ino, type);
}

bool dir_emit_dot(dirctx_t *ctx)
{
    return dir_emit(ctx, ".", 1, ctx->node->ino, dir_get_type(ctx->node->mode));
}

bool dir_emit_dotdot(dirctx_t *ctx)
{
    node_t *prt = vfs_getprt(ctx->space, ctx->node);
    return dir_emit(ctx, "..", 2, prt->ino, dir_get_type(prt->mode));
}

__SYSCALL_DEFINE2(int, seekdir, int, fd, size_t *, pos)
{
    file_t *file;
    from_fd(fd, file);

    return file->node->opts->seekdir(file->node, file->dirctx, pos);
}

__SYSCALL_DEFINE3(off_t, lseek, int, fd, off_t, off, int, whence)
{
    file_t *file;
    from_fd(fd, file);

    if (S_ISDIR(file->node->mode))
        return -EISDIR;
    switch (whence)
    {
    case SEEK_SET:
        file->offset = off;
        break;
    case SEEK_CUR:
        file->offset += off;
        break;
    case SEEK_END:
        file->offset = file->node->siz + off;
        break;
    }
    return file->offset;
}

int __file_dec_ref(file_t *file)
{
    if (--file->refer > 0) return 0;
    int ret = vfs_close(&file->openctx);
    vfs_node_unref(file->node);
    free(file);
    return ret;
}

__SYSCALL_DEFINE1(int, close, int, fd)
{
    task_t *tsk = task_current();
    file_t *file;
    from_fd(fd, file);

    int ret = __file_dec_ref(file);
    tsk->files[fd] = NULL;
    DEBUGK(K_TRACE, "task[#%d] close %d\n", tsk->pid, fd);
    return ret;
}

__SYSCALL_DEFINE1(int, unlink, const char *, path)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, FS_GAIN, 0);
    if ((ret = vfs_open(&octx)) < 0) return ret;
    if (S_ISDIR(octx.node->mode)) return -EISDIR;
    return vfs_remove(&octx);
}

static void fillsb(node_t *node, struct stat *sb)
{
    vfs_refresh_node(node);
    sb->st_dev = node->dev;
    sb->st_ino = node->ino;
    sb->st_nlink = node->nlink;
    sb->st_mode = node->mode;
    sb->st_uid = node->uid;
    sb->st_gid = node->gid;
    sb->st_rdev = node->rdev;
    sb->st_size = node->siz;
    // st_blksize provides preferred io size
    // st_blocks is blocks already allocated counting by fixed 512 bytes
    // in an immediate-allocating fs impl, it equals to ceil(sz / 512)
    sb->st_blksize = node->sb->blksz;
    sb->st_blocks = DIV_ROUND_UP(node->siz, 512);
    sb->st_atime = node->atime;
    sb->st_mtime = node->mtime;
    sb->st_ctime = node->ctime;
}

__SYSCALL_DEFINE2(int, stat, const char *, path, struct stat *, sb)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, FS_GAIN | FS_NOPCTX, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    fillsb(octx.node, sb);
    return 0;
}

__SYSCALL_DEFINE2(int, lstat, const char *, path, struct stat *, sb)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, FS_GAIN | FS_NOPCTX | FS_GAINLNK, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    fillsb(octx.node, sb);
    return 0;
}

__SYSCALL_DEFINE2(int, fstat, int, fd, struct stat *, sb)
{
    file_t *file;
    from_fd(fd, file);
    fillsb(file->node, sb);
    return 0;
}

__SYSCALL_DEFINE2(int, access, const char *, path, int, amode)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, FS_GAIN, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    if (amode == F_OK) return 0;

    int want = 0;
    if (amode & X_OK) want |= MAY_EXEC;
    if (amode & W_OK) want |= MAY_WRITE;
    if (amode & R_OK) want |= MAY_READ;
    return vfs_permission(octx.node, want);
}

__SYSCALL_DEFINE3(int, ioctl, int, fd, int, req, void *, argp)
{
    file_t *file;
    from_fd(fd, file);
    
    node_t *node = file->node;
    if (S_ISCHR(node->mode)
     || S_ISBLK(node->mode)
     || S_ISSOCK(node->mode))
    {
        uint ma = major(node->rdev);
        uint mi = minor(node->rdev);
        devst_t *dev = dev_lookup_nr(ma, mi);
        if (!dev)
            return -ENODEV;
        return dev->op->ioctl(dev, req, argp);
    }
    return -EINVAL;
}

__SYSCALL_DEFINE2(int, dup2, int, old, int, new)
{
    file_t **ft = task_current()->files;
    file_t *file = ft[old];
    from_fd(old, file);

    if (old == new)
        return -EINVAL;

    // if newfd exists, close it first
    if (ft[new])
        close(new);

    file->refer++;
    ft[new] = file;
    return new;
}

__SYSCALL_DEFINE1(int, dup, int, fd)
{
    int new = fd_get(0);
    if (new < 0) return -EMFILE;
    return dup2(fd, new);
}

__SYSCALL_DEFINE1(int, pipe, int *, fds)
{
    int ret;
    int fd0, fd1;
    file_t *f0, *f1;
    if ((ret = file_get(&fd0, &f0, 0)) < 0) goto fail_get_fd0;
    if ((ret = file_get(&fd1, &f1, 0)) < 0) goto fail_get_fd1;

    ret = -ENOMEM;
    node_t *n = malloc(sizeof(node_t));
    if (!n) goto fail_malloc_n0;

    if ((ret = vfs_pipe_create_anony(n)) < 0) goto fail_create_pipe;

    f0->node = n;
    f0->refer = 1;
    f0->flgs = O_RDONLY;
    f0->openctx.node = n;
    f0->openctx.file_flgs = O_RDONLY;
    f0->openctx.pctx = NULL;
    list_init(&f0->openctx.l_ctx_all);
    list_init(&f0->openctx.r_pollers);

    f1->node = n;
    f1->refer = 1;
    f1->flgs = O_WRONLY;
    f1->openctx.node = n;
    f1->openctx.file_flgs = O_WRONLY;
    f1->openctx.pctx = NULL;
    list_init(&f1->openctx.l_ctx_all);
    list_init(&f1->openctx.r_pollers);
    n->refer = 2;

    fds[0] = fd0;
    fds[1] = fd1;
    return 0;

fail_create_pipe:
    free(n);
fail_malloc_n0:
    file_put(fd1);
fail_get_fd1:
    file_put(fd0);
fail_get_fd0:
    return ret;
}

__SYSCALL_DEFINE3(int, mknod, const char *, path, int, mode, long, dev)
{
    int chk = 0;
    chk += S_ISCHR(mode);
    chk += S_ISBLK(mode);
    chk += S_ISFIFO(mode);
    if (chk != 1) return -EINVAL;
    return vfs_mknod(path, dev, mode);
}

__SYSCALL_DEFINE2(int, symlink, const char *, linkto, const char *, path)
{
    /*
     * make a symbolic link at `path` pointing to `linkto`, symlink("/real/file",
     * "/path/to/link") creates /path/to/link pointing to /real/file.
     * バカだから, when I first write this function, I messed up the order!
     */
    int ret;
    node_t *node;
    ret = vfs_symlink(path, linkto, &node);
    return ret;
}

__SYSCALL_DEFINE3(ssize_t, readlink, char *, path, char *, buf, size_t, bufsize)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, FS_GAINLNK, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    if (!S_ISLNK(octx.node->mode)) return -EINVAL;

    ret = octx.node->opts->readlink(octx.node, buf, &bufsize);
    return ret;
}

__SYSCALL_DEFINE3(int, chown, char *, path, uid_t, owner, gid_t, group)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, 0, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;

    ret = vfs_chown(octx.node, owner, group);
    return ret;
}

__SYSCALL_DEFINE3(int, fchown, int, fd, uid_t, owner, gid_t, group)
{
    file_t *file = task_current()->files[fd];
    if (!file) return -EBADF;

    int ret = vfs_chown(file->node, owner, group);
    if (ret < 0) return ret;
    return ret;
}

__SYSCALL_DEFINE2(int, chmod, char *, path, mode_t, mode)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, 0, 0);

    ret = vfs_open(&octx);
    if (ret < 0)
        return ret;
    
    mode &= 07777;
    ret = vfs_chmod(octx.node, mode);
    if (ret < 0)
        return ret;
    return ret;
}

__SYSCALL_DEFINE2(int, fchmod, int, fd, mode_t, mode)
{
    file_t *file;
    from_fd(fd, file);

    mode &= 07777;
    int ret = vfs_chmod(file->node, mode);
    if (ret < 0) return ret;
    return ret;
}

#include <textos/fs/super.h>

__SYSCALL_DEFINE5(int, mount, const char *, src, const char *, dst,
                  const char *, filesystemtype, unsigned long, mountflags,
                  const void *, data)
{
    int ret;
    node_t *sn, *dn;
    struct superblk *sb;
    struct fs_openctx octx = {0};

    if (task_current()->euid != 0) return -EPERM;

    // try to mount pseudo filesystem
    ret = fs_super_extract(NULL, filesystemtype, &sb);
    if (ret >= 0) return 0;

    octx_init_cwd(&octx, src, 0, 0);
    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    sn = octx.node;

    if (!S_ISBLK(sn->mode)) return -ENOBLK;
    uint ma = major(sn->rdev);
    uint mi = minor(sn->rdev);
    devst_t *dev = dev_lookup_nr(ma, mi);
    if (!dev) return -ENOBLK;
    if (dev->type != DEV_BLK) return -ENOBLK;
    if (dev->subtype != DEV_PART) return -EINVAL;

    octx_init_cwd(&octx, dst, O_DIRECTORY, 0);
    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    dn = octx.node;

    ret = fs_super_extract(dev, filesystemtype, &sb);
    if (ret < 0) return ret;

    return vfs_mount(task_current()->cwd_space, dn, sb);
}

__SYSCALL_DEFINE2(int, mount2, const char *, src, const char *, dst)
{
    return mount(src, dst, 0, 0, 0);
}

__SYSCALL_DEFINE2(int, umount2, char *, target, int, flags)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, target, FS_GAIN | FS_GAINMNT, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;

    return vfs_umount(task_current()->cwd_space, octx.node);
}

__SYSCALL_DEFINE1(int, chdir, char *, path)
{
    int ret;
    task_t *task = task_current();
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, O_DIRECTORY, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;

    task->cwd = octx.node;
    return ret;
}

__SYSCALL_DEFINE2(int, mkdir, char *, path, int, mode)
{
    int ret;
    mode &= 0777;
    struct fs_openctx octx = {0};

    octx_init_cwd(&octx, path, O_DIRECTORY, 0);
    ret = vfs_open(&octx);
    if (ret >= 0) return -EEXIST;

    octx_init_cwd(&octx, path, O_DIRECTORY | O_CREAT, mode);
    ret = vfs_open(&octx);
    return ret;
}

__SYSCALL_DEFINE1(int, rmdir, char *, path)
{
    int ret;
    struct fs_openctx octx = {0};
    octx_init_cwd(&octx, path, O_DIRECTORY, 0);

    ret = vfs_open(&octx);
    if (ret < 0) return ret;
    if (!S_ISDIR(octx.node->mode)) return -ENOTDIR;

    return vfs_remove(&octx);
}

__SYSCALL_DEFINE2(char *, getcwd, char *, buf, size_t, size)
{
    size_t sz = size;
    task_t *task = task_current();
    int ret = vfs_getpath(task->cwd_space, task->cwd, buf, &sz);
    if (ret < 0) return (char *)(intptr_t)ret;
    return buf;
}

__SYSCALL_DEFINE2(int, rename, const char *, oldpath, const char *, newpath)
{
    return -EPERM;
}

#include <textos/errno.h>
#include <textos/fs/poll.h>

// if inf_timeout is set, timeout is ignored
__SYSCALL_DEFINE4(int, poll64, struct pollfd *, fds, nfds_t, nfds, int,
                  inf_timeout, u64, timeout)
{
#define PREFACE(i)                          \
    struct pollfd *pfd = fds + i;           \
    struct fs_poller *poller = pollers + i; \
    file_t *file

    int ret, polled = 0;
    nfds_t built = 0;
    bool already_prepared = false;
    struct fs_poller *pollers = NULL;
    uint8_t *pollers_been_setup = NULL;

    // internal data allocation
    ret = -EAGAIN;
    pollers = calloc(nfds * sizeof(struct fs_poller));
    if (!pollers) goto err;
    pollers_been_setup = calloc(nfds * sizeof(uint8_t));
    if (!pollers_been_setup) goto err;

    for (; built < nfds; built++) {
        PREFACE(built);
        if (fd_verify(pfd->fd) < 0) {
            poller->revents = POLLNVAL;
            pollers_been_setup[built] = false;
            continue;
        }
        file = task_current()->files[pfd->fd];
        fs_poller_init(poller, pfd->events, &file->openctx);
        ret = vfs_poll_setup(&file->openctx, poller);
        if (ret < 0) goto err;
        already_prepared |= ret;
        pollers_been_setup[built] = true;
    }
    if (!already_prepared) {
        if (inf_timeout || timeout > 0) {
            ret = task_block(NULL, NULL, TASK_BLK, inf_timeout ? 0 : timeout);
            if (ret == -ETIME) ret = 0;
        }
    }
err:
    for (nfds_t i = 0; i < built; i++) {
        PREFACE(i);
        from_fd(pfd->fd, file);
        if (ret >= 0) {
            pfd->revents = poller->revents;
            if (poller->revents) polled += 1;
        }
        if (pollers_been_setup[i]) {
            vfs_poll_teardown(&file->openctx, poller);
        }
    }
    if (pollers) free(pollers);
    if (pollers_been_setup) free(pollers_been_setup);
    return ret < 0 ? ret : polled;
}

__SYSCALL_DEFINE3(int, poll, struct pollfd *, fds, nfds_t, nfds, int, timeout)
{
    // If  timeout is 0, poll() shall return immediately. If timeout is -1,
    // poll() shall block until a requested event occurs or is interrupted.
    // though (u64)-1 is a mark gently written as a legal value standing for
    // eternity, a moment we know will never arrive. But it overloads timer.
    return poll64(fds, nfds, timeout < 0, timeout);
}

// follow the behaviors of linux kernel
#define POLLIN_SET  (POLLRDNORM | POLLRDBAND | POLLIN | POLLHUP | POLLERR)
#define POLLOUT_SET (POLLWRBAND | POLLWRNORM | POLLOUT | POLLERR)
#define POLLEX_SET  (POLLPRI)

__SYSCALL_DEFINE5(int, select, int, nfds, fd_set *, readfds, fd_set *, writefds,
                  fd_set *, exceptfds, struct timeval *, timeout)
{
    // notable points:
    // 1. Each of the fd_set arguments may be specified as NULL if no file
    //  descriptors  are  to  be watched for the corresponding class of events
    // 2. Upon return, each of the file descriptor sets is modified in place to
    //  indicate which file descriptors are currently "ready". Thus, if using
    //  select() within a loop, the sets must be reinitialized before each call.
    if (nfds < 0 || nfds > FD_SETSIZE || nfds > MAX_FILE) return -EINVAL;
    if (!readfds && !writefds && !exceptfds) return 0;
    if (timeout && (timeout->tv_sec < 0 || timeout->tv_usec < 0))
        return -EINVAL;

    struct pollfd *pfds = NULL;
    int pfds_nfds = 0;
    int ret, polled = 0;

    ret = -EAGAIN;
    pfds = malloc(nfds * sizeof(struct pollfd));
    if (!pfds) goto exit;

    for (int i = 0; i < nfds; i++) {
        int events = 0;
        if (readfds && FD_ISSET(i, readfds)) events |= POLLIN_SET;
        if (writefds && FD_ISSET(i, writefds)) events |= POLLOUT_SET;
        if (exceptfds && FD_ISSET(i, exceptfds)) events |= POLLEX_SET;
        if (events != 0) {
            pfds[i].fd = i;
            pfds[i].events = events;
            pfds_nfds++;
        }
    }

    int inf = 0;
    u64 ms = 0;
    if (timeout) {
        ms = (timeout->tv_sec * 1000) + //
             (timeout->tv_usec + 500) / 1000;
    } else {
        // POSIX: If the timeout argument points to an object of type struct
        // timeval whose members are 0, select() does not block.
        inf = 1;
    }
    ret = poll64(pfds, pfds_nfds, inf, ms);
    if (ret < 0) goto exit;

#define COLLECT(fds, ev_expect)            \
    if (fds && FD_ISSET((pfd)->fd, fds)) { \
        if (!((pfd)->revents & ev_expect)) \
            FD_CLR((pfd)->fd, fds);        \
        else                               \
            polled++;                      \
    }

    for (int i = 0; i < pfds_nfds; i++) {
        struct pollfd *pfd = pfds + i;
        COLLECT(readfds, POLLIN_SET);
        COLLECT(writefds, POLLOUT_SET);
        COLLECT(exceptfds, POLLEX_SET);
    }

exit:
    if (pfds) free(pfds);
    return ret < 0 ? ret : polled;
}
