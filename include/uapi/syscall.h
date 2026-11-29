/*
 * BRK kernel system-call ABI.
 *
 * Naming rules:
 *
 *   1. verb_OBJECT, upper case, words separated by underscores
 *      (GET_PROC, SET_UMASK, CREATE_THR).
 *   2. Numbers follow the table order: entries are grouped by
 *      subsystem and numbered densely from 0.  When an entry is
 *      withdrawn, the table is repacked.  Kernel, libc and the
 *      on-target compiler are always built together from this
 *      tree, so names are the interface; numbers are internal.
 *      Nothing outside this tree may hard-code a number.
 *   3. Only kernel primitives live here: a POSIX entry point that
 *      libc can compose from this table belongs in the C library.
 *   4. The object may be elided when it is the operation's primary
 *      argument (CONNECT, BIND: the socket fd).
 *   5. Names that denote a whole concept are kept whole (FUTEX,
 *      IOCTL, MMAP).
 *   6. _FD marks the fd-based twin of a path operation
 *      (TRUNC / TRUNC_FD).
 *   7. Abbreviations are frozen.  New syscalls must use these exact
 *      tokens and must not introduce synonyms.  Message-queue verbs
 *      come first: OPEN_MQ, SEND_MQ, never MQ_OPEN.
 *
 * Frozen abbreviations:
 *
 *   PROC     process            THR      thread
 *   SIG      signal             SIGACT   sigaction
 *   SIGMASK  signal mask        SIGPEND  pending signal
 *   CLK      clock              CTX      context
 *   SOCK     socket             SOCKADDR socket address
 *   PEERADDR peer address       SOCKOPT  socket option
 *   MQ       message queue      ATTR     attribute
 *   EFF      effective          SAV      saved
 *   PREALLOC preallocate        TRUNC    truncate
 *   FTIME    file times         SYSINFO  system info
 *   DIR      directory          FD       file descriptor
 *   IOV      iovec
 *
 * Extending this table is an ABI naming change, not an implementation
 * detail.
 *
 * Path resolution is uniform: every path operation takes a (dirfd,
 * path) pair, with AT_FDCWD for absolute paths.  The old *_AT
 * suffixes are gone because there is no suffix-less twin to tell
 * apart; the pair IS the primitive.
 *
 * Each SYS_* entry below is documented with its equivalent C prototype
 * using the __brk_* ABI types.  These are kernel primitives; libc may
 * expose a different POSIX wrapper around the same operation.
 */
#ifndef _UAPI_SYSCALL_H
#define _UAPI_SYSCALL_H

#include <uapi/asm/syscall.h>

/* __brk_ssize_t sys_read(int fd, char *buf, __brk_size_t count) */
#define SYS_READ __NR_READ

/* __brk_ssize_t sys_write(int fd, const char *buf, __brk_size_t count) */
#define SYS_WRITE __NR_WRITE

/* int sys_close(int fd) */
#define SYS_CLOSE __NR_CLOSE

/* __brk_off_t sys_seek(int fd, __brk_off_t offset, int whence) */
#define SYS_SEEK __NR_SEEK

/* __brk_ssize_t sys_read_iov(int fd, const struct __brk_iovec *iov, int iovcnt) */
#define SYS_READ_IOV __NR_READ_IOV

/* __brk_ssize_t sys_write_iov(int fd, const struct __brk_iovec *iov, int iovcnt) */
#define SYS_WRITE_IOV __NR_WRITE_IOV

/* int sys_dup(int oldfd) */
#define SYS_DUP __NR_DUP

/* int sys_dup_fd(int oldfd, int newfd, int flags) */
#define SYS_DUP_FD __NR_DUP_FD

/* int sys_pipe(int *pipefd, int flags) */
#define SYS_PIPE __NR_PIPE

/* int sys_trunc(const char *path, __brk_off_t length) */
#define SYS_TRUNC __NR_TRUNC

/* int sys_trunc_fd(int fd, __brk_off_t length) */
#define SYS_TRUNC_FD __NR_TRUNC_FD

/* int sys_prealloc(int fd, int mode, __brk_off_t offset, __brk_off_t len) */
#define SYS_PREALLOC __NR_PREALLOC

