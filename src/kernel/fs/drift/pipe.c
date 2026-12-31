#include <textos/task.h>
#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/fs/poll.h>
#include <textos/klib/fifo.h>
#include <textos/lock.h>
#include <textos/mm.h>
#include <textos/mm/vmm.h>

fs_opts_t __vfs_pipe_op = {};

#define is_rpipe_(fl) ((fl & O_ACCMODE) == O_RDONLY)
#define is_wpipe_(fl) ((fl & O_ACCMODE) == O_WRONLY)
#define is_rpipe(ctx) is_rpipe_(ctx->file_flgs)
#define is_wpipe(ctx) is_wpipe_(ctx->file_flgs)

typedef struct
{
    int rd_alive;
    int wr_alive;
    fifo_t fifo;
    lock_t lock;
    task_t *rd_waiter;
    task_t *wr_waiter;
    struct fs_pollee rd_pollee;
    struct fs_pollee wr_pollee;
} pipe_t;

static void block_as(lock_t *lock, task_t **as)
{
    // only one task is supported
    ASSERTK(*as == NULL);
    *as = task_current();
    lock_release(lock);
    task_block(NULL, NULL, TASK_BLK, 0);
    lock_acquire(lock);
    *as = NULL;
}

static int pipe_read(struct fs_openctx *octx, void *buf, size_t siz,
                     size_t offset)
{
    node_t *this = octx->node;
    size_t rem = siz;
    pipe_t *pi = this->pdata_pipe;
    if (is_wpipe(octx)) return -EBADF;
    if (rem == 0) return 0;

    lock_acquire(&pi->lock);
    for (;;) {
        int read = fifo_read(&pi->fifo, buf, rem);
        if (read == 0) {
            if (pi->wr_alive == 0) break;
            if (octx->file_flgs & O_NONBLOCK) break;
            block_as(&pi->lock, &pi->rd_waiter);
            continue;
        }
        rem -= read;
        buf += read;
        fs_poll_deliver(&pi->wr_pollee, POLLOUT);
        if (pi->wr_waiter) task_unblock(pi->wr_waiter, 0);
        break;
    }
    lock_release(&pi->lock);

    return siz - rem;
}

static int pipe_write(struct fs_openctx *octx, void *buf, size_t siz,
                      size_t offset)
{
    node_t *this = octx->node;
    size_t reqsiz = siz;
    pipe_t *pi = this->pdata_pipe;
    if (is_rpipe(octx)) return -EBADF;
    if (reqsiz == 0) return 0;
    if (pi->rd_alive == 0) return 0;

    // TODO: use more accurate variable names
    lock_acquire(&pi->lock);
    for (;;) {
        int write = fifo_write(&pi->fifo, buf, siz);
        if (write == 0) {
            block_as(&pi->lock, &pi->wr_waiter);
            continue;
        }
        siz -= write;
        buf += write;
        fs_poll_deliver(&pi->rd_pollee, POLLIN);
        if (pi->rd_waiter) task_unblock(pi->rd_waiter, 0);
        if (!siz) break;
        if (pi->rd_alive == 0) break;
        if (octx->file_flgs & O_NONBLOCK) break;
    }
    lock_release(&pi->lock);

    return reqsiz - siz;
}

static int pipe_destroy(node_t *this)
{
    // TODO: release
    return 0;
}

static int pipe__fini_pctx(node_t *this, u64 file_flgs, void **pctx)
{
    pipe_t *pi = this->pdata_pipe;
    if (is_rpipe_(file_flgs)) pi->rd_alive--;
    if (is_wpipe_(file_flgs)) pi->wr_alive--;
    int alive = !!pi->rd_alive + !!pi->wr_alive;
    if (alive == 1) {
        fs_poll_deliver(&pi->wr_pollee, POLLHUP);
        fs_poll_deliver(&pi->rd_pollee, POLLHUP);
        if (pi->rd_waiter) task_unblock(pi->rd_waiter, 0);
        if (pi->wr_waiter) task_unblock(pi->wr_waiter, 0);
    } else if (alive == 0) {
        free(pi);
    }
    return 0;
}

static int pipe_poll_setup(struct fs_openctx *octx, struct fs_poller *poller)
{
    pipe_t *pi = octx->node->pdata_pipe;
    if (is_rpipe(octx)) {
        if (pi->wr_alive == 0) {
            if (fs_poll_deliver_to(&pi->rd_pollee, POLLHUP, poller, false))
                return 1;
        }
        if (!fifo_empty(&pi->fifo)) {
            if (fs_poll_deliver_to(&pi->rd_pollee, POLLIN, poller, false))
                return 1;
        }
        fs_poll_setup(&pi->rd_pollee, poller);
    } else if (is_wpipe(octx)) {
        if (pi->rd_alive == 0) {
            if (fs_poll_deliver_to(&pi->wr_pollee, POLLHUP, poller, false))
                return 1;
        }
        if (!fifo_full(&pi->fifo)) {
            if (fs_poll_deliver_to(&pi->wr_pollee, POLLOUT, poller, false))
                return 1;
        }
        fs_poll_setup(&pi->wr_pollee, poller);
    } else {
        return -1;
    }
    return 0;
}

