#include <cpu.h>
#include <textos/errno.h>
#include <textos/klib/arraylen.h>
#include <textos/klib/string.h>
#include <textos/mm.h>
#include <textos/ptrace.h>
#include <textos/syscall.h>
#include <textos/task.h>
#include <textos/user/elf.h>
#include <textos/user/exec.h>

int exec_info_init(exeinfo_t *exe)
{
    memset(exe, 0, sizeof(exeinfo_t));
    return 0;
}

int exec_info_fini(exeinfo_t *exe)
{
    if (exe->path) free(exe->path);
    if (exe->interp) free(exe->interp);
    return 0;
}

int exec_file_open(exeinfo_t *exe, const char *path, node_t **n)
{
    int ret;
    struct fs_openctx octx = {0};
    octx.sp = task_current()->cwd_space;
    octx.parent = task_current()->cwd;
    octx.path = path;
    exe->path = strdup(path);
    ret = vfs_open(&octx);
    if (ret >= 0) *n = octx.node;
    return ret;
}

static char **duparg(char *const arr_0[], char *const arr[])
{
    int n_0 = 0, n = 0, l = 0;
    if (arr_0)
        for (; arr_0[n_0]; n_0++)
            ;
    for (; arr[n]; n++)
        ;

    char **p = malloc(sizeof(void *) * (n_0 + n + 1));
    for (; l < n_0; l++)
        p[l] = strdup(arr_0[l]);
    for (; l < n_0 + n; l++)
        p[l] = strdup(arr[l - n_0]);
    p[l] = NULL;
    return p;
}

static void brkarg(char **arr)
{
    for (int i = 0; arr[i]; i++)
        free(arr[i]);
    free(arr);
}

#define N (sizeof(void *)) // alignment

static inline int align(int x)
{
    return ((x) + N - 1) & ~(N - 1);
}

// 1. count length and number of arr
// 2. copy string : arr[x] -> new
static void copyarg(void *idx[], void *new, char *const arr[], int *len,
                    int *cnt)
{
    int l = 0, i = 0, x;
    void *p = new;
    while (arr[i]) {
        x = strlen(arr[i]) + 1;
        l += x;
        if (idx) {
            idx[i] = p;
            strcpy(p, arr[i]);
            p += x;
        }
        i++;
    }

    if (idx) idx[i] = NULL;

    *len = align(l);
    *cnt = i;
}

typedef struct
{
    uintptr_t t, v;
} auxv_t;

// F: force (write even if V is zero)
// T: auxv entry type / V: value
// DO: do put it into stack
#define _PUT(F, T, V, DO)       \
    if (F || V) {               \
        sp -= sizeof(auxv_t);   \
        if (DO) {               \
            auxv_t *a = sp;     \
            a->t = T, a->v = V; \
        }                       \
    }
#define PUT(F, T, V) _PUT(F, T, (uintptr_t)(V), !!put)

static void *auxv(void *sp, exeinfo_t *exe, int put)
{
    char *a_path = sp -= align(strlen(exe->path));
    char *a_arch = sp -= align(strlen(ARCH_STRING));
    if (put) {
        strcpy(a_path, exe->path);
        strcpy(a_arch, ARCH_STRING);
    }

    task_t *tsk = task_current();
    PUT(1, AT_NULL, 0);
    PUT(1, AT_PHDR, exe->a_phdr);
    PUT(1, AT_PHENT, exe->a_phent);
    PUT(1, AT_PHNUM, exe->a_phnum);
    PUT(1, AT_PAGESZ, PAGE_SIZE);
    PUT(1, AT_BASE, exe->a_base);
    PUT(1, AT_ENTRY, exe->entry);
    PUT(1, AT_NOTELF, exe->a_notelf);
    PUT(1, AT_PLATFORM, a_arch);
    PUT(1, AT_EXECFN, a_path);
    PUT(1, AT_UID, tsk->ruid);
    PUT(1, AT_EUID, tsk->euid);
    PUT(1, AT_GID, tsk->rgid);
    PUT(1, AT_EGID, tsk->egid);
    return sp;
}

