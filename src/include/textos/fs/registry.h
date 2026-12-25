#pragma once

struct fs_registry
{
    char *name;
    int id;
    int (*init)(devst_t *hd, superblk_t **super);
    bool is_pesudo;
};

struct fs_registry *fs_registry_get();
