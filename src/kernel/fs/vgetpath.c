#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/klib/string.h>

int vfs_getpath(struct vfs_mnt_space *sp, node_t *n, char *buf, size_t *size)
{
    if (n == NULL) {
        if (*size < 2) {
            *size = 2;
            return -ERANGE;
        }
        buf[0] = '/';
        buf[1] = 0;
        *size = 2;
        return 0;
    }
    if (vfs_isaroot(sp, n)) n = n->parent;

    node_t *p;
    int len = 0;
    int toklen;
    for (p = n; p != p->parent; p = vfs_getprt(sp, p))
        len += strlen(p->name) + 1;

    if (*size < len + 1) {
        *size = len + 1;
        return -ERANGE;
    }

    char *end = buf + len;
    *end = 0;

    for (p = n; p != p->parent; p = vfs_getprt(sp, p)) {
        toklen = strlen(p->name);
        end -= toklen;
        memcpy(end, p->name, toklen);
        *(--end) = '/';
    }
    ASSERTK(end == buf);
    *size = len + 1;
    return 0;
}
