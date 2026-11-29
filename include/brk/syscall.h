#ifndef _BRK_SYSCALL_H
#define _BRK_SYSCALL_H

#include <brk/types.h>
#include <stddef.h>
#include <uapi/syscall.h>

struct file;
struct trap_frame;

#define SYSCALL_MAX_ARGS 6

struct syscall_ctx {
	struct trap_frame *regs;
	u64 nr;
	u64 args[SYSCALL_MAX_ARGS];
};

void syscall(void);

u64 syscall_arg_raw(const struct syscall_ctx *ctx, unsigned int argno);
void *syscall_arg_ptr(const struct syscall_ctx *ctx, unsigned int argno);
int syscall_arg_int(const struct syscall_ctx *ctx, unsigned int argno);
long syscall_arg_long(const struct syscall_ctx *ctx, unsigned int argno);
size_t syscall_arg_size(const struct syscall_ctx *ctx, unsigned int argno);
user_addr_t syscall_arg_user(const struct syscall_ctx *ctx, unsigned int argno);

long sys_read(const struct syscall_ctx *ctx);
long sys_write(const struct syscall_ctx *ctx);
long sys_exit(const struct syscall_ctx *ctx);
long sys_exit_all(const struct syscall_ctx *ctx);
long sys_create_thr(const struct syscall_ctx *ctx);
long sys_clone(const struct syscall_ctx *ctx);
long sys_futex(const struct syscall_ctx *ctx);
long sys_close(const struct syscall_ctx *ctx);
long sys_ioctl(const struct syscall_ctx *ctx);
long sys_trunc(const struct syscall_ctx *ctx);
long sys_trunc_fd(const struct syscall_ctx *ctx);
long sys_chmod(const struct syscall_ctx *ctx);
long sys_fchmod(const struct syscall_ctx *ctx);
long sys_fchmodat(const struct syscall_ctx *ctx);
long sys_fchown(const struct syscall_ctx *ctx);
long sys_set_ftime(const struct syscall_ctx *ctx);
long sys_stat(const struct syscall_ctx *ctx);
long sys_fstat(const struct syscall_ctx *ctx);
long sys_open(const struct syscall_ctx *ctx);
long sys_access(const struct syscall_ctx *ctx);
long sys_faccessat(const struct syscall_ctx *ctx);
long sys_stat_fs(const struct syscall_ctx *ctx);
long sys_stat_fs_fd(const struct syscall_ctx *ctx);
long sys_prealloc(const struct syscall_ctx *ctx);
long sys_dup(const struct syscall_ctx *ctx);
long sys_fcntl(const struct syscall_ctx *ctx);
long sys_exec(const struct syscall_ctx *ctx);
long sys_set_pgid(const struct syscall_ctx *ctx);
long sys_set_sid(const struct syscall_ctx *ctx);
long sys_get_pgid(const struct syscall_ctx *ctx);
long sys_get_sid(const struct syscall_ctx *ctx);
long sys_mkdir(const struct syscall_ctx *ctx);
long sys_chdir(const struct syscall_ctx *ctx);
long sys_get_cwd(const struct syscall_ctx *ctx);
long sys_mknod(const struct syscall_ctx *ctx);
long sys_link(const struct syscall_ctx *ctx);
long sys_unlink(const struct syscall_ctx *ctx);
long sys_pipe(const struct syscall_ctx *ctx);
long sys_get_sysinfo(const struct syscall_ctx *ctx);
long sys_getpid(const struct syscall_ctx *ctx);
long sys_gettid(const struct syscall_ctx *ctx);
long sys_getppid(const struct syscall_ctx *ctx);
long sys_getuid(const struct syscall_ctx *ctx);
long sys_geteuid(const struct syscall_ctx *ctx);
long sys_getgid(const struct syscall_ctx *ctx);
long sys_getegid(const struct syscall_ctx *ctx);
long sys_getresuid(const struct syscall_ctx *ctx);
long sys_getresgid(const struct syscall_ctx *ctx);
long sys_getgroups(const struct syscall_ctx *ctx);
long sys_setgroups(const struct syscall_ctx *ctx);
long sys_setuid(const struct syscall_ctx *ctx);
long sys_setgid(const struct syscall_ctx *ctx);
long sys_setreuid(const struct syscall_ctx *ctx);
long sys_setregid(const struct syscall_ctx *ctx);
long sys_setresuid(const struct syscall_ctx *ctx);
long sys_setresgid(const struct syscall_ctx *ctx);
long sys_setfsuid(const struct syscall_ctx *ctx);
long sys_setfsgid(const struct syscall_ctx *ctx);
long sys_set_tid_address(const struct syscall_ctx *ctx);
long sys_set_robust_list(const struct syscall_ctx *ctx);
long sys_get_robust_list(const struct syscall_ctx *ctx);
long sys_uname(const struct syscall_ctx *ctx);
long sys_sysinfo(const struct syscall_ctx *ctx);
long sys_prlimit64(const struct syscall_ctx *ctx);
long sys_getrlimit(const struct syscall_ctx *ctx);
long sys_setrlimit(const struct syscall_ctx *ctx);
long sys_read_dir(const struct syscall_ctx *ctx);
long sys_wait(const struct syscall_ctx *ctx);
long sys_wait4(const struct syscall_ctx *ctx);
long sys_fork(const struct syscall_ctx *ctx);
long sys_seek(const struct syscall_ctx *ctx);
long sys_mmap(const struct syscall_ctx *ctx);
long sys_brk(const struct syscall_ctx *ctx);
long sys_munmap(const struct syscall_ctx *ctx);
long sys_madvise(const struct syscall_ctx *ctx);
long sys_mlock(const struct syscall_ctx *ctx);
long sys_munlock(const struct syscall_ctx *ctx);
long sys_mlockall(const struct syscall_ctx *ctx);
long sys_munlockall(const struct syscall_ctx *ctx);
long sys_mprotect(const struct syscall_ctx *ctx);
long sys_msync(const struct syscall_ctx *ctx);
long sys_yield(const struct syscall_ctx *ctx);
long sys_sched_getaffinity(const struct syscall_ctx *ctx);
long sys_sched_get_priority_max(const struct syscall_ctx *ctx);
long sys_sched_get_priority_min(const struct syscall_ctx *ctx);
long sys_getcpu(const struct syscall_ctx *ctx);
long sys_prctl(const struct syscall_ctx *ctx);
long sys_getrandom(const struct syscall_ctx *ctx);
long sys_send_sig(const struct syscall_ctx *ctx);
long sys_kill(const struct syscall_ctx *ctx);
long sys_tkill(const struct syscall_ctx *ctx);
long sys_tgkill(const struct syscall_ctx *ctx);
long sys_set_sigact(const struct syscall_ctx *ctx);
long sys_rt_sigaction(const struct syscall_ctx *ctx);
long sys_rt_sigprocmask(const struct syscall_ctx *ctx);
long sys_rt_sigpending(const struct syscall_ctx *ctx);
long sys_sigaltstack(const struct syscall_ctx *ctx);
long sys_set_sigmask(const struct syscall_ctx *ctx);
long sys_restore_ctx(const struct syscall_ctx *ctx);
long sys_chdir_fd(const struct syscall_ctx *ctx);
long sys_rename(const struct syscall_ctx *ctx);
long sys_renameat2(const struct syscall_ctx *ctx);
long sys_symlink(const struct syscall_ctx *ctx);
long sys_readlink(const struct syscall_ctx *ctx);
long sys_sync_fd(const struct syscall_ctx *ctx);
long sys_sync_data_fd(const struct syscall_ctx *ctx);
long sys_sync(const struct syscall_ctx *ctx);
long sys_set_uid_real(const struct syscall_ctx *ctx);
long sys_set_gid_real(const struct syscall_ctx *ctx);
long sys_set_uid_eff(const struct syscall_ctx *ctx);
long sys_set_gid_eff(const struct syscall_ctx *ctx);
long sys_set_uid_sav(const struct syscall_ctx *ctx);
long sys_set_gid_sav(const struct syscall_ctx *ctx);
long sys_get_proc(const struct syscall_ctx *ctx);
long sys_set_umask(const struct syscall_ctx *ctx);
long sys_chown(const struct syscall_ctx *ctx);

