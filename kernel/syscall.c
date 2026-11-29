#include <arch/syscall.h>
#include <brk/assert.h>
#include <brk/bits.h>
#include <brk/cpu.h>
#include <brk/panic.h>
#include <brk/printk.h>
#include <brk/signal.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <stdint.h>
#include <uapi/errno.h>

#define SYSCALL_RESTARTABLE BIT(0)

struct syscall_desc {
	const char *name;
	u8 nargs;
	u8 user_ptr_mask;
	u8 flags;
	long (*fn)(const struct syscall_ctx *ctx);
};
#define SYSCALL_DESC(sname, argcnt, ptrmask, sflags, hfn) \
	{ .name = (sname),                                \
	  .nargs = (argcnt),                              \
	  .user_ptr_mask = (ptrmask),                     \
	  .flags = (sflags),                              \
	  .fn = (hfn) }

/*
 * Linux syscall table.  Entries without a handler return -ENOSYS.  Numbers
 * are ABI and come from <uapi/asm/unistd.h>; never renumber or reuse a slot.
 *
 * Handlers still carrying their old BRK names are wired here only while
 * their argument order and returned structures already match Linux.  Any
 * handler that needs a UAPI layout change stays unconnected until its phase
 * lands; callers get -ENOSYS rather than a subtly wrong ABI.
 */
static const struct syscall_desc systable[__NR_syscalls] = {
	[__NR_read] = SYSCALL_DESC("read", 3, 0, SYSCALL_RESTARTABLE, sys_read),
	[__NR_write] =
		SYSCALL_DESC("write", 3, 0, SYSCALL_RESTARTABLE, sys_write),
	[__NR_readv] =
		SYSCALL_DESC("readv", 3, 0, SYSCALL_RESTARTABLE, sys_read_iov),
	[__NR_writev] = SYSCALL_DESC("writev", 3, 0, SYSCALL_RESTARTABLE,
				     sys_write_iov),
	[__NR_close] = SYSCALL_DESC("close", 1, 0, 0, sys_close),
	[__NR_lseek] = SYSCALL_DESC("lseek", 3, 0, 0, sys_seek),
	[__NR_dup] = SYSCALL_DESC("dup", 1, 0, 0, sys_dup),
	[__NR_dup3] = SYSCALL_DESC("dup3", 3, 0, 0, sys_dup_fd),
	[__NR_pipe2] = SYSCALL_DESC("pipe2", 2, 0, 0, sys_pipe),
	[__NR_truncate] = SYSCALL_DESC("truncate", 2, 0, 0, sys_trunc),
	[__NR_ftruncate] = SYSCALL_DESC("ftruncate", 2, 0, 0, sys_trunc_fd),
	[__NR_fallocate] = SYSCALL_DESC("fallocate", 4, 0, 0, sys_prealloc),
	[__NR_openat] = SYSCALL_DESC("openat", 4, 0, 0, sys_open),
	[__NR_mkdirat] = SYSCALL_DESC("mkdirat", 3, 0, 0, sys_mkdir),
	[__NR_mknodat] = SYSCALL_DESC("mknodat", 4, 0, 0, sys_mknod),
	[__NR_unlinkat] = SYSCALL_DESC("unlinkat", 3, 0, 0, sys_unlink),
	[__NR_linkat] = SYSCALL_DESC("linkat", 5, 0, 0, sys_link),
	[__NR_symlinkat] = SYSCALL_DESC("symlinkat", 3, 0, 0, sys_symlink),
	[__NR_readlinkat] = SYSCALL_DESC("readlinkat", 4, 0, 0, sys_readlink),
	[__NR_chdir] = SYSCALL_DESC("chdir", 1, 0, 0, sys_chdir),
	[__NR_fchdir] = SYSCALL_DESC("fchdir", 1, 0, 0, sys_chdir_fd),
	[__NR_getcwd] = SYSCALL_DESC("getcwd", 2, 0, 0, sys_get_cwd),
	[__NR_umask] = SYSCALL_DESC("umask", 1, 0, 0, sys_set_umask),
	[__NR_sync] = SYSCALL_DESC("sync", 0, 0, 0, sys_sync),
	[__NR_fsync] = SYSCALL_DESC("fsync", 1, 0, 0, sys_sync_fd),
	[__NR_fdatasync] = SYSCALL_DESC("fdatasync", 1, 0, 0, sys_sync_data_fd),

	[__NR_mmap] = SYSCALL_DESC("mmap", 6, 0, 0, sys_mmap),
	[__NR_mprotect] = SYSCALL_DESC("mprotect", 3, 0, 0, sys_mprotect),
	[__NR_munmap] = SYSCALL_DESC("munmap", 2, 0, 0, sys_munmap),
	[__NR_msync] = SYSCALL_DESC("msync", 3, 0, 0, sys_msync),

	[__NR_execve] = SYSCALL_DESC("execve", 3, 0, 0, sys_exec),
	[__NR_exit] = SYSCALL_DESC("exit", 1, 0, 0, sys_exit),
	[__NR_exit_group] = SYSCALL_DESC("exit_group", 1, 0, 0, sys_exit_all),

	[__NR_futex] =
		SYSCALL_DESC("futex", 6, 0, SYSCALL_RESTARTABLE, sys_futex),
	[__NR_sched_yield] = SYSCALL_DESC("sched_yield", 0, 0, 0, sys_yield),

	[__NR_clock_gettime] =
		SYSCALL_DESC("clock_gettime", 2, 0, 0, sys_get_clk),
	[__NR_clock_settime] =
		SYSCALL_DESC("clock_settime", 2, 0, 0, sys_set_clk),
	[__NR_clock_nanosleep] = SYSCALL_DESC(
		"clock_nanosleep", 4, 0, SYSCALL_RESTARTABLE, sys_sleep_clk),

	[__NR_socket] = SYSCALL_DESC("socket", 3, 0, 0, sys_create_sock),
	[__NR_bind] = SYSCALL_DESC("bind", 3, 0, 0, sys_bind),
	[__NR_connect] =
		SYSCALL_DESC("connect", 3, 0, SYSCALL_RESTARTABLE, sys_connect),
	[__NR_listen] = SYSCALL_DESC("listen", 2, 0, 0, sys_listen),
	[__NR_accept4] =
		SYSCALL_DESC("accept4", 4, 0, SYSCALL_RESTARTABLE, sys_accept),
	[__NR_sendto] = SYSCALL_DESC("sendto", 6, 0, SYSCALL_RESTARTABLE,
				     sys_send_sock),
	[__NR_recvfrom] = SYSCALL_DESC("recvfrom", 6, 0, SYSCALL_RESTARTABLE,
				       sys_recv_sock),
	[__NR_shutdown] = SYSCALL_DESC("shutdown", 2, 0, 0, sys_shutdown),
	[__NR_getsockname] =
		SYSCALL_DESC("getsockname", 3, 0, 0, sys_get_sockaddr),
	[__NR_getpeername] =
		SYSCALL_DESC("getpeername", 3, 0, 0, sys_get_peeraddr),
	[__NR_setsockopt] =
		SYSCALL_DESC("setsockopt", 5, 0, 0, sys_set_sockopt),
	[__NR_getsockopt] =
		SYSCALL_DESC("getsockopt", 5, 0, 0, sys_get_sockopt),

	[__NR_ioctl] = SYSCALL_DESC("ioctl", 3, 0, 0, sys_ioctl),

	[__NR_mq_open] = SYSCALL_DESC("mq_open", 4, 0, 0, sys_open_mq),
	[__NR_mq_unlink] = SYSCALL_DESC("mq_unlink", 1, 0, 0, sys_unlink_mq),
	[__NR_mq_timedsend] = SYSCALL_DESC("mq_timedsend", 5, 0,
					   SYSCALL_RESTARTABLE, sys_send_mq),
	[__NR_mq_timedreceive] = SYSCALL_DESC("mq_timedreceive", 5, 0,
					      SYSCALL_RESTARTABLE, sys_recv_mq),
	[__NR_mq_getsetattr] =
		SYSCALL_DESC("mq_getsetattr", 3, 0, 0, sys_set_mqattr),
};