// build args
static void *build(void *sp, char *const argv[], char *const envp[],
                   exeinfo_t *exe)
{
    int len;
    int nargc, nenvc;
    void **nargv, **nenvp;
    void **str_argv, **str_envp;

    // count
    copyarg(NULL, NULL, envp, &len, &nenvc);
    sp -= len;
    str_envp = sp;

    copyarg(NULL, NULL, argv, &len, &nargc);
    sp -= len;
    str_argv = sp;

    int lauxv = sp - auxv(sp, exe, 0);
    int rem = 1 + nargc + 1 + nenvc + 1;
    if ((((addr_t)sp - rem * N - lauxv) & 0xf) != 0) sp -= N;

    // auxv
    sp = auxv(sp, exe, 1);
    // copy
    sp -= N * (nenvc + 1);
    nenvp = sp;
    copyarg(nenvp, str_envp, envp, &len, &nenvc);

    sp -= N * (nargc + 1);
    nargv = sp;
    copyarg(nargv, str_argv, argv, &len, &nargc);

    sp -= N * 1; // argc
    (*(long *)sp) = nargc;
    ASSERTK(((addr_t)sp & 0xf) == 0);

    return sp;
}

static void *heap()
{
    vm_region_t vm = {
        __user_heap_va,
        __user_heap_pages,
        PROT_READ | PROT_WRITE,
        MAP_FIXED | MAP_PRIVATE | MAP_ANON,
        0,
        0,
    };
    return mmap_anon(&vm, MAPL_HEAP);
}

static void *stack()
{
    vm_region_t vm = {
        __user_stack_bot,
        __user_stack_pages,
        PROT_READ | PROT_WRITE,
        MAP_FIXED | MAP_PRIVATE | MAP_ANON,
        0,
        0,
    };
    return mmap_anon(&vm, MAPL_STACK) + __user_stack_pages * PAGE_SIZE;
}

RETVAL(int) sys_execve(char *path, char *const argv[], char *const envp[])
{
    DEBUGK(K_INFO, "execve starts\n");
    int ret;
    exeinfo_t info;
    node_t *n;
    char *nullist[] = {
        NULL,
    }; /* On many systems, null argv or envp are treated as {0} */
    char **preargv = NULL;
    task_t *curr = task_current();

    if ((ret = exec_info_init(&info)) < 0) goto fail_init;
    if ((ret = exec_file_open(&info, path, &n)) < 0) goto fail_open;

    {
        node_t *final;
        ret = exec_shebang_load_node(n, &final, &preargv);
        if (ret < 0 && ret != -ENOEXEC) goto fail_shebang;
        n = final;
    }

    char **argvk = duparg(preargv, argv ? argv : nullist),
         **envpk = duparg(NULL, envp ? envp : nullist);

    path = strdup(path);
    /*
     * create a new pagetable. elf_load may cause #PF which will be handled with
     * the current address space and its vma. if execve fails, the oldpgt will
     * be applied
     */
    addr_t oldpgt = curr->pgt;
    vm_space_t *oldvsp = curr->vsp;
    curr->vsp = vmm_new_space(0);
    write_cr3(curr->pgt = new_pgt());
    if ((ret = exec_elf_load_node(n, &info, true))) goto fail_elf;

    void *bp, *sp;
    sp = bp = stack();
    sp = build(sp, argvk, envpk, &info);

    task_reset_allsigs(curr);
    curr->brk = (addr_t)heap();
    brkarg(argvk);
    brkarg(envpk);
    clear_pgt(oldpgt);
    vmm_free_space(oldvsp);
    curr->did_exec = true;
    ptrace_event(PTRACE_EVENT_EXEC);

fail_elf:
    if (ret < 0) {
        write_cr3(oldpgt);
        curr->pgt = oldpgt;
        curr->vsp = oldvsp;
        return ret;
    }
    
    if (preargv) {
        for (int i = 0; preargv[i]; i++)
            free(preargv[i]);
        free(preargv);
    }
fail_shebang:
fail_open:
fail_init:
    exec_info_fini(&info);
    if (ret < 0) return ret;

    DEBUGK(K_INFO, "execve: %s starts at %p\n", path,
           info.dlstart ? info.dlstart : info.entry);
    if (info.dlstart) arch_goto_user(sp, info.dlstart);
    arch_goto_user(sp, info.entry);
    __builtin_unreachable();
}
