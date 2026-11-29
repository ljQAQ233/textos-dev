#include <textos/fs/procfs.h>
#include <textos/task.h>

static int self_readlink(struct proc_entry *this, char *linkto, size_t siz)
{
    return proc_printf(linkto, siz, 0, "%d", task_current()->pid);
}

proc_opts_t procfs_self_op = {
    .readlink = self_readlink,
};
