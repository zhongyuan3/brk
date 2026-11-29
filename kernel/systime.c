#include <arch/pgtable.h>
#include <brk/clocksource.h>
#include <brk/ktime.h>
#include <brk/permission.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <brk/timeconst.h>
#include <brk/timekeeper.h>
#include <brk/types.h>
#include <brk/uaccess.h>
#include <uapi/asm-generic/resource.h>
#include <uapi/errno.h>
#include <uapi/linux/time_types.h>
#include <uapi/linux/times.h>
#include <uapi/resource.h>
#include <uapi/time.h>

static int clock_now(int clockid, ktime_t *now)
{
	struct process *process = current_process();

	switch (clockid) {
	case CLOCK_REALTIME:
		*now = ktime_realtime();
		return 0;
	case CLOCK_MONOTONIC:
		*now = (ktime_t)ktime_get_mono_ns();
		return 0;
	case CLOCK_BOOTTIME:
		*now = (ktime_t)ktime_boottime_ns();
		return 0;
	case CLOCK_PROCESS_CPUTIME_ID:
		*now = (ktime_t)(process_get_user_time(process) +
				 process_get_system_time(process) +
				 thread_live_system_ns(current_thread()));
		return 0;
	case CLOCK_THREAD_CPUTIME_ID:
		*now = (ktime_t)thread_cpu_time_ns(current_thread());
		return 0;
	default:
		return -EINVAL;
	}
}

long sys_get_clk(const struct syscall_ctx *ctx)
{
	int clockid = syscall_arg_int(ctx, 0);
	struct __brk_timespec *ut = syscall_arg_ptr(ctx, 1);
	struct __brk_timespec ts;
	ktime_t now;
	int ret;

	if (!ut)
		return -EFAULT;

	ret = clock_now(clockid, &now);
	if (ret)
		return ret;

	ktime_to_timespec(now, &ts);
	if (copy_to_user(ut, &ts, sizeof(ts)))
		return -EFAULT;
	return 0;
}

long sys_set_clk(const struct syscall_ctx *ctx)
{
	int clockid = syscall_arg_int(ctx, 0);
	const struct __brk_timespec *ut = syscall_arg_ptr(ctx, 1);
	struct __brk_timespec ts;

	if (clockid != CLOCK_REALTIME)
		return -EINVAL;
	if (!capable(CAP_SYS_TIME))
		return -EPERM;
	if (!ut)
		return -EFAULT;
	if (copy_from_user(&ts, ut, sizeof(ts)))
		return -EFAULT;
	if (ts.tv_sec < 0 || ts.tv_nsec < 0 ||
	    ts.tv_nsec >= (__brk_long_t)NS_PER_SEC)
		return -EINVAL;

	ktime_t t = ktime_from_timespec(&ts);
	return (u64)(long)ktime_set_realtime(t);
}

long sys_sleep_clk(const struct syscall_ctx *ctx)
{
	int clockid = syscall_arg_int(ctx, 0);
	int flags = syscall_arg_int(ctx, 1);
	const struct __brk_timespec *ureq = syscall_arg_ptr(ctx, 2);
	struct __brk_timespec *urem = syscall_arg_ptr(ctx, 3);
	struct __brk_timespec req;
	ktime_t now, target, duration, rem = 0;
	int ret;

	if (flags & ~TIMER_ABSTIME)
		return -EINVAL;
	if (clockid != CLOCK_REALTIME && clockid != CLOCK_MONOTONIC &&
	    clockid != CLOCK_BOOTTIME)
		return -EINVAL;
	if (!ureq)
		return -EFAULT;
	if (copy_from_user(&req, ureq, sizeof(req)))
		return -EFAULT;
	if (req.tv_sec < 0 || req.tv_nsec < 0 ||
	    req.tv_nsec >= (__brk_long_t)NS_PER_SEC)
		return -EINVAL;

	target = ktime_from_timespec(&req);
	if (flags & TIMER_ABSTIME) {
		ret = clock_now(clockid, &now);
		if (ret)
			return ret;
		duration = target - now;
		if (duration <= 0)
			return 0;
	} else {
		duration = target;
	}

	ret = ktime_nanosleep(duration, &rem);
	if (ret == -EINTR && !(flags & TIMER_ABSTIME) && urem) {
		ktime_to_timespec(rem, &req);
		if (copy_to_user(urem, &req, sizeof(req)))
			return -EFAULT;
	}

	return (u64)(long)ret;
}

long sys_clock_getres(const struct syscall_ctx *ctx)
{
	int clockid = syscall_arg_int(ctx, 0);
	struct __brk_timespec *ures = syscall_arg_ptr(ctx, 1);
	struct __brk_timespec ts;
	ktime_t now;
	u64 res_ns;
	int ret;

	ret = clock_now(clockid, &now);
	if (ret)
		return ret;
	if (!ures)
		return 0;

	if (clockid == CLOCK_PROCESS_CPUTIME_ID ||
	    clockid == CLOCK_THREAD_CPUTIME_ID)
		res_ns = TICK_NS;
	else
		res_ns = clocksource_get_resolution_ns();
	if (!res_ns)
		res_ns = 1;

	ts.tv_sec = (__brk_time_t)(res_ns / NS_PER_SEC);
	ts.tv_nsec = (__brk_long_t)(res_ns % NS_PER_SEC);
	if (copy_to_user(ures, &ts, sizeof(ts)))
		return -EFAULT;
	return 0;
}