static_assert(__NR_syscalls == 473, "Linux syscall table size changed");

void syscall(void)
{
	struct thread *thread = current_thread();
	struct trap_frame *regs = thread->frame;
	struct syscall_ctx ctx = {
		.regs = regs,
	};
	const struct syscall_desc *desc;
	long ret;

	ctx.nr = arch_syscall_nr(regs);
	for (unsigned int i = 0; i < SYSCALL_MAX_ARGS; i++)
		ctx.args[i] = arch_syscall_arg(regs, i);

	if (ctx.nr >= __NR_syscalls || !(desc = &systable[ctx.nr])->fn) {
		ret = -ENOSYS;
		goto out;
	}

	ret = desc->fn(&ctx);
	if (ret != -ERESTART)
		goto out;

	/*
	 * ERESTART is internal.  A pending signal must interrupt the
	 * syscall and run its handler; otherwise rewind the user PC so
	 * the ecall is executed again after returning to user mode.
	 */
	if (!(desc->flags & SYSCALL_RESTARTABLE) || signal_pending(thread) ||
	    process_group_exiting(thread->process)) {
		ret = -EINTR;
	} else {
		arch_syscall_restart(regs);
		/* Re-execution needs argument 0, not a success value. */
		ret = (long)ctx.args[0];
	}

out:
	arch_syscall_set_ret(regs, ret);
}

u64 syscall_arg_raw(const struct syscall_ctx *ctx, unsigned int argno)
{
	if (argno >= SYSCALL_MAX_ARGS)
		panic("%s(): illegal argument number: %u\n", __func__, argno);
	return ctx->args[argno];
}

void *syscall_arg_ptr(const struct syscall_ctx *ctx, unsigned int argno)
{
	return (void *)(uintptr_t)syscall_arg_raw(ctx, argno);
}

int syscall_arg_int(const struct syscall_ctx *ctx, unsigned int argno)
{
	return (int)syscall_arg_raw(ctx, argno);
}

long syscall_arg_long(const struct syscall_ctx *ctx, unsigned int argno)
{
	return (long)syscall_arg_raw(ctx, argno);
}

size_t syscall_arg_size(const struct syscall_ctx *ctx, unsigned int argno)
{
	return (size_t)syscall_arg_raw(ctx, argno);
}

user_addr_t syscall_arg_user(const struct syscall_ctx *ctx, unsigned int argno)
{
	return (user_addr_t)syscall_arg_raw(ctx, argno);
}
