#include <textos/fs/procfs.h>

static int meow_read(struct proc_entry *this, void *buf, size_t siz,
                     size_t offset)
{
    return proc_printf(buf, siz, offset, "meow~\n");
}

proc_opts_t procfs_catmeow_op = {
    .read = meow_read,
};
