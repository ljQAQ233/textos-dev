#include <textos/fs.h>

int vfs_generic_poll_setup(struct fs_openctx *octx, struct fs_poller *poller)
{
    return 1;
}

int vfs_generic_poll_teardown(struct fs_openctx *octx,
                              struct fs_poller *poller)
{
    return 1;
}

int vfs_poll_setup(struct fs_openctx *octx, struct fs_poller *poller)
{
    return octx->node->opts->poll_setup(octx, poller);
}

int vfs_poll_teardown(struct fs_openctx *octx, struct fs_poller *poller)
{
    return octx->node->opts->poll_teardown(octx, poller);
}
