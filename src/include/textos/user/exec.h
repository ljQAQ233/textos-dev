#pragma once

#define EXEC_SHEBANG_MAXDEP 6
#define EXEC_SHEBANG_MAXLEN 4096 // NUL included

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

int exec_info_init(exeinfo_t *exe);
int exec_info_fini(exeinfo_t *exe);
int exec_file_open(exeinfo_t *exe, const char *path, node_t **n);

int exec_elf_load_node(node_t *node, exeinfo_t *exe, bool allow_ld);
int exec_elf_load_path(char *path, exeinfo_t *exe, bool allow_ld);

int exec_shebang_load_node(node_t *node, node_t **final_node, char **prepend[]);
int exec_shebang_load_node_step(node_t *node, char *interp[], char *arg[]);
int exec_shebang_load_path_step(char *path, char *interp[], char *arg[]);
