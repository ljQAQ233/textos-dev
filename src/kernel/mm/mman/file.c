#include <textos/mm/mman.h>

void *mmap_file(vm_region_t *vm)
{
    node_t *node = vm->fnode;
    struct fs_openctx octx = { .node = node };
    void *ret = node->opts->mmap(&octx, vm);
    __mmap_populate_cond(vm);
    return ret;
}
