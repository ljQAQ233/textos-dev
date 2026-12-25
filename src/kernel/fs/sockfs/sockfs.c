// sock
// espcially, for example, fstat needs a superblock to read

#include <textos/dev.h>
#include <textos/fs.h>
#include <textos/fs/sockfs.h>

struct fs_opts __sockfs_op;

struct sockfs_sbi
{
    ino_t ino_current;
};

static struct superblk sb;
static struct sockfs_sbi sbi;
static node_t sockfs_root;

static inline node_t *sockfs_init_root(node_t *p)
{
    p->name = "/sockfs";
    p->attr = 0;
    p->siz = 0;
    p->ino = 1;
    p->uid = 0;
    p->gid = 0;
    p->mode = S_IFDIR | 0500;
    p->atime = p->mtime = p->ctime = arch_time_now();
    p->dev = 0;
    p->rdev = 0;
    p->mount = NULL;
    p->pdata = NULL;
    p->sb = &sb;
    p->opts = &__sockfs_op;
    p->parent = p;
    p->refer = 1;
    p->child = p->next = NULL;
    list_init(&p->r_ctx_all);
    return p;
}

int __fs_init_sockfs(devst_t *null, superblk_t **super)
{
    devst_t *anony = dev_new();
    dev_register_anony(anony);
    sbi.ino_current = 1;
    sb.fstype = 0; // TODO
    sb.blksz = PAGE_SIZ;
    sb.dev = anony;
    sb.root = NULL;
    sb.op = &__sockfs_op;
    sb.sbi = &sbi;
    sb.root = sockfs_init_root(&sockfs_root);
    *super = &sb;
    return 0;
}

struct fs_opts __sockfs_op = {
    .open = noopt,
    noopt,
    NULL,
    NULL,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
    noopt,
};

void sockfs_add_node(node_t *n)
{
    n->sb = &sb;
    n->ino = ++sbi.ino_current;
    vfs_regst(sb.root, n);
}

void sockfs_del_node(node_t *n)
{
    vfs_unreg(n);
}
