#include <brk/cpu.h>
#include <brk/kernel.h>
#include <brk/ktime.h>
#include <brk/process.h>
#include <brk/rand.h>
#include <brk/spinlock.h>
#include <brk/string.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <brk/timeconst.h>
#include <brk/types.h>
#include <brk/uaccess.h>
#include <uapi/asm-generic/resource.h>
#include <uapi/errno.h>
#include <uapi/linux/random.h>
#include <uapi/linux/sysinfo.h>
#include <uapi/linux/utsname.h>

long sys_uname(const struct syscall_ctx *ctx)
{
	struct new_utsname *ubuf = syscall_arg_ptr(ctx, 0);
	struct new_utsname u;

	if (!ubuf)
		return -EFAULT;

	memset(&u, 0, sizeof(u));
	strlcpy(u.sysname, "Linux", sizeof(u.sysname));
	strlcpy(u.nodename, "brk", sizeof(u.nodename));
	strlcpy(u.release, BRK_VERSION, sizeof(u.release));
	strlcpy(u.version, "BRK", sizeof(u.version));
	strlcpy(u.machine, uname_machine(), sizeof(u.machine));
	strlcpy(u.domainname, "(none)", sizeof(u.domainname));

	if (copy_to_user(ubuf, &u, sizeof(u)))
		return -EFAULT;
	return 0;
}

long sys_sysinfo(const struct syscall_ctx *ctx)
{
	struct sysinfo *ubuf = syscall_arg_ptr(ctx, 0);
	struct sysinfo si = { 0 };
	int procs;

	if (!ubuf)
		return -EFAULT;

	si.uptime = (__kernel_long_t)(ktime_boottime_ns() / NS_PER_SEC);
	procs = process_count();
	si.procs = (__u16)(procs > 0xffff ? 0xffff : procs);
	si.mem_unit = 1;

	/*
	 * Memory accounting is not exported by the page allocator yet.
	 * Zero totals are preferable to inventing numbers; libc and tools
	 * treat them as "unknown".
	 */
	if (copy_to_user(ubuf, &si, sizeof(si)))
		return -EFAULT;
	return 0;
}

static long do_prlimit(int pid, int resource, const struct rlimit *new,
		       struct rlimit *old)
{
	struct process *process = current_process();
	irqstate_t flags;
	long ret = 0;

	if (pid != 0 && pid != process->pid) {
		if (!process_pid_exists(pid))
			return -ESRCH;
		return -EPERM;
	}
	if (resource < 0 || resource >= RLIM_NLIMITS)
		return -EINVAL;
	if (new && new->rlim_cur > new->rlim_max)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->lock);
	if (old)
		*old = process->rlim[resource];
	if (new)
		process->rlim[resource] = *new;
	spin_unlock_irqrestore(&process->lock, flags);
	return ret;
}

long sys_prlimit64(const struct syscall_ctx *ctx)
{
	int pid = syscall_arg_int(ctx, 0);
	int resource = syscall_arg_int(ctx, 1);
	const struct rlimit64 *unew = syscall_arg_ptr(ctx, 2);
	struct rlimit64 *uold = syscall_arg_ptr(ctx, 3);
	struct rlimit64 new64, old64;
	struct rlimit new_rl, old_rl;
	long ret;

	if (unew) {
		if (copy_from_user(&new64, unew, sizeof(new64)))
			return -EFAULT;
		new_rl.rlim_cur = (__kernel_ulong_t)new64.rlim_cur;
		new_rl.rlim_max = (__kernel_ulong_t)new64.rlim_max;
	}

	ret = do_prlimit(pid, resource, unew ? &new_rl : NULL,
			 uold ? &old_rl : NULL);
	if (ret)
		return ret;

	if (uold) {
		old64.rlim_cur = (__u64)old_rl.rlim_cur;
		old64.rlim_max = (__u64)old_rl.rlim_max;
		if (copy_to_user(uold, &old64, sizeof(old64)))
			return -EFAULT;
	}
	return 0;
}

long sys_getrlimit(const struct syscall_ctx *ctx)
{
	int resource = syscall_arg_int(ctx, 0);
	struct rlimit *uold = syscall_arg_ptr(ctx, 1);
	struct rlimit old;
	long ret;

	if (!uold)
		return -EFAULT;
	ret = do_prlimit(0, resource, NULL, &old);
	if (ret)
		return ret;
	if (copy_to_user(uold, &old, sizeof(old)))
		return -EFAULT;
	return 0;
}

long sys_setrlimit(const struct syscall_ctx *ctx)
{
	int resource = syscall_arg_int(ctx, 0);
	const struct rlimit *unew = syscall_arg_ptr(ctx, 1);
	struct rlimit new_rl;

	if (!unew)
		return -EFAULT;
	if (copy_from_user(&new_rl, unew, sizeof(new_rl)))
		return -EFAULT;
	return do_prlimit(0, resource, &new_rl, NULL);
}

long sys_getrandom(const struct syscall_ctx *ctx)
{
	void *ubuf = syscall_arg_ptr(ctx, 0);
	size_t len = syscall_arg_size(ctx, 1);
	unsigned int flags = (unsigned int)syscall_arg_raw(ctx, 2);
	size_t done = 0;

	if (flags & ~(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE))
		return -EINVAL;

	while (done < len) {
		u32 word = rand_u32();
		size_t n = len - done < sizeof(word) ? len - done :
						       sizeof(word);

		if (copy_to_user((u8 *)ubuf + done, &word, n))
			return -EFAULT;
		done += n;
	}
	return (long)len;
}
