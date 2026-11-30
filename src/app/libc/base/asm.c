#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <sys/dir.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <sys/syscall.h>
#include <bits/a-sc.h>

extern int errno;
extern long (**__sc_redir)(long, long, long, long, long, long);

// According to the SysV ABI :
// Returning from the syscall, register %rax contains the result of the system-call. A
// value in the range between -4095 and -1 indicates an error, it is -errno.
static long syscall_ret(long ret)
{
    if ((unsigned long)ret > -4096UL)
    {
        errno = -ret;
        return -1;
    }
    return ret;
}

long syscall(long num, ...)
{
    va_list ap;
    va_start(ap, num);
    __sc_type a0 = num;
    __sc_type a1 = va_arg(ap, __sc_type);
    __sc_type a2 = va_arg(ap, __sc_type);
    __sc_type a3 = va_arg(ap, __sc_type);
    __sc_type a4 = va_arg(ap, __sc_type);
    __sc_type a5 = va_arg(ap, __sc_type);
    __sc_type a6 = va_arg(ap, __sc_type);
    va_end(ap);

    long r;
    r = __sc_redir && __sc_redir[a0] // redir if needed
            ? __sc_redir[a0](a1, a2, a3, a4, a5, a6)
            : __syscall(a0, a1, a2, a3, a4, a5, a6);
    return syscall_ret(r);
}

int fork()
{
    return syscall(SYS_fork);
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    return syscall(SYS_execve, path, argv, envp);
}

__attribute__((noreturn))
void _exit(int stat)
{
    syscall(SYS_exit, stat);
    __builtin_unreachable();
}

int pause()
{
    return syscall(SYS_pause);
}

int wait4(int pid, int *stat, int opt, void *rusage)
{
    return syscall(SYS_wait4, pid, stat, opt, rusage);
}

__attribute__((naked))
__attribute__((noreturn))
void __restorer()
{
    asm volatile(
        "syscall\n"
        :
        : "a"(15)
        : "rcx", "r11", "memory"
        );
}

void (*signal(int signum, void (*handler)(int)))(int)
{
    struct sigaction act = {
        .sa_handler = handler,
        .sa_flags = SA_RESTART,
        .sa_mask = 0,
    }, old;
    if (sigaction(signum, &act, &old) < 0)
        return SIG_ERR;
    return old.sa_handler;
}

int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact)
{
    if (act) {
        struct sigaction __act = {
            .sa_handler = act->sa_handler,
            .sa_flags = act->sa_flags | SA_RESTORER,
            .sa_mask = act->sa_mask,
            .sa_restorer = __restorer
        };
        return syscall(SYS_sigaction, signum, &__act, oldact);
    }
    return syscall(SYS_sigaction, signum, 0, oldact);
}

int sigprocmask(int how, const sigset_t *set, sigset_t *oset)
{
    return syscall(SYS_sigprocmask, how, set, oset);
}

int sigsuspend(const sigset_t *sigmask)
{
    return syscall(SYS_sigsuspend, sigmask);
}

int kill(int pid, int sig)
{
    return syscall(SYS_kill, pid, sig);
}

int raise(int sig)
{
    return kill(getpid(), sig);
}

int uname(struct utsname *name)
{
    return syscall(SYS_uname, name);
}

int gethostname(char *name, size_t len)
{
    char b[1 << 9];
    struct utsname *u = (struct utsname *)b;
    if (uname(u) < 0)
        return -1;
    
    size_t nlen = strlen(u->nodename);
    if (nlen + 1 > len)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(name, u->nodename, nlen);
    return 0;
}

int sethostname(const char *name, size_t len)
{
    return syscall(SYS_sethostname, name, len);
}