long sys_nanosleep(const struct syscall_ctx *ctx)
{
	const struct __brk_timespec *ureq = syscall_arg_ptr(ctx, 0);
	struct __brk_timespec *urem = syscall_arg_ptr(ctx, 1);
	struct __brk_timespec req;
	struct __brk_timespec rem_ts;
	ktime_t rem;
	int ret;

	if (!ureq)
		return -EFAULT;
	if (copy_from_user(&req, ureq, sizeof(req)))
		return -EFAULT;
	if (req.tv_sec < 0 || req.tv_nsec < 0 ||
	    req.tv_nsec >= (__brk_long_t)NS_PER_SEC)
		return -EINVAL;

	ret = ktime_nanosleep(ktime_from_timespec(&req), &rem);
	if (ret == -EINTR && urem) {
		ktime_to_timespec(rem, &rem_ts);
		if (copy_to_user(urem, &rem_ts, sizeof(rem_ts)))
			return -EFAULT;
	}
	return ret;
}

long sys_gettimeofday(const struct syscall_ctx *ctx)
{
	struct __brk_timeval *utv = syscall_arg_ptr(ctx, 0);
	struct __brk_timeval *utz = syscall_arg_ptr(ctx, 1);
	struct __brk_timeval tv;
	struct __brk_timeval tz = { 0, 0 };
	ktime_t now;

	if (utv) {
		now = ktime_realtime();
		tv.tv_sec = (__brk_time_t)(now / NS_PER_SEC);
		tv.tv_usec =
			(__brk_suseconds_t)((now % NS_PER_SEC) / NS_PER_US);
		if (copy_to_user(utv, &tv, sizeof(tv)))
			return -EFAULT;
	}
	if (utz && copy_to_user(utz, &tz, sizeof(tz)))
		return -EFAULT;
	return 0;
}

static void ns_to_timeval(u64 ns, struct timeval *tv)
{
	tv->tv_sec = (__kernel_time_t)(ns / NS_PER_SEC);
	tv->tv_usec = (__kernel_suseconds_t)((ns % NS_PER_SEC) / NS_PER_US);
}

long sys_times(const struct syscall_ctx *ctx)
{
	struct tms *ubuf = syscall_arg_ptr(ctx, 0);
	struct process_tms t;
	struct tms user;
	u64 ticks_per_sec = NS_PER_SEC / USER_HZ;

	process_get_times(current_process(), &t);

	if (ubuf) {
		user.tms_utime =
			(__kernel_clock_t)(t.tms_utime / ticks_per_sec);
		user.tms_stime =
			(__kernel_clock_t)(t.tms_stime / ticks_per_sec);
		user.tms_cutime =
			(__kernel_clock_t)(t.tms_cutime / ticks_per_sec);
		user.tms_cstime =
			(__kernel_clock_t)(t.tms_cstime / ticks_per_sec);
		if (copy_to_user(ubuf, &user, sizeof(user)))
			return -EFAULT;
	}

	return (long)(ktime_boottime_ns() / ticks_per_sec);
}

long sys_getrusage(const struct syscall_ctx *ctx)
{
	int who = syscall_arg_int(ctx, 0);
	struct rusage *ubuf = syscall_arg_ptr(ctx, 1);
	struct process_tms t;
	struct rusage ru;
	u64 utime = 0, stime = 0;

	if (!ubuf)
		return -EFAULT;

	memset(&ru, 0, sizeof(ru));
	switch (who) {
	case RUSAGE_SELF:
		process_get_times(current_process(), &t);
		utime = t.tms_utime;
		stime = t.tms_stime;
		break;
	case RUSAGE_CHILDREN:
		process_get_times(current_process(), &t);
		utime = t.tms_cutime;
		stime = t.tms_cstime;
		break;
	case RUSAGE_THREAD: {
		struct thread *thread = current_thread();

		utime = thread->utime_ns;
		stime = thread->stime_ns + thread_live_system_ns(thread);
		break;
	}
	default:
		return -EINVAL;
	}

	ns_to_timeval(utime, &ru.ru_utime);
	ns_to_timeval(stime, &ru.ru_stime);
	if (copy_to_user(ubuf, &ru, sizeof(ru)))
		return -EFAULT;
	return 0;
}

long sys_get_times(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	struct __brk_times *ubuf = syscall_arg_ptr(ctx, 0);
	struct __brk_times times = {
		.user_ns = process_get_user_time(process),
		.system_ns = process_get_system_time(process) +
			     thread_live_system_ns(current_thread()),
		.child_user_ns = process_get_child_user_time(process),
		.child_system_ns = process_get_child_system_time(process),
	};

	if (!ubuf)
		return -EFAULT;
	if (copy_to_user(ubuf, &times, sizeof(times)))
		return -EFAULT;
	return 0;
}
