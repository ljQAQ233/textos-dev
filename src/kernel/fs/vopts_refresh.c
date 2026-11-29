#include <textos/fs.h>

int vfs_refresh_node(node_t *n)
{
    if (!n->opts->_refresh) return 0;
    return n->opts->_refresh(n);
}