long sys_create_sock(const struct syscall_ctx *ctx);
long sys_bind(const struct syscall_ctx *ctx);
long sys_connect(const struct syscall_ctx *ctx);
long sys_listen(const struct syscall_ctx *ctx);
long sys_accept(const struct syscall_ctx *ctx);
long sys_accept3(const struct syscall_ctx *ctx);
long sys_sendmsg(const struct syscall_ctx *ctx);
long sys_recvmsg(const struct syscall_ctx *ctx);
long sys_socketpair(const struct syscall_ctx *ctx);
long sys_send_sock(const struct syscall_ctx *ctx);
long sys_recv_sock(const struct syscall_ctx *ctx);
long sys_shutdown(const struct syscall_ctx *ctx);
long sys_get_sockaddr(const struct syscall_ctx *ctx);
long sys_get_peeraddr(const struct syscall_ctx *ctx);
long sys_set_sockopt(const struct syscall_ctx *ctx);
long sys_get_sockopt(const struct syscall_ctx *ctx);

long sys_poll(const struct syscall_ctx *ctx);
long sys_pselect6(const struct syscall_ctx *ctx);

long sys_get_clk(const struct syscall_ctx *ctx);
long sys_clock_getres(const struct syscall_ctx *ctx);
long sys_nanosleep(const struct syscall_ctx *ctx);
long sys_gettimeofday(const struct syscall_ctx *ctx);
long sys_set_clk(const struct syscall_ctx *ctx);
long sys_sleep_clk(const struct syscall_ctx *ctx);
long sys_get_times(const struct syscall_ctx *ctx);
long sys_times(const struct syscall_ctx *ctx);
long sys_getrusage(const struct syscall_ctx *ctx);

long sys_read_iov(const struct syscall_ctx *ctx);
long sys_write_iov(const struct syscall_ctx *ctx);
long sys_dup_fd(const struct syscall_ctx *ctx);

long sys_get_sigpend(const struct syscall_ctx *ctx);
long sys_wait_sig(const struct syscall_ctx *ctx);
long sys_rt_sigsuspend(const struct syscall_ctx *ctx);
long sys_rt_sigtimedwait(const struct syscall_ctx *ctx);

long sys_open_mq(const struct syscall_ctx *ctx);
long sys_unlink_mq(const struct syscall_ctx *ctx);
long sys_send_mq(const struct syscall_ctx *ctx);
long sys_recv_mq(const struct syscall_ctx *ctx);
long sys_get_mqattr(const struct syscall_ctx *ctx);
long sys_set_mqattr(const struct syscall_ctx *ctx);

#endif
