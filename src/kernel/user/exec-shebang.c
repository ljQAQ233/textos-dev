#include <textos/errno.h>
#include <textos/fs.h>
#include <textos/klib/string.h>
#include <textos/mm.h>
#include <textos/mm/mman.h>
#include <textos/mm/vmm.h>
#include <textos/task.h>
#include <textos/user/elf.h>
#include <textos/user/exec.h>

#define ckerr(x)                       \
    do {                               \
        if ((ret = (x)) < 0) goto err; \
    } while (0)

// shebang: #!(interp) (...)
// interp received argv:
// [0] = interp
// [1] = (...)
// [?] = original argv

static inline bool issep(char c)
{
    return c == '\t' || c == ' ';
}

static inline bool exargs(const char *s_buf, const char *e_buf, char *argv[])
{
    const char *s_interp = s_buf + 2;
    const char *e_interp;
    while (s_interp < e_buf && +issep(*s_interp))
        s_interp++;
    e_interp = s_interp;
    while (e_interp < e_buf && !issep(*e_interp))
        e_interp++;
    if (s_interp == e_interp) return false;
    argv[0] = strndup(s_interp, e_interp - s_interp);

    if (*e_interp) {
        const char *s_args = e_interp;
        while (s_args < e_buf && issep(*s_args))
            s_args++;
        argv[1] = strdup(s_args);
    } else {
        argv[1] = NULL;
    }
    return true;
}

int exec_shebang_load_path_step(char *path, char *interp[], char *arg[])
{
    int ret;
    struct fs_openctx octx = {0};
    octx.sp = task_current()->cwd_space;
    octx.parent = task_current()->cwd;
    octx.path = path;
    ckerr(vfs_open(&octx));
    ckerr(exec_shebang_load_node_step(octx.node, interp, arg));
err:
    return ret;
}

/**
 * @brief try to load a script with shebang header
 *
 * @param node script file
 * @param exe exeinfo_t stores shebang info
 * @return ELOOP max depth of script reached
 * @return ENOEXEC not a script with shebang
 * @return 0 successfully loaded
 */
int exec_shebang_load_node_step(node_t *node, char *interp[], char *arg[])
{
    int ret;
    char *argv[2];
    int bufsz = EXEC_SHEBANG_MAXLEN;
    char *buf = malloc(bufsz);
    const char *e_buf; // points to NUL
    struct fs_openctx octx = {0};
    octx.node = node;

    ret = vfs_read(&octx, buf, bufsz, 0);
    if (ret < 0) goto fail;

    ret = -ENOEXEC;
    if (buf[bufsz - 1] == '\n') {
        buf[bufsz - 1] = '\0';
        e_buf = buf + bufsz - 1;
    } else {
        buf[bufsz - 1] = '\0';
        char *nl = strchr(buf, '\n');
        if (!nl) goto fail;
        *nl = '\0';
        e_buf = nl;
    }
    if (buf[0] != '#' || buf[1] != '!') goto fail;
    if (!exargs(buf, e_buf, argv)) goto fail;
    *interp = argv[0];
    *arg = argv[1];
    DEBUGK(K_TRACE, "load shebang from %s, got %s %s\n", node->name, *interp,
           *arg);
    ret = 0;
fail:
    free(buf);
    return ret;
}

#define swap_str(a, b) \
    do {               \
        char *t = a;   \
        a = b;         \
        b = t;         \
    } while (0)

int exec_shebang_load_node(node_t *node, node_t **final_node, char **prepend[])
{
    int ret;
    int argc = 0;
    node_t *n = node;
    char **argv = malloc(2 * EXEC_SHEBANG_MAXDEP * sizeof(char *) + 1);
    struct fs_openctx octx = {0};
    for (int dep = 0;; dep++) {
        if (dep >= EXEC_SHEBANG_MAXDEP) {
            ret = -ELOOP;
            goto err;
        }
        char *interp, *arg;
        ckerr(exec_shebang_load_node_step(n, &interp, &arg));
        if (arg) argv[argc++] = arg;
        if (interp) argv[argc++] = interp;
        octx.sp = task_current()->cwd_space;
        octx.parent = task_current()->cwd;
        octx.path = interp;
        octx.file_flgs = 0;
        octx.mode = 0;
        ckerr(vfs_open(&octx));
        n = octx.node;
    }
err:
    if (ret == -ENOEXEC) {
        *final_node = n;
        for (int i = 0, j = argc - 1; i < j; i++, j--)
            swap_str(argv[i], argv[j]);
        argv[argc] = NULL;
        *prepend = argv;
    }
    if (ret != -ENOEXEC) {
        while (argc-- > 0)
            free(argv[argc]);
        free(argv);
    }
    return ret;
}
