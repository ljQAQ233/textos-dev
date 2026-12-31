#ifndef __TASK_H__
#define __TASK_H__

// #include <Cpu.h>

#include <intr.h>

typedef struct
{
    u64  r15;
    u64  r14;
    u64  r13;
    u64  r12;
    u64  rbx;
    u64  rbp;
    u64  rip;
} task_frame_t;

#include <bits/rusage.h>
#include <textos/file.h>
#include <textos/ktimer.h>
#include <textos/signal.h>
#include <textos/mm/mman.h>
#include <textos/klib/list.h>

enum task_state
{
    TASK_DIE = 0, // Dead
    TASK_PRE = 1, // Prepared
    TASK_RUN = 2, // Running
    TASK_SLP = 3, // Sleep
    TASK_BLK = 4, // Blocked
    TASK_STP = 5, // Stoped
    TASK_INI = 6, // Initializing
};

#define MAX_FILE 32

struct task
{
    // context - DO NOT EDIT THOSE FIELDS!!!
    addr_t istk; // tss
    task_frame_t *frame;
    intr_frame_t *iframe;
    intr_frame_t *sframe;
    int syscallno;
    void *fpu;

    enum task_state stat;
    enum task_state stat_before_stop;
    u64 tick; // default ticks it has
    u64 curr; // current ticks it has
    ktimer_t btmr;
    ktimer_t alarm;
    list_t blist;
    int bretval; // block return value
    bool did_exec;

    int retval;  // retval is the wstatus
    int waitpid; // child to wait or accepted child, 0 means not waiting
    int waitopt; // wait4 options

    uid_t ruid; // real uid
    uid_t euid; // effective uid
    uid_t suid; // saved set-uid
    gid_t rgid; // real gid
    gid_t egid; // effective gid
    gid_t sgid; // saved set-gid
    gid_t *supgids;
    u16 umask;
    int pid;
    int sid;
    int ppid;
    int pgid;

    node_t *cwd;
    struct vfs_mnt_space *cwd_space;
    file_t *files[MAX_FILE];
    devst_t *ctrltty;

    addr_t pgt;
    addr_t mmap;
    addr_t brk;
    vm_space_t *vsp;

    // signal
    int sigcurr;
    sigset_t sigpend;
    sigset_t sigmask;
    sigaction_t sigacts[_NSIG];

    // perf
    u64 utime;
    u64 stime;
    u64 _ustart;
    u64 _sstart;

    // debug
    bool dbg_byemu;
    bool dbg_traced;  // PTRACE_TRACEME is set
    bool dbg_waiting; // wait for tracing
    int dbg_options;  // setoptions or internal flags
    struct task *dbg_tracer;
};

void task_schedule();
void task_yield();

task_t *task_current();
task_t *task_get(int pid);
task_t *task_foreach_next(task_t *curr);

#define TC_USER     0
#define TC_KERN     1
#define TC_TYPE(x)  (x & 1)

void task_reset_allsigs(task_t *tsk);
void task_fade_kernproc(task_t *tsk);
task_t *task_create(void *main, int args);

int task_fork();

int task_block(task_t *tsk, list_t *blist, int stat, u64 timeout);
void task_unblock(task_t *tsk, int reason);
int task_sleep(u64 ms, u64 *rms);

void task_exit(int val);

#define WNOHANG   1
#define WUNTRACED 2

#define WSTOPPED   2
#define WEXITED    4
#define WCONTINUED 8
#define WNOWAIT    0x1000000

#define WNOSTATUS -1

void task_report_wstat(task_t *tsk);
int task_wait(int pid, int *stat, int opt, struct rusage *ru);

#define WEXITSTATUS(s)  (((s) & 0xff00) >> 8)
#define WTERMSIG(s)     ((s) & 0x7f)
#define WSTOPSIG(s)     WEXITSTATUS(s)
#define WCOREDUMP(s)    ((s) & 0x80)
#define WIFEXITED(s)    (!WTERMSIG(s))
#define WIFSTOPPED(s)   ((short)((((s) & 0xffff) * 0x10001U) >> 8) > 0x7f00)
#define WIFSIGNALED(s)  (((s) & 0xffff) - 1U < 0xffu)
#define WIFCONTINUED(s) ((s) == 0xffff)

/* mark stime's start and end, or discard the current count */
void task_stime_enter();
void task_stime_exit();
void task_stime_discard();
void task_look_rusage(task_t *tsk, struct rusage *ru);
int task_peek_word(task_t *tsk, addr_t addr, unsigned long *word);

#define TASK_MAX 16

extern task_t *table[TASK_MAX];

#endif
