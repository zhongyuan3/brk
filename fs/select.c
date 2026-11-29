#include <brk/error.h>
#include <brk/fdtable.h>
#include <brk/fs.h>
#include <brk/kmalloc.h>
#include <brk/ktime.h>
#include <brk/signal.h>
#include <brk/string.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <brk/timeconst.h>
#include <brk/types.h>
#include <brk/uaccess.h>
#include <uapi/errno.h>
#include <uapi/limits.h>
#include <uapi/poll.h>
#include <uapi/signal.h>
#include <uapi/time.h>

#define POLL_SLEEP_NS 10000000ULL

static int do_poll(struct __brk_pollfd *fds, unsigned int nfds, int timeout_ms)
{
	bool infinite = timeout_ms < 0;
	u64 deadline = 0;

	if (!infinite)
		deadline = ktime_boottime_ns() + (u64)timeout_ms * 1000000ULL;

	for (;;) {
		unsigned int ready = 0;

		for (unsigned int i = 0; i < nfds; i++) {
			struct file *file;
			unsigned int rev;

			fds[i].revents = 0;
			if (fds[i].fd < 0)
				continue;

			file = fdtable_get_file(&current_process()->fdtable,
						fds[i].fd);
			if (IS_ERR(file)) {
				fds[i].revents = POLLNVAL;
				ready++;
				continue;
			}

			rev = file_poll(file, (unsigned int)fds[i].events);
			file_put(file);

			fds[i].revents =
				(short)(rev & ((unsigned int)fds[i].events |
					       POLLERR | POLLHUP | POLLNVAL));
			if (fds[i].revents)
				ready++;
		}

		if (ready)
			return (int)ready;
		if (!infinite && ktime_boottime_ns() >= deadline)
			return 0;
		if (thread_abort_pending(current_thread()))
			return -EINTR;

		ktime_nanosleep((ktime_t)POLL_SLEEP_NS, NULL);
	}
}

static u64 poll_common(struct __brk_pollfd *ufds, unsigned long nfds,
		       int timeout_ms)
{
	struct __brk_pollfd *fds = NULL;
	size_t bytes = 0;
	int ret;

	if (nfds > OPEN_MAX)
		return -EINVAL;
	if (nfds && !ufds)
		return -EFAULT;

	if (nfds) {
		bytes = (size_t)nfds * sizeof(*fds);
		fds = kmalloc(bytes);
		if (!fds)
			return -ENOMEM;
		if (copy_from_user(fds, ufds, bytes)) {
			kfree(fds);
			return -EFAULT;
		}
	}

	ret = do_poll(fds, (unsigned int)nfds, timeout_ms);

	if (ret >= 0 && nfds && copy_to_user(ufds, fds, bytes))
		ret = -EFAULT;

	kfree(fds);
	return ret;
}

static int timespec_to_ms(const struct __brk_timespec *ts, int *ms)
{
	u64 v;

	if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
	    ts->tv_nsec >= (__brk_long_t)NS_PER_SEC)
		return -EINVAL;

	v = (u64)ts->tv_sec * MS_PER_SEC;
	v += ((u64)ts->tv_nsec + NS_PER_MS - 1) / NS_PER_MS;
	if (v > 0x7fffffffULL)
		v = 0x7fffffffULL;
	*ms = (int)v;
	return 0;
}

static int apply_sigmask(const sigset_t *uset, sigset_t *oldmask)
{
	sigset_t mask;

	if (!uset)
		return 0;
	if (copy_from_user(&mask, uset, sizeof(mask)))
		return -EFAULT;
	if (signal_do_sigprocmask(current_thread(), SIG_SETMASK, &mask,
				  oldmask))
		return -EINVAL;
	return 1;
}

long sys_poll(const struct syscall_ctx *ctx)
{
	struct __brk_pollfd *ufds = syscall_arg_ptr(ctx, 0);
	unsigned long nfds = (unsigned long)syscall_arg_raw(ctx, 1);
	const struct __brk_timespec *utimeout = syscall_arg_ptr(ctx, 2);
	const sigset_t *usigmask = syscall_arg_ptr(ctx, 3);
	size_t sigsetsize = syscall_arg_size(ctx, 4);
	struct __brk_timespec ts;
	sigset_t oldmask;
	int timeout_ms = -1;
	int applied;
	int ret;

	if (sigsetsize != sizeof(sigset_t))
		return -EINVAL;
	if (utimeout) {
		if (copy_from_user(&ts, utimeout, sizeof(ts)))
			return -EFAULT;
		ret = timespec_to_ms(&ts, &timeout_ms);
		if (ret)
			return ret;
	}

	applied = apply_sigmask(usigmask, &oldmask);
	if (applied < 0)
		return applied;

	ret = (int)poll_common(ufds, nfds, timeout_ms);

	if (applied > 0)
		signal_do_sigprocmask(current_thread(), SIG_SETMASK, &oldmask,
				      NULL);
	return ret;
}