/*
 * int sys_stat(int dirfd, const char *path, int flags,
 *              struct __brk_stat *buf)
 */
#define SYS_STAT __NR_STAT

/* int sys_open(int dirfd, const char *path, int flags, __brk_mode_t mode) */
#define SYS_OPEN __NR_OPEN

/* int sys_mkdir(int dirfd, const char *path, __brk_mode_t mode) */
#define SYS_MKDIR __NR_MKDIR

/*
 * int sys_mknod(int dirfd, const char *path, __brk_mode_t mode,
 *               __brk_dev_t dev)
 */
#define SYS_MKNOD __NR_MKNOD

/*
 * int sys_chown(int dirfd, const char *path, __brk_uid_t uid,
 *               __brk_gid_t gid, int flags)
 */
#define SYS_CHOWN __NR_CHOWN

/* int sys_unlink(int dirfd, const char *path, int flags) */
#define SYS_UNLINK __NR_UNLINK

/*
 * int sys_rename(int olddirfd, const char *oldpath, int newdirfd,
 *                const char *newpath)
 */
#define SYS_RENAME __NR_RENAME

/*
 * int sys_link(int olddirfd, const char *oldpath, int newdirfd,
 *              const char *newpath, int flags)
 */
#define SYS_LINK __NR_LINK

/* int sys_symlink(const char *target, int newdirfd, const char *linkpath) */
#define SYS_SYMLINK __NR_SYMLINK

/*
 * __brk_ssize_t sys_readlink(int dirfd, const char *path, char *buf,
 *                            __brk_size_t bufsiz)
 */
#define SYS_READLINK __NR_READLINK

/* int sys_chmod(int dirfd, const char *path, __brk_mode_t mode, int flags) */
#define SYS_CHMOD __NR_CHMOD

/* int sys_access(int dirfd, const char *path, int mode, int flags) */
#define SYS_ACCESS __NR_ACCESS

/* __brk_ssize_t sys_read_dir(int fd, void *buf, __brk_size_t size, int flags) */
#define SYS_READ_DIR __NR_READ_DIR

/*
 * int sys_set_ftime(int dirfd, const char *path,
 *                        const struct __brk_timespec *times, int flags)
 */
#define SYS_SET_FTIME __NR_SET_FTIME

/* int sys_stat_fs(const char *path, struct __brk_statfs *buf) */
#define SYS_STAT_FS __NR_STAT_FS

/* int sys_stat_fs_fd(int fd, struct __brk_statfs *buf) */
#define SYS_STAT_FS_FD __NR_STAT_FS_FD

/* int sys_get_cwd(char *buf, __brk_size_t size) */
#define SYS_GET_CWD __NR_GET_CWD

/* int sys_chdir(const char *path) */
#define SYS_CHDIR __NR_CHDIR

/* int sys_chdir_fd(int fd) */
#define SYS_CHDIR_FD __NR_CHDIR_FD

/* __brk_mode_t sys_set_umask(__brk_mode_t mask) */
#define SYS_SET_UMASK __NR_SET_UMASK

/* void sys_sync(void) */
#define SYS_SYNC __NR_SYNC

/* int sys_sync_fd(int fd) */
#define SYS_SYNC_FD __NR_SYNC_FD

/* int sys_sync_data_fd(int fd) */
#define SYS_SYNC_DATA_FD __NR_SYNC_DATA_FD

/*
 * void *sys_mmap(void *addr, __brk_size_t length, int prot, int flags,
 *                int fd, __brk_off_t offset)
 */
#define SYS_MMAP __NR_MMAP

/* int sys_mprotect(void *addr, __brk_size_t len, int prot) */
#define SYS_MPROTECT __NR_MPROTECT

/* int sys_munmap(void *addr, __brk_size_t len) */
#define SYS_MUNMAP __NR_MUNMAP

/* int sys_msync(void *addr, __brk_size_t len, int flags) */
#define SYS_MSYNC __NR_MSYNC

/* __brk_pid_t sys_fork(void) */
#define SYS_FORK __NR_FORK

/* int sys_exec(const char *path, char *const argv[], char *const envp[]) */
#define SYS_EXEC __NR_EXEC