static int pipe_poll_teardown(struct fs_openctx *octx,
                              struct fs_poller *poller)
{
    pipe_t *pi = octx->node->pdata_pipe;
    if (is_rpipe(octx)) {
        fs_poll_teardown(&pi->rd_pollee, poller);
    } else if (is_wpipe(octx)) {
        fs_poll_teardown(&pi->wr_pollee, poller);
    } else {
        return -1;
    }
    return 0;
}

int vfs_pipe_create_dead(node_t *pipe)
{
    void *pb = vmm_allocpages(1, PE_P | PE_RW);
    size_t ps = PAGE_SIZ;
    if (!pb) goto fail_pb;
    pipe_t *pi = malloc(sizeof(pipe_t));
    if (!pi) goto fail_pi;

    pi->rd_alive = 0;
    pi->wr_alive = 0;
    fifo_init(&pi->fifo, pb, ps);
    lock_init(&pi->lock);
    pi->rd_waiter = NULL;
    pi->wr_waiter = NULL;
    fs_pollee_init(&pi->rd_pollee);
    fs_pollee_init(&pi->wr_pollee);

    pipe->opts = &__vfs_pipe_op;
    pipe->pdata_pipe = pi;
    return 0;

fail_pi:
fail_pb:
    return -ENOMEM;
}

//
// anonymous pipe
//
int vfs_pipe_create_anony(node_t *pipe)
{
    int ret = vfs_pipe_create_dead(pipe);
    if (ret < 0) return ret;
    pipe_t *pi = pipe->pdata_pipe;
    pipe->name = "pipe";
    pi->rd_alive = pi->wr_alive = 1;
    return 0;
}

//
// named pipe
//
int vfs_drift_cb_pipe_open(node_t *this, u64 args)
{
    int ret;
    int acc = args & O_ACCMODE;
    this->opts = &__vfs_pipe_op;
    if (!this->pdata_pipe) {
        if ((ret = vfs_pipe_create_dead(this)) < 0) //
            return ret;
    }
    pipe_t *pi = this->pdata_pipe;
    lock_acquire(&pi->lock);
    if (acc == O_RDONLY) {
        pi->rd_alive += 1;
        if (!pi->wr_alive) {
            if (!pi->wr_waiter) {
                pi->rd_waiter = task_current();
                DEBUGK(K_DEBUG,
                       "task[#%d] blocked waiting for writing peer (%s)\n",
                       task_current()->pid, this->name);
                lock_release(&pi->lock);
                task_block(NULL, NULL, TASK_BLK, 0);
                lock_acquire(&pi->lock);
                pi->rd_waiter = NULL;
            } else {
                DEBUGK(K_DEBUG, "task[#%d] unblock %d as reading peer (%s)\n",
                       task_current()->pid, pi->wr_waiter->pid, this->name);
                task_unblock(pi->wr_waiter, 0);
            }
        }
    } else if (acc == O_WRONLY) {
        pi->wr_alive += 1;
        if (!pi->rd_alive) {
            if (!pi->rd_waiter) {
                DEBUGK(K_DEBUG,
                       "task[#%d] blocked waiting for reading peer (%s)\n",
                       task_current()->pid, this->name);
                pi->wr_waiter = task_current();
                lock_release(&pi->lock);
                task_block(NULL, NULL, TASK_BLK, 0);
                lock_acquire(&pi->lock);
                pi->wr_waiter = NULL;
            } else {
                DEBUGK(K_DEBUG, "task[#%d] unblock %d as writing peer (%s)\n",
                       task_current()->pid, pi->wr_waiter->pid, this->name);
                task_unblock(pi->rd_waiter, 0);
            }
        }
    }
    lock_release(&pi->lock);
    return 0;
}

// vfs pipe initializer
void __vfs_pipe_init()
{
    fs_opts_t *op = &__vfs_pipe_op;
    vfs_initops(op);
    op->read = pipe_read;
    op->write = pipe_write;
    op->destroy = pipe_destroy;
    op->_fini_pctx = pipe__fini_pctx;
    op->poll_setup = pipe_poll_setup;
    op->poll_teardown = pipe_poll_teardown;
}
