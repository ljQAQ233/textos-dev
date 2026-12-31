#include <textos/errno.h>
#include <textos/fs/procfs.h>
#include <textos/klib/string.h>
#include <textos/mm/mman.h>
#include <textos/task.h>

#include "internal.h"

static int pid_get(struct proc_entry *pe)
{
    return pe->ino >> ISHIFT_PID;
}

static int pid_pid_read(struct proc_entry *this, void *buf, size_t siz,
                        size_t offset)
{
    int pid = pid_get(this);
    return proc_printf(buf, siz, offset, "%d\n", pid);
}

static int pid_ppid_read(struct proc_entry *this, void *buf, size_t siz,
                         size_t offset)
{
    int pid = pid_get(this);
    int ppid = task_get(pid)->ppid;
    return proc_printf(buf, siz, offset, "%d\n", ppid);
}

static int pid_fpust_read(struct proc_entry *this, void *buf, size_t siz,
                          size_t offset)
{
    int pid = pid_get(this);
    int fpust = task_get(pid)->fpu != NULL;
    return proc_printf(buf, siz, offset, "%d\n", fpust);
}

static int pid_maps_read(struct proc_entry *this, void *buf, size_t siz,
                         size_t offset)
{
    int n = 0;
    int pid = pid_get(this);
    task_t *tsk = task_get(pid);
    vm_space_t *sp = tsk->vsp;
    vm_area_t *a;
    list_t *ptr;
    LIST_FOREACH(ptr, &sp->list)
    {
        char attr[5];
        char *label;
        a = CR(ptr, vm_area_t, list);
        attr[0] = a->prot & PROT_READ ? 'r' : '-';
        attr[1] = a->prot & PROT_WRITE ? 'w' : '-';
        attr[2] = a->prot & PROT_EXEC ? 'x' : '-';
        attr[3] = a->flgs & MAP_SHARED ? 's' : 'p';
        attr[4] = 0;

        switch (a->label) {
        case MAPL_FILE: {
            size_t size = 0;
            vfs_getpath(tsk->cwd_space, a->obj.node, NULL, &size);
            label = malloc(size);
            vfs_getpath(tsk->cwd_space, a->obj.node, label, &size);
        } break;
        case MAPL_STACK:
            label = "[stack]";
            break;
        case MAPL_HEAP:
            label = "[heap]";
            break;
        case MAPL_BSS:
            label = "[bss]";
            break;
        default:
            label = "";
            break;
        }
        n += proc_printf(buf + n, siz, offset, "%p-%p %s %s\n", a->s, a->t,
                         attr, label);
        if (a->label == MAPL_FILE) free(label);
    }
    return n;
}

/*
 * /proc/<pid>
 */
typedef struct pid_entry
{
    const char *name;
    int mode;
    proc_opts_t op;
} pid_entry_t;

#define REG(NAME, MODE, OP) {(NAME), S_IFREG | (MODE), OP}
#define DIR(NAME, MODE, OP) {(NAME), S_IFDIR | (MODE), OP}

// clang-format off
static pid_entry_t pid_entry[] = {
    REG("pid",    IRALL, { .read = pid_pid_read   }),
    REG("ppid",   IRALL, { .read = pid_ppid_read  }),
    REG("fpust",  IRALL, { .read = pid_fpust_read }),
    REG("maps",   IRALL, { .read = pid_maps_read  }),
};
// clang-format on

#define pid_entry_max (sizeof(pid_entry) / sizeof(pid_entry_t))

static int pid_open(struct proc_entry *dir, const char *name,
                    struct proc_entry **res)
{
    for (int idx = 0; idx < pid_entry_max; idx++) {
        if (strcmp(pid_entry[idx].name, name) == 0) {
            pid_entry_t *pe = &pid_entry[idx];
            proc_entry_t *ent = malloc(sizeof(proc_entry_t));
            ent->name = strdup(pe->name);
            ent->ino = (dir->ino & ~IMASK_LOW) | (idx + 1);
            ent->mode = pe->mode;
            ent->parent = dir;
            ent->subdir = NULL;
            ent->next = NULL;
            ent->op = &pe->op;
            *res = ent;
            return 0;
        }
    }
    return -ENOENT;
}

static int pid_readdir(struct proc_entry *dir, dirctx_t *ctx, int relative_pos)
{
    int count = 0;
    if (relative_pos >= pid_entry_max) {
        ctx->stat = ctx_end;
        return EOF;
    }

    for (int idx = relative_pos; idx < pid_entry_max; idx++) {
        u64 ino = (dir->ino & IMASK_LOW) | (idx + 1);
        const char *name = pid_entry[idx].name;
        unsigned mode = pid_entry[idx].mode;
        if (!procfs_dir_emit(ctx, name, strlen(name), ino, mode)) break;
        count++;
    }
    return !count ? EOF : count;
}

static int pid_seekdir(struct proc_entry *dir, dirctx_t *ctx,
                       size_t *relative_pos)
{
    if (*relative_pos < pid_entry_max) return 0;
    *relative_pos = pid_entry_max;
    return -ENOENT;
}

static int pid_dyndirs(struct proc_entry *dir)
{
    return pid_entry_max;
}

proc_opts_t procfs_pid_op = {
    .open = pid_open,
    .readdir = pid_readdir,
    .seekdir = pid_seekdir,
    .dyndirs = pid_dyndirs,
};
