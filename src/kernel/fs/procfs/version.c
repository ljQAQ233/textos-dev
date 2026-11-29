/*
 * /proc/version
 */
#include <textos/fs/procfs.h>
#include <textos/utsname.h>

extern utsname_t __kuname;

static int version_read(struct proc_entry *ent, void *buf, size_t siz,
                        size_t offset)
{
    struct utsname *u = &__kuname;
    return proc_printf(buf, siz, offset, "%s %s %s %s %s\n", u->sysname,
                       u->nodename, u->release, u->version, u->machine);
}

proc_opts_t procfs_version_op = {
    .read = version_read,
};
