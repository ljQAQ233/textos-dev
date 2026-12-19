#include <textos/cmdline.h>
#include <textos/fs/procfs.h>
#include <textos/klib/string.h>

static int cmdline_read(struct proc_entry *this, void *buf, size_t siz,
                        size_t offset)
{

    const char *raw;
    size_t sz;
    cmdline_get_raw(&raw, &sz);
    while (*raw && *raw != ' ')
        raw++;
    while (*raw == ' ')
        raw++;
    return proc_printf(buf, siz, offset, "%s\n", raw);
}

proc_opts_t procfs_cmdline_op = {
    .read = cmdline_read,
};