/* void sys_exit(int status) */
#define SYS_EXIT __NR_EXIT

/* void sys_exit_all(int status) */
#define SYS_EXIT_ALL __NR_EXIT_ALL

/*
 * int sys_wait(int idtype, __brk_pid_t id, __brk_siginfo_t *infop,
 *              int options)
 */
#define SYS_WAIT __NR_WAIT

/* int sys_get_proc(struct __brk_proc *buf) */
#define SYS_GET_PROC __NR_GET_PROC

/* __brk_pid_t sys_create_thr(const struct __brk_thread_create_args *args) */
#define SYS_CREATE_THR __NR_CREATE_THR

/*
 * int sys_futex(__brk_u32 *uaddr, int op, __brk_u32 val,
 *               const struct __brk_timespec *timeout, __brk_u32 *uaddr2,
 *               __brk_u32 val3)
 */
#define SYS_FUTEX __NR_FUTEX

/* int sys_yield(void) */
#define SYS_YIELD __NR_YIELD

/* int sys_get_sysinfo(struct __brk_sysinfo *buf) */
#define SYS_GET_SYSINFO __NR_GET_SYSINFO

/* int sys_get_times(struct __brk_times *buf) */
#define SYS_GET_TIMES __NR_GET_TIMES

/* int sys_set_uid_real(__brk_uid_t uid) */
#define SYS_SET_UID_REAL __NR_SET_UID_REAL

/* int sys_set_gid_real(__brk_gid_t gid) */
#define SYS_SET_GID_REAL __NR_SET_GID_REAL

/* int sys_set_uid_eff(__brk_uid_t uid) */
#define SYS_SET_UID_EFF __NR_SET_UID_EFF

/* int sys_set_gid_eff(__brk_gid_t gid) */
#define SYS_SET_GID_EFF __NR_SET_GID_EFF

/* int sys_set_uid_sav(__brk_uid_t uid) */
#define SYS_SET_UID_SAV __NR_SET_UID_SAV

/* int sys_set_gid_sav(__brk_gid_t gid) */
#define SYS_SET_GID_SAV __NR_SET_GID_SAV

/* int sys_set_pgid(__brk_pid_t pid, __brk_pid_t pgid) */
#define SYS_SET_PGID __NR_SET_PGID

/* __brk_pid_t sys_set_sid(void) */
#define SYS_SET_SID __NR_SET_SID

/* __brk_pid_t sys_get_pgid(__brk_pid_t pid) */
#define SYS_GET_PGID __NR_GET_PGID

/* __brk_pid_t sys_get_sid(__brk_pid_t pid) */
#define SYS_GET_SID __NR_GET_SID

/* int sys_send_sig(__brk_pid_t pid, int sig) */
#define SYS_SEND_SIG __NR_SEND_SIG

/*
 * int sys_set_sigact(int sig, const struct __brk_sigaction *act,
 *                    struct __brk_sigaction *oact)
 */
#define SYS_SET_SIGACT __NR_SET_SIGACT

/*
 * int sys_set_sigmask(int how, const __brk_sigset_t *set,
 *                     __brk_sigset_t *oldset)
 */
#define SYS_SET_SIGMASK __NR_SET_SIGMASK

/* int sys_get_sigpend(__brk_sigset_t *set) */
#define SYS_GET_SIGPEND __NR_GET_SIGPEND

/*
 * int sys_wait_sig(const __brk_sigset_t *set,
 *                     const struct __brk_timespec *timeout,
 *                     __brk_siginfo_t *info, int flags)
 */
#define SYS_WAIT_SIG __NR_WAIT_SIG

/* WAIT_SIGNAL flags
 * install @set as the mask and sleep
 * until a delivery, sigsuspend-style;
 * the caller restores the old mask
 * after the handler returns */
#define SIG_WAIT_SETMASK 1

/* int sys_get_clk(int clockid, struct __brk_timespec *tp) */
#define SYS_GET_CLK __NR_GET_CLK

/* int sys_set_clk(int clockid, const struct __brk_timespec *tp) */
#define SYS_SET_CLK __NR_SET_CLK

