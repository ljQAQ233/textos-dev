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

    node_t *p = n;
    int len = 0;
    int toklen;
    for (;;) {
        if (p != p->parent) len += strlen(p->name) + 1;
        node_t *prt = vfs_getprt(sp, p);
        if (prt == p) break;
        p = prt;
    }

    int need = len ? len + 1 : 2;
    if (*size < need) {
        *size = need;
        return -ERANGE;
    }
    if (len == 0) {
        buf[0] = '/';
        buf[1] = 0;
        *size = 2;
        return 0;
    }

    char *end = buf + len;
    *end = 0;

    p = n;
    for (;;) {
        if (p != p->parent) {
            toklen = strlen(p->name);
            end -= toklen;
            memcpy(end, p->name, toklen);
            *(--end) = '/';
        }
        node_t *prt = vfs_getprt(sp, p);
        if (prt == p) break;
        p = prt;
    }
    ASSERTK(end == buf);
    *size = len + 1;
    return 0;
}