#define FD_SET_WORDS 16 /* 1024 bits, the Linux userspace fd_set size */

long sys_pselect6(const struct syscall_ctx *ctx)
{
	unsigned long nfds = (unsigned long)syscall_arg_raw(ctx, 0);
	unsigned long *ur = syscall_arg_ptr(ctx, 1);
	unsigned long *uw = syscall_arg_ptr(ctx, 2);
	unsigned long *ue = syscall_arg_ptr(ctx, 3);
	const struct __brk_timespec *utimeout = syscall_arg_ptr(ctx, 4);
	const void *usigmask = syscall_arg_ptr(ctx, 5);
	struct {
		const sigset_t *ss;
		size_t ss_len;
	} sm;
	unsigned long rbits[FD_SET_WORDS] = { 0 };
	unsigned long wbits[FD_SET_WORDS] = { 0 };
	unsigned long ebits[FD_SET_WORDS] = { 0 };
	unsigned long rout[FD_SET_WORDS] = { 0 };
	unsigned long wout[FD_SET_WORDS] = { 0 };
	unsigned long eout[FD_SET_WORDS] = { 0 };
	struct __brk_pollfd *fds = NULL;
	struct __brk_timespec ts;
	sigset_t oldmask;
	size_t bytes;
	int timeout_ms = -1;
	int applied = 0;
	int ret;

	if (nfds > FD_SET_WORDS * 64)
		return -EINVAL;
	bytes = ((nfds + 63) / 64) * sizeof(unsigned long);
	if (bytes) {
		if (ur && copy_from_user(rbits, ur, bytes))
			goto efault;
		if (uw && copy_from_user(wbits, uw, bytes))
			goto efault;
		if (ue && copy_from_user(ebits, ue, bytes))
			goto efault;
	}

	if (utimeout) {
		if (copy_from_user(&ts, utimeout, sizeof(ts)))
			goto efault;
		ret = timespec_to_ms(&ts, &timeout_ms);
		if (ret)
			return ret;
	}

	if (usigmask) {
		if (copy_from_user(&sm, usigmask, sizeof(sm)))
			goto efault;
		if (sm.ss_len != sizeof(sigset_t))
			return -EINVAL;
		applied = apply_sigmask(sm.ss, &oldmask);
		if (applied < 0)
			return applied;
	}

	if (nfds) {
		fds = kcalloc(nfds, sizeof(*fds));
		if (!fds) {
			ret = -ENOMEM;
			goto out_restore;
		}
		for (unsigned long i = 0; i < nfds; i++) {
			unsigned long bit = 1UL << (i % 64);
			unsigned long word = i / 64;
			short events = 0;

			if (rbits[word] & bit)
				events |= POLLIN;
			if (wbits[word] & bit)
				events |= POLLOUT;
			if (ebits[word] & bit)
				events |= POLLPRI;
			fds[i].fd = events ? (int)i : -1;
			fds[i].events = events;
		}
	}

	ret = do_poll(fds, (unsigned int)nfds, timeout_ms);
	if (ret < 0)
		goto out_restore;

	for (unsigned long i = 0; i < nfds; i++) {
		unsigned long bit = 1UL << (i % 64);
		unsigned long word = i / 64;
		short rev = fds[i].revents;

		if (rev & (POLLIN | POLLHUP | POLLERR))
			rout[word] |= bit;
		if (rev & (POLLOUT | POLLHUP | POLLERR))
			wout[word] |= bit;
		if (rev & POLLPRI)
			eout[word] |= bit;
	}

	if (bytes) {
		if (ur && copy_to_user(ur, rout, bytes))
			goto efault;
		if (uw && copy_to_user(uw, wout, bytes))
			goto efault;
		if (ue && copy_to_user(ue, eout, bytes))
			goto efault;
	}
	goto out_restore;

efault:
	ret = -EFAULT;
out_restore:
	if (applied > 0)
		signal_do_sigprocmask(current_thread(), SIG_SETMASK, &oldmask,
				      NULL);
	kfree(fds);
	return ret;
}