/*
 * int sys_sleep_clk(int clockid, int flags,
 *                     const struct __brk_timespec *req,
 *                     struct __brk_timespec *rem)
 */
#define SYS_SLEEP_CLK __NR_SLEEP_CLK

/* int sys_create_sock(int family, int type, int protocol) */
#define SYS_CREATE_SOCK __NR_CREATE_SOCK

/* int sys_connect(int fd, const void *addr, __brk_socklen_t addrlen) */
#define SYS_CONNECT __NR_CONNECT

/* int sys_bind(int fd, const void *addr, __brk_socklen_t addrlen) */
#define SYS_BIND __NR_BIND

/* int sys_listen(int fd, int backlog) */
#define SYS_LISTEN __NR_LISTEN

/* int sys_accept(int fd, void *addr, __brk_socklen_t *addrlen, int flags) */
#define SYS_ACCEPT __NR_ACCEPT

/*
 * __brk_ssize_t sys_send_sock(int fd, const void *buf, __brk_size_t len,
 *                           int flags, const void *addr,
 *                           __brk_socklen_t addrlen)
 */
#define SYS_SEND_SOCK __NR_SEND_SOCK

/*
 * __brk_ssize_t sys_recv_sock(int fd, void *buf, __brk_size_t len,
                               int flags,
 *                             void *addr, __brk_socklen_t *addrlen)
 */
#define SYS_RECV_SOCK __NR_RECV_SOCK

/* int sys_shutdown(int fd, int how) */
#define SYS_SHUTDOWN __NR_SHUTDOWN

/* int sys_get_sockaddr(int fd, void *addr, __brk_socklen_t *addrlen) */
#define SYS_GET_SOCKADDR __NR_GET_SOCKADDR

/* int sys_get_peeraddr(int fd, void *addr, __brk_socklen_t *addrlen) */
#define SYS_GET_PEERADDR __NR_GET_PEERADDR

/*
 * int sys_set_sockopt(int fd, int level, int optname, const void *optval,
 *                      __brk_socklen_t optlen)
 */
#define SYS_SET_SOCKOPT __NR_SET_SOCKOPT

/*
 * int sys_get_sockopt(int fd, int level, int optname, void *optval,
 *                      __brk_socklen_t *optlen)
 */
#define SYS_GET_SOCKOPT __NR_GET_SOCKOPT

/*
 * int sys_poll(struct __brk_pollfd *fds, __brk_nfds_t nfds,
 *              const struct __brk_timespec *timeout,
 *              const __brk_sigset_t *sigmask)
 */
#define SYS_POLL __NR_POLL

/* int sys_ioctl(int fd, unsigned int cmd, unsigned long arg) */
#define SYS_IOCTL __NR_IOCTL

/* void sys_restore_ctx(void) */
#define SYS_RESTORE_CTX __NR_RESTORE_CTX

/*
 * int sys_open_mq(const char *name, int oflag, __brk_mode_t mode,
 *                 const struct __brk_mq_attr *attr)
 */
#define SYS_OPEN_MQ __NR_OPEN_MQ

/* int sys_unlink_mq(const char *name) */
#define SYS_UNLINK_MQ __NR_UNLINK_MQ

/*
 * int sys_send_mq(int fd, const char *msg, __brk_size_t len,
 *                 unsigned int prio, const struct __brk_timespec *timeout)
 */
#define SYS_SEND_MQ __NR_SEND_MQ

/*
 * __brk_ssize_t sys_recv_mq(int fd, char *msg, __brk_size_t len,
 *                              unsigned int *prio,
 *                              const struct __brk_timespec *timeout)
 */
#define SYS_RECV_MQ __NR_RECV_MQ

/* int sys_get_mqattr(int fd, struct __brk_mq_attr *attr) */
#define SYS_GET_MQATTR __NR_GET_MQATTR

/*
 * int sys_set_mqattr(int fd, const struct __brk_mq_attr *newattr,
 *                    struct __brk_mq_attr *oldattr)
 */
#define SYS_SET_MQATTR __NR_SET_MQATTR

/* Highest valid syscall number and the size of the dispatch table. */
#define SYS_MAX __NR_SYSCALL_MAX
#define SYS_COUNT (SYS_MAX + 1)

#endif