int open(const char *path, int flgs, ...)
{
    int mode = 0;
    if (flgs & O_CREAT)
    {
        va_list ap;
        va_start(ap, flgs);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return syscall(SYS_open, path, flgs, mode);
}

int creat(const char *path, mode_t mode)
{
    return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

int fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    int arg = va_arg(ap, int);
    va_end(ap);
    return syscall(SYS_fcntl, fd, cmd, arg);
}

ssize_t read(int fd, void *buf, size_t cnt)
{
    return syscall(SYS_read, fd, buf, cnt);
}

ssize_t readv(int fd, const struct iovec *iov, int iovcnt)
{
    return syscall(SYS_readv, fd, iov, iovcnt);
}

ssize_t write(int fd, const void *buf, size_t cnt)
{
    return syscall(SYS_write, fd, buf, cnt);
}

ssize_t writev(int fd, const struct iovec *iov, int iovcnt)
{
    return syscall(SYS_writev, fd, iov, iovcnt);
}

off_t lseek(int fd, off_t off, int whence)
{
    return syscall(SYS_lseek, fd, off, whence);
}

ssize_t __readdir(int fd, void *buf, size_t mx)
{
    return syscall(SYS_readdir, fd, buf, mx);
}

int __seekdir(int fd, size_t *pos)
{
    return syscall(SYS_seekdir, fd, pos);
}

int close(int fd)
{
    return syscall(SYS_close, fd);
}

int stat(const char *path, struct stat *sb)
{
    return syscall(SYS_stat, path, sb);
}

int lstat(const char *path, struct stat *sb)
{
    return syscall(SYS_lstat, path, sb);
}

int fstat(int fd, struct stat *sb)
{
    return syscall(SYS_fstat, sb);
}

int ioctl(int fd, int req, ...)
{
    va_list args;
    va_start(args, req);
    void *argp = va_arg(args, void *);
    va_end(args);

    return syscall(SYS_ioctl, fd, req, argp);
}

int access(const char *path, int amode)
{
    return syscall(SYS_access, path, amode);
}

int chown(const char *path, uid_t owner, gid_t group)
{
    return syscall(SYS_chown, path, owner, group);
}

int fchown(int fd, uid_t owner, gid_t group)
{
    return syscall(SYS_fchown, fd, owner, group);
}

int chmod(const char *path, mode_t mode)
{
    return syscall(SYS_chmod, path, mode);
}

int fchmod(int fd, mode_t mode)
{
    return syscall(SYS_fchmod, fd, mode);
}

int dup(int fd)
{
    return syscall(SYS_dup, fd);
}

int dup2(int oldfd, int newfd)
{
    return syscall(SYS_dup2, oldfd, newfd);
}

int pipe(int fds[2])
{
    return syscall(SYS_pipe, fds);
}

int rename(const char *oldpath, const char *newpath)
{
    return syscall(SYS_rename, oldpath, newpath);
}

int mknod(const char *path, mode_t mode, dev_t dev)
{
    return syscall(SYS_mknod, path, mode, dev);
}

int mkfifo(const char *path, mode_t mode)
{
    return mknod(path, mode | S_IFIFO, 0);
}

int mount(const char *src, const char *dst, const char *filesystemtype,
          unsigned long mountflags, const void *data)
{
    return syscall(SYS_mount, src, dst, filesystemtype, mountflags, data);
}

int mount2(const char *src, const char *dst)
{
    return syscall(SYS_mount2, src, dst);
}

int umount2(const char *target, int flags)
{
    return syscall(SYS_umount2, target, flags);
}

int umount(const char *target)
{
    return umount2(target, 0);
}

int chdir(const char *path)
{
    return syscall(SYS_chdir, path);
}

int mkdir(const char *path, mode_t mode)
{
    return syscall(SYS_mkdir, path, mode);
}

int rmdir(const char *path)
{
    return syscall(SYS_rmdir, path);
}

int unlink(const char *path)
{
    return syscall(SYS_unlink, path);
}

int symlink(const char *linkto, const char *path)
{
    return syscall(SYS_symlink, linkto, path);
}

ssize_t readlink(const char *path, char *buf, size_t bufsize)
{
    return syscall(SYS_readlink, path, buf, bufsize);
}

char *getcwd(char *buf, size_t size)
{
    // syscall_ret will handle errno
    return (char *)syscall(SYS_getcwd, buf, size);
}

int socket(int domain, int type, int proto)
{
    return syscall(SYS_socket, domain, type, proto);
}

int bind(int fd, struct sockaddr *addr, socklen_t len)
{
    return syscall(SYS_bind, fd, addr, len);
}

int listen(int fd, int backlog)
{
    return syscall(SYS_listen, fd, backlog);
}

int accept(int fd, struct sockaddr *addr, socklen_t *len)
{
    return syscall(SYS_accept, fd, addr, len);
}

int connect(int fd, struct sockaddr *addr, socklen_t len)
{
    return syscall(SYS_connect, fd, addr, len);
}

int shutdown(int fd, int how)
{
    return syscall(SYS_shutdown, fd, how);
}

int getsockname(int fd, struct sockaddr *addr, socklen_t *len)
{
    return syscall(SYS_getsockname, fd, addr, len);
}

int getpeername(int fd, struct sockaddr *addr, socklen_t *len)
{
    return syscall(SYS_getpeername, fd, addr, len);
}

ssize_t sendmsg(int fd, struct msghdr *msg, int flags)
{
    return syscall(SYS_sendmsg, fd, msg, flags);
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags)
{
    return syscall(SYS_recvmsg, fd, msg, flags);
}

ssize_t sendto(int fd, void *buf, size_t len, int flags, struct sockaddr *dst, socklen_t dlen)
{
    return syscall(SYS_sendto, fd, buf, len, flags, dst, dlen);
}

ssize_t recvfrom(int fd, void *buf, size_t len, int flags, struct sockaddr *src, socklen_t *slen)
{
    return syscall(SYS_recvfrom, fd, buf, len, flags, src, slen);
}

ssize_t send(int fd, void *buf, size_t len, int flags)
{
    return sendto(fd, buf, len, flags, NULL, 0);
}

ssize_t recv(int fd, void *buf, size_t len, int flags)
{
    return recvfrom(fd, buf, len, flags, NULL, 0);
}

void *mmap(void *addr, size_t len, int prot, int flgs, int fd, off_t off)
{
    return (void *)syscall(SYS_mmap, addr, len, prot, flgs, fd, off);
}

int mprotect(void *addr, size_t len, int prot)
{
    return syscall(SYS_mprotect, addr, len, prot);
}

int munmap(void *addr, size_t len)
{
    return syscall(SYS_munmap, addr, len);
}

int brk(void *ptr)
{
    void *ret = (void *)syscall(SYS_brk, ptr);
    if (ret < ptr) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

void *sbrk(intptr_t inc)
{
    void *curr = (void *)syscall(SYS_brk, 0);
    if (inc && brk(curr + inc) < 0) {
        return (void *)-1;
    }
    return curr;
}

int getuid()
{
    return syscall(SYS_getuid);
}

int getgid()
{
    return syscall(SYS_getgid);
}

int geteuid()
{
    return syscall(SYS_geteuid);
}

int getegid()
{
    return syscall(SYS_getegid);
}

int setuid(uid_t uid)
{
    return syscall(SYS_setuid, uid);
}

int setgid(gid_t gid)
{
    return syscall(SYS_setgid, gid);
}

int setreuid(uid_t ruid, uid_t euid)
{
    return syscall(SYS_setreuid, ruid, euid);
}

int setregid(gid_t rgid, gid_t egid)
{
    return syscall(SYS_setregid, rgid, egid);
}

int getgroups(int size, gid_t *list)
{
    return syscall(SYS_getgroups, size, list);
}

int setgroups(int size, gid_t *list)
{
    return syscall(SYS_setgroups, size, list);
}

pid_t getsid(pid_t pid)
{
    return syscall(SYS_getsid, pid);
}

pid_t setsid()
{
    return syscall(SYS_setsid);
}

pid_t getpgid(pid_t pid)
{
    return syscall(SYS_getpgid, pid);
}

pid_t getpgrp()
{
    return getpgid(0);
}

int setpgid(pid_t pid, pid_t pgid)
{
    return syscall(SYS_setpgid, pid, pgid);
}

pid_t getpid()
{
    return syscall(SYS_getpid);
}

pid_t getppid()
{
    return syscall(SYS_getppid);
}

unsigned alarm(unsigned seconds)
{
    return syscall(SYS_alarm, seconds);
}

/* sys/time.h */
int gettimeofday(struct timeval *tp, void *restrict tzp)
{
    return syscall(SYS_gettimeofday, tp, tzp);
}

#include <time.h>

/* time.h */
time_t time(time_t *tp)
{
    return syscall(SYS_time, tp);
}

int nanosleep(const struct timespec *rqtp, struct timespec *rmtp)
{
    return syscall(SYS_nanosleep, rqtp, rmtp);
}

#include <sys/times.h>

/* sys/times.h */
clock_t times(struct tms *buf)
{
    return syscall(SYS_times, buf);
}

#include <poll.h>

int poll(struct pollfd fds[], nfds_t nfds, int timeout /* ms */)
{
    return syscall(SYS_poll, fds, nfds, timeout);
}

#include <sys/select.h>

int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *errorfds,
           struct timeval *timeout)
{
    return syscall(SYS_select, nfds, readfds, writefds, errorfds, timeout);
}

/* picked from musl */
/* sys/ptrace.h */
long ptrace(int req, ...)
{
    va_list args;
    pid_t pid;
    void *addr, *data;
    long ret, result;
    va_start(args, req);
    va_end(args);
    pid = va_arg(args, pid_t);
    addr = va_arg(args, void *);
    data = va_arg(args, void *);
    if (req - 1U < 3) data = &result;
    ret = syscall(SYS_ptrace, req, pid, addr, data);
    if (ret < 0 || req - 1U >= 3) return ret;
    return result;
}
