#pragma once

typedef struct
{
    void *base;
    void *entry;
    void *dlstart;
    char *path;
    char *interp;
    uintptr_t a_phdr;
    uintptr_t a_phent;
    uintptr_t a_phnum;
    uintptr_t a_base;
    uintptr_t a_notelf;
} exeinfo_t;

int exec_elf_load_node(node_t *node, exeinfo_t *exe, bool allow_ld);
int exec_elf_load_path(char *path, exeinfo_t *exe, bool allow_ld);
