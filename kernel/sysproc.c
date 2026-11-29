#include <arch/pgtable.h>
#include <brk/error.h>
#include <brk/kmalloc.h>
#include <brk/permission.h>
#include <brk/pgalloc.h>
#include <brk/printk.h>
#include <brk/process.h>
#include <brk/signal.h>
#include <brk/spinlock.h>
#include <brk/string.h>
#include <brk/syscall.h>
#include <brk/thread.h>
#include <brk/uaccess.h>
#include <brk/vmalloc.h>
#include <uapi/asm-generic/siginfo.h>
#include <uapi/errno.h>
#include <uapi/linux/prctl.h>
#include <uapi/linux/sched.h>
#include <uapi/linux/wait.h>
#include <uapi/proc.h>
#include <uapi/resource.h>
#include <uapi/time.h>

long sys_wait(const struct syscall_ctx *ctx)
{
	int idtype = syscall_arg_int(ctx, 0);
	pid_t id = syscall_arg_int(ctx, 1);
	siginfo_t *infop = syscall_arg_ptr(ctx, 2);
	int options = syscall_arg_int(ctx, 3);
	struct rusage *urus = syscall_arg_ptr(ctx, 4);
	kuid_t uid = 0;
	int status = 0;
	struct rusage ru;
	pid_t pid;
	int ret;

	if (options & ~(WNOHANG | WNOWAIT | WEXITED | WSTOPPED | WCONTINUED))
		return -EINVAL;

	/* Job control is not implemented yet. */
	if (options & (WSTOPPED | WCONTINUED))
		return -EINVAL;

	switch (idtype) {
	case P_ALL:
		pid = -1;
		break;
	case P_PID:
		if (id <= 0)
			return -EINVAL;
		pid = id;
		break;
	case P_PGID:
	default:
		return -EINVAL;
	}

	ret = process_wait(pid, &status, options, urus ? &ru : NULL, &uid);
	if (ret < 0)
		return ret;

	if (ret > 0 && urus && copy_to_user(urus, &ru, sizeof(ru)))
		return -EFAULT;

	if (infop) {
		siginfo_t si = { 0 };

		if (ret == 0) {
			si.si_signo = 0;
		} else {
			si.si_signo = SIGCHLD;
			si.si_pid = ret;
			si.si_uid = uid;
			if ((status & 0x7f) == 0) {
				si.si_code = CLD_EXITED;
				si.si_status = (status >> 8) & 0xff;
			} else {
				si.si_code = CLD_KILLED;
				si.si_status = status & 0x7f;
			}
		}
		if (copy_to_user(infop, &si, sizeof(si)))
			return -EFAULT;
	}

	return 0;
}

long sys_wait4(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);
	int *ustatus = syscall_arg_ptr(ctx, 1);
	int options = syscall_arg_int(ctx, 2);
	struct rusage *urus = syscall_arg_ptr(ctx, 3);
	int status = 0;
	struct rusage ru;
	pid_t ret;

	if (pid < -1 || pid == 0)
		return -EINVAL;
	if (options & ~(WNOHANG | WUNTRACED | WCONTINUED | __WALL | __WCLONE |
			__WNOTHREAD))
		return -EINVAL;

	ret = process_wait(pid, &status, options, urus ? &ru : NULL, NULL);
	if (ret < 0)
		return ret;
	if (ret == 0)
		return 0;

	if (ustatus && copy_to_user(ustatus, &status, sizeof(status)))
		return -EFAULT;
	if (urus && copy_to_user(urus, &ru, sizeof(ru)))
		return -EFAULT;
	return ret;
}

long sys_fork(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return process_fork();
}

#define CLONE_SUPPORTED_FLAGS                                                \
	(CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_VFORK |   \
	 CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS | CLONE_PARENT_SETTID | \
	 CLONE_CHILD_CLEARTID | CLONE_DETACHED | CLONE_CHILD_SETTID)

long sys_clone(const struct syscall_ctx *ctx)
{
	unsigned long flags = (unsigned long)syscall_arg_raw(ctx, 0);
	user_addr_t newsp = syscall_arg_user(ctx, 1);
	int *ptid = syscall_arg_ptr(ctx, 2);
	user_addr_t tls = syscall_arg_user(ctx, 3);
	int *ctid = syscall_arg_ptr(ctx, 4);
	unsigned long clone_flags = flags & ~0xffUL;
	int exit_signal = (int)(flags & 0xff);

	if (clone_flags & ~CLONE_SUPPORTED_FLAGS)
		return -EINVAL;
	if (ptid && !user_range_ok((user_addr_t)(uintptr_t)ptid, sizeof(*ptid)))
		return -EFAULT;
	if (ctid && !user_range_ok((user_addr_t)(uintptr_t)ctid, sizeof(*ctid)))
		return -EFAULT;

	if (clone_flags & CLONE_THREAD) {
		struct thread *thread;
		int tid;

		if (!(clone_flags & CLONE_VM) || !(clone_flags & CLONE_SIGHAND))
			return -EINVAL;
		if (exit_signal)
			return -EINVAL;
		if (!newsp)
			return -EINVAL;

		thread = thread_create_clone(
			current_process(), newsp, tls,
			(clone_flags & CLONE_SETTLS) != 0,
			(clone_flags & CLONE_CHILD_CLEARTID) ? ctid : NULL);
		if (IS_ERR(thread))
			return PTR_ERR(thread);

		tid = thread->tid;
		if ((clone_flags & CLONE_PARENT_SETTID) && ptid &&
		    copy_to_user(ptid, &tid, sizeof(tid)))
			return -EFAULT;
		if ((clone_flags & CLONE_CHILD_SETTID) && ctid &&
		    copy_to_user(ctid, &tid, sizeof(tid)))
			return -EFAULT;
		return tid;
	}

	pid_t pid = process_clone_user(clone_flags, newsp, ptid, tls, ctid);

	if (pid < 0)
		return pid;
	if ((clone_flags & CLONE_PARENT_SETTID) && ptid &&
	    copy_to_user(ptid, &pid, sizeof(pid)))
		return -EFAULT;
	return pid;
}

long sys_exit(const struct syscall_ctx *ctx)
{
	int status = syscall_arg_raw(ctx, 0);

	thread_exit_normal(status);
	return 0;
}

long sys_exit_all(const struct syscall_ctx *ctx)
{
	int status = syscall_arg_raw(ctx, 0);

	process_exit_group((status & 0xff) << 8);
	return 0;
}

long sys_create_thr(const struct syscall_ctx *ctx)
{
	struct __brk_thread_create_args args;
	struct thread *thread;
	void *uargs = syscall_arg_ptr(ctx, 0);

	if (!uargs ||
	    !user_range_ok((user_addr_t)(uintptr_t)uargs, sizeof(args)))
		return -EFAULT;
	if (copy_from_user(&args, uargs, sizeof(args)))
		return -EFAULT;

	if (args.flags)
		return -EINVAL;
	if (!args.stack || (args.stack & 0xF) || args.stack < 16 ||
	    args.stack > USER_SPACE_SIZE_MAX)
		return -EINVAL;
	if (!args.entry || (args.entry & 1) || !user_range_ok(args.entry, 4))
		return -EINVAL;
	if (args.tls > USER_SPACE_SIZE_MAX)
		return -EINVAL;
	if (args.clear_tid) {
		if ((args.clear_tid & (sizeof(int) - 1)) ||
		    !user_range_ok(args.clear_tid, sizeof(int)))
			return -EINVAL;
	}

	thread = thread_create_user(current_process(), args.stack, args.entry,
				    args.arg, args.tls,
				    (int *)(uintptr_t)args.clear_tid);
	if (IS_ERR(thread))
		return PTR_ERR(thread);
	return (u64)thread->tid;
}

long sys_send_sig(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);
	int sig = syscall_arg_int(ctx, 1);

	return signal_do_kill(pid, sig);
}

long sys_kill(const struct syscall_ctx *ctx)
{
	return sys_send_sig(ctx);
}

static struct thread *find_thread_by_tid(struct process *process, pid_t tid)
{
	struct thread *thread;

	list_for_each_entry(thread, &process->threads, proc_threads) {
		if (thread->tid == tid)
			return thread;
	}
	return NULL;
}

long sys_tkill(const struct syscall_ctx *ctx)
{
	pid_t tid = syscall_arg_int(ctx, 0);
	int sig = syscall_arg_int(ctx, 1);
	struct process *process = current_process();
	struct thread *thread;
	irqstate_t flags;

	if (sig < 0 || sig >= NSIG)
		return -EINVAL;
	flags = spin_lock_irqsave(&process->lock);
	thread = find_thread_by_tid(process, tid);
	spin_unlock_irqrestore(&process->lock, flags);
	if (!thread)
		return -ESRCH;
	if (sig)
		signal_send(thread, sig);
	return 0;
}

long sys_tgkill(const struct syscall_ctx *ctx)
{
	pid_t tgid = syscall_arg_int(ctx, 0);
	pid_t tid = syscall_arg_int(ctx, 1);
	int sig = syscall_arg_int(ctx, 2);
	struct process *process = current_process();
	struct thread *thread;
	irqstate_t flags;

	if (tgid != process->pid)
		return -ESRCH;
	if (sig < 0 || sig >= NSIG)
		return -EINVAL;
	flags = spin_lock_irqsave(&process->lock);
	thread = find_thread_by_tid(process, tid);
	spin_unlock_irqrestore(&process->lock, flags);
	if (!thread)
		return -ESRCH;
	if (sig)
		signal_send(thread, sig);
	return 0;
}

long sys_yield(const struct syscall_ctx *ctx)
{
	(void)ctx;
	thread_yield();
	return 0;
}

long sys_sched_getaffinity(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);
	size_t cpusetsize = syscall_arg_size(ctx, 1);
	unsigned long *umask = syscall_arg_ptr(ctx, 2);
	unsigned long mask[16] = { 0 };
	size_t copy;
	int cpu;

	if (pid != 0 && pid != current_process()->pid)
		return pid > 0 ? -ESRCH : -EINVAL;
	if (!umask || cpusetsize == 0)
		return -EINVAL;

	cpu = current_thread()->cpu;
	if (cpu >= 0 && cpu < (int)(sizeof(mask) * 8))
		mask[cpu / (sizeof(unsigned long) * 8)] |=
			1UL << (cpu % (sizeof(unsigned long) * 8));

	copy = cpusetsize < sizeof(mask) ? cpusetsize : sizeof(mask);
	if (copy_to_user(umask, mask, copy))
		return -EFAULT;
	return 0;
}

long sys_get_proc(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	struct __brk_proc *ubuf = syscall_arg_ptr(ctx, 0);
	struct __brk_proc proc;
	irqstate_t flags;

	flags = spin_lock_irqsave(&process->cred_lock);
	proc.pid = process->pid;
	proc.ppid = process->parent ? process->parent->pid : 0;
	proc.pgid = process->pgid;
	proc.sid = process->sid;
	proc.tid = current_thread()->tid;
	proc.uid = process->cred.uid;
	proc.euid = process->cred.euid;
	proc.suid = process->cred.suid;
	proc.gid = process->cred.gid;
	proc.egid = process->cred.egid;
	proc.sgid = process->cred.sgid;
	proc.ngroups = process->cred.ngroups;
	if (proc.ngroups > 0)
		memcpy(proc.groups, process->cred.groups,
		       sizeof(proc.groups[0]) * (size_t)proc.ngroups);
	spin_unlock_irqrestore(&process->cred_lock, flags);

	if (!ubuf)
		return -EFAULT;
	if (copy_to_user(ubuf, &proc, sizeof(proc)))
		return -EFAULT;
	return 0;
}

static bool cred_capable_locked(const struct cred *cred, int cap)
{
	if (cap < 0 || cap > CAP_LAST_CAP)
		return false;
	return (cred->cap_effective & (1ULL << cap)) != 0;
}

static void update_caps_after_setuid_locked(struct process *process,
					    kuid_t old_euid)
{
	if (old_euid != 0 && process->cred.euid == 0) {
		process->cred.cap_effective = CAP_FULL_SET;
		process->cred.cap_permitted = CAP_FULL_SET;
	} else if (old_euid == 0 && process->cred.euid != 0) {
		process->cred.cap_effective = 0;
		process->cred.cap_permitted = 0;
	}
}

/*
 * Credential slots: one setter per uid/gid slot (real, effective,
 * saved), the primitive ABI behind the POSIX setuid/setreuid/
 * setresuid family that libc composes.  The unprivileged rule is
 * uniform and is exactly what POSIX setresuid already allows: a
 * slot may move to any of the process's three current ids of that
 * kind.  CAP_SETUID/CAP_SETGID lifts all restrictions.  fsuid and
 * fsgid track the effective ids, and the capability sets are
 * refreshed when the effective uid crosses 0.
 */
static int uid_slot_ok(const struct cred *cred, int uid)
{
	return cred_capable_locked(cred, CAP_SETUID) ||
	       (kuid_t)uid == cred->uid || (kuid_t)uid == cred->euid ||
	       (kuid_t)uid == cred->suid;
}

static int gid_slot_ok(const struct cred *cred, int gid)
{
	return cred_capable_locked(cred, CAP_SETGID) ||
	       (kgid_t)gid == cred->gid || (kgid_t)gid == cred->egid ||
	       (kgid_t)gid == cred->sgid;
}

long sys_set_uid_real(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int uid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	int ret = 0;

	if (uid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!uid_slot_ok(&process->cred, uid))
		ret = -EPERM;
	else
		process->cred.uid = (kuid_t)uid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_gid_real(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int gid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	int ret = 0;

	if (gid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!gid_slot_ok(&process->cred, gid))
		ret = -EPERM;
	else
		process->cred.gid = (kgid_t)gid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_uid_eff(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int uid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	kuid_t old_euid;
	int ret = 0;

	if (uid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	old_euid = process->cred.euid;
	if (!uid_slot_ok(&process->cred, uid)) {
		ret = -EPERM;
	} else {
		process->cred.euid = (kuid_t)uid;
		process->cred.fsuid = (kuid_t)uid;
		update_caps_after_setuid_locked(process, old_euid);
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_gid_eff(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int gid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	int ret = 0;

	if (gid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!gid_slot_ok(&process->cred, gid))
		ret = -EPERM;
	else {
		process->cred.egid = (kgid_t)gid;
		process->cred.fsgid = (kgid_t)gid;
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_uid_sav(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int uid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	int ret = 0;

	if (uid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!uid_slot_ok(&process->cred, uid))
		ret = -EPERM;
	else
		process->cred.suid = (kuid_t)uid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_gid_sav(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int gid = syscall_arg_int(ctx, 0);
	irqstate_t flags;
	int ret = 0;

	if (gid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!gid_slot_ok(&process->cred, gid))
		ret = -EPERM;
	else
		process->cred.sgid = (kgid_t)gid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (u64)ret;
}

long sys_set_umask(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	umode_t old;
	irqstate_t flags = spin_lock_irqsave(&process->cred_lock);

	old = process->cred.umask;
	process->cred.umask = syscall_arg_raw(ctx, 0) & 0777;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return old;
}

long sys_set_pgid(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);
	pid_t pgid = syscall_arg_int(ctx, 1);
	struct process *process = current_process();

	if (pid != 0 && pid != process->pid)
		return -ESRCH;
	if (pgid < 0)
		return -EINVAL;
	if (pgid == 0)
		pgid = process->pid;

	/* A session leader cannot change its process group. */
	if (process->sid == process->pid)
		return -EPERM;
	if (pgid != process->pid && !process_pgrp_exists(pgid, process->sid))
		return -EPERM;

	process->pgid = pgid;
	return 0;
}

long sys_set_sid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();

	(void)ctx;

	if (process->pgid == process->pid)
		return -EPERM;

	process->sid = process->pid;
	process->pgid = process->pid;
	return process->sid;
}

long sys_get_pgid(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);

	if (pid == 0)
		return current_process()->pgid;
	return process_get_pgid(pid);
}

long sys_get_sid(const struct syscall_ctx *ctx)
{
	pid_t pid = syscall_arg_int(ctx, 0);

	if (pid == 0)
		return current_process()->sid;
	return process_get_sid(pid);
}

long sys_getpid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return current_process()->pid;
}

long sys_gettid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return current_thread()->tid;
}

long sys_getppid(const struct syscall_ctx *ctx)
{
	struct process *parent;
	pid_t ppid;

	(void)ctx;
	irqstate_t flags = spin_lock_irqsave(&wait_lock);

	parent = current_process()->parent;
	ppid = parent ? parent->pid : 0;
	spin_unlock_irqrestore(&wait_lock, flags);
	return ppid;
}

long sys_getuid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return process_get_uid(current_process());
}

long sys_geteuid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return process_get_euid(current_process());
}

long sys_getgid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return process_get_gid(current_process());
}

long sys_getegid(const struct syscall_ctx *ctx)
{
	(void)ctx;
	return process_get_egid(current_process());
}

long sys_getresuid(const struct syscall_ctx *ctx)
{
	uid_t *ruid = syscall_arg_ptr(ctx, 0);
	uid_t *euid = syscall_arg_ptr(ctx, 1);
	uid_t *suid = syscall_arg_ptr(ctx, 2);
	struct cred *cred = &current_process()->cred;
	uid_t r, e, s;
	irqstate_t flags;

	if (!ruid || !euid || !suid)
		return -EFAULT;
	flags = spin_lock_irqsave(&current_process()->cred_lock);
	r = cred->uid;
	e = cred->euid;
	s = cred->suid;
	spin_unlock_irqrestore(&current_process()->cred_lock, flags);

	if (copy_to_user(ruid, &r, sizeof(r)) ||
	    copy_to_user(euid, &e, sizeof(e)) ||
	    copy_to_user(suid, &s, sizeof(s)))
		return -EFAULT;
	return 0;
}

long sys_getresgid(const struct syscall_ctx *ctx)
{
	gid_t *rgid = syscall_arg_ptr(ctx, 0);
	gid_t *egid = syscall_arg_ptr(ctx, 1);
	gid_t *sgid = syscall_arg_ptr(ctx, 2);
	struct cred *cred = &current_process()->cred;
	gid_t r, e, s;
	irqstate_t flags;

	if (!rgid || !egid || !sgid)
		return -EFAULT;
	flags = spin_lock_irqsave(&current_process()->cred_lock);
	r = cred->gid;
	e = cred->egid;
	s = cred->sgid;
	spin_unlock_irqrestore(&current_process()->cred_lock, flags);

	if (copy_to_user(rgid, &r, sizeof(r)) ||
	    copy_to_user(egid, &e, sizeof(e)) ||
	    copy_to_user(sgid, &s, sizeof(s)))
		return -EFAULT;
	return 0;
}

long sys_getgroups(const struct syscall_ctx *ctx)
{
	int size = syscall_arg_int(ctx, 0);
	gid_t *ulist = syscall_arg_ptr(ctx, 1);
	struct cred *cred = &current_process()->cred;
	gid_t groups[NGROUPS_MAX];
	int ngroups = 0;
	irqstate_t flags;

	flags = spin_lock_irqsave(&current_process()->cred_lock);
	if (size == 0) {
		ngroups = cred->ngroups;
		spin_unlock_irqrestore(&current_process()->cred_lock, flags);
		return ngroups;
	}
	if (size < cred->ngroups) {
		spin_unlock_irqrestore(&current_process()->cred_lock, flags);
		return -EINVAL;
	}
	ngroups = cred->ngroups;
	memcpy(groups, cred->groups, sizeof(groups[0]) * (size_t)ngroups);
	spin_unlock_irqrestore(&current_process()->cred_lock, flags);

	if (!ulist)
		return -EFAULT;
	if (ngroups &&
	    copy_to_user(ulist, groups, sizeof(groups[0]) * (size_t)ngroups))
		return -EFAULT;
	return ngroups;
}

long sys_setgroups(const struct syscall_ctx *ctx)
{
	int size = syscall_arg_int(ctx, 0);
	const gid_t *ulist = syscall_arg_ptr(ctx, 1);
	struct process *process = current_process();
	gid_t groups[NGROUPS_MAX];
	irqstate_t flags;

	if (size < 0 || size > NGROUPS_MAX)
		return -EINVAL;
	if (size && !ulist)
		return -EFAULT;
	if (size &&
	    copy_from_user(groups, ulist, sizeof(groups[0]) * (size_t)size))
		return -EFAULT;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (!cred_capable_locked(&process->cred, CAP_SETGID)) {
		spin_unlock_irqrestore(&process->cred_lock, flags);
		return -EPERM;
	}
	memcpy(process->cred.groups, groups, sizeof(groups[0]) * (size_t)size);
	process->cred.ngroups = size;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return 0;
}

long sys_setuid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int uid = syscall_arg_int(ctx, 0);
	struct cred *cred = &process->cred;
	kuid_t old_euid;
	irqstate_t flags;
	long ret = 0;

	if (uid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	old_euid = cred->euid;
	if (cred_capable_locked(cred, CAP_SETUID)) {
		cred->uid = (kuid_t)uid;
		cred->euid = (kuid_t)uid;
		cred->suid = (kuid_t)uid;
		cred->fsuid = (kuid_t)uid;
		update_caps_after_setuid_locked(process, old_euid);
	} else if ((kuid_t)uid == cred->uid || (kuid_t)uid == cred->suid) {
		cred->euid = (kuid_t)uid;
		cred->fsuid = (kuid_t)uid;
		update_caps_after_setuid_locked(process, old_euid);
	} else if ((kuid_t)uid != cred->euid) {
		ret = -EPERM;
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return ret;
}

long sys_setgid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int gid = syscall_arg_int(ctx, 0);
	struct cred *cred = &process->cred;
	irqstate_t flags;
	long ret = 0;

	if (gid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	if (cred_capable_locked(cred, CAP_SETGID)) {
		cred->gid = (kgid_t)gid;
		cred->egid = (kgid_t)gid;
		cred->sgid = (kgid_t)gid;
		cred->fsgid = (kgid_t)gid;
	} else if ((kgid_t)gid == cred->gid || (kgid_t)gid == cred->sgid) {
		cred->egid = (kgid_t)gid;
		cred->fsgid = (kgid_t)gid;
	} else if ((kgid_t)gid != cred->egid) {
		ret = -EPERM;
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return ret;
}

long sys_setreuid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int ruid = syscall_arg_int(ctx, 0);
	int euid = syscall_arg_int(ctx, 1);
	struct cred *cred = &process->cred;
	kuid_t old_euid;
	irqstate_t flags;
	long ret = 0;

	flags = spin_lock_irqsave(&process->cred_lock);
	if ((ruid >= 0 && !uid_slot_ok(cred, ruid)) ||
	    (euid >= 0 && !uid_slot_ok(cred, euid))) {
		spin_unlock_irqrestore(&process->cred_lock, flags);
		return -EPERM;
	}
	old_euid = cred->euid;
	if (ruid >= 0)
		cred->uid = (kuid_t)ruid;
	if (euid >= 0) {
		cred->euid = (kuid_t)euid;
		cred->suid = (kuid_t)euid;
		cred->fsuid = (kuid_t)euid;
	}
	update_caps_after_setuid_locked(process, old_euid);
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return ret;
}

long sys_setregid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int rgid = syscall_arg_int(ctx, 0);
	int egid = syscall_arg_int(ctx, 1);
	struct cred *cred = &process->cred;
	irqstate_t flags;

	flags = spin_lock_irqsave(&process->cred_lock);
	if ((rgid >= 0 && !gid_slot_ok(cred, rgid)) ||
	    (egid >= 0 && !gid_slot_ok(cred, egid))) {
		spin_unlock_irqrestore(&process->cred_lock, flags);
		return -EPERM;
	}
	if (rgid >= 0)
		cred->gid = (kgid_t)rgid;
	if (egid >= 0) {
		cred->egid = (kgid_t)egid;
		cred->sgid = (kgid_t)egid;
		cred->fsgid = (kgid_t)egid;
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return 0;
}

static long do_setresuid(int ruid, int euid, int suid)
{
	struct process *process = current_process();
	struct cred *cred = &process->cred;
	kuid_t old_euid;
	irqstate_t flags;

	flags = spin_lock_irqsave(&process->cred_lock);
	if ((ruid >= 0 && !uid_slot_ok(cred, ruid)) ||
	    (euid >= 0 && !uid_slot_ok(cred, euid)) ||
	    (suid >= 0 && !uid_slot_ok(cred, suid))) {
		spin_unlock_irqrestore(&process->cred_lock, flags);
		return -EPERM;
	}
	old_euid = cred->euid;
	if (ruid >= 0)
		cred->uid = (kuid_t)ruid;
	if (euid >= 0) {
		cred->euid = (kuid_t)euid;
		cred->fsuid = (kuid_t)euid;
	}
	if (suid >= 0)
		cred->suid = (kuid_t)suid;
	update_caps_after_setuid_locked(process, old_euid);
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return 0;
}

long sys_setresuid(const struct syscall_ctx *ctx)
{
	return do_setresuid(syscall_arg_int(ctx, 0), syscall_arg_int(ctx, 1),
			    syscall_arg_int(ctx, 2));
}

static long do_setresgid(int rgid, int egid, int sgid)
{
	struct process *process = current_process();
	struct cred *cred = &process->cred;
	irqstate_t flags;

	flags = spin_lock_irqsave(&process->cred_lock);
	if ((rgid >= 0 && !gid_slot_ok(cred, rgid)) ||
	    (egid >= 0 && !gid_slot_ok(cred, egid)) ||
	    (sgid >= 0 && !gid_slot_ok(cred, sgid))) {
		spin_unlock_irqrestore(&process->cred_lock, flags);
		return -EPERM;
	}
	if (rgid >= 0)
		cred->gid = (kgid_t)rgid;
	if (egid >= 0) {
		cred->egid = (kgid_t)egid;
		cred->fsgid = (kgid_t)egid;
	}
	if (sgid >= 0)
		cred->sgid = (kgid_t)sgid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return 0;
}

long sys_setresgid(const struct syscall_ctx *ctx)
{
	return do_setresgid(syscall_arg_int(ctx, 0), syscall_arg_int(ctx, 1),
			    syscall_arg_int(ctx, 2));
}

long sys_setfsuid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int uid = syscall_arg_int(ctx, 0);
	struct cred *cred = &process->cred;
	kuid_t old;
	irqstate_t flags;

	if (uid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	old = cred->fsuid;
	if (cred_capable_locked(cred, CAP_SETUID) || (kuid_t)uid == cred->uid ||
	    (kuid_t)uid == cred->euid || (kuid_t)uid == cred->suid ||
	    (kuid_t)uid == cred->fsuid)
		cred->fsuid = (kuid_t)uid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (long)old;
}

long sys_setfsgid(const struct syscall_ctx *ctx)
{
	struct process *process = current_process();
	int gid = syscall_arg_int(ctx, 0);
	struct cred *cred = &process->cred;
	kgid_t old;
	irqstate_t flags;

	if (gid < 0)
		return -EINVAL;

	flags = spin_lock_irqsave(&process->cred_lock);
	old = cred->fsgid;
	if (cred_capable_locked(cred, CAP_SETGID) || (kgid_t)gid == cred->gid ||
	    (kgid_t)gid == cred->egid || (kgid_t)gid == cred->sgid ||
	    (kgid_t)gid == cred->fsgid)
		cred->fsgid = (kgid_t)gid;
	spin_unlock_irqrestore(&process->cred_lock, flags);
	return (long)old;
}

long sys_set_tid_address(const struct syscall_ctx *ctx)
{
	struct thread *thread = current_thread();
	int *tidptr = syscall_arg_ptr(ctx, 0);

	if (tidptr &&
	    !user_range_ok((user_addr_t)(uintptr_t)tidptr, sizeof(*tidptr)))
		return -EFAULT;
	thread->clear_tid = tidptr;
	return thread->tid;
}

long sys_set_robust_list(const struct syscall_ctx *ctx)
{
	struct thread *thread = current_thread();
	void *head = syscall_arg_ptr(ctx, 0);
	size_t len = syscall_arg_size(ctx, 1);

	/* sizeof(struct robust_list_head) on rv64. */
	if (len != 3 * sizeof(void *))
		return -EINVAL;
	if (head && !user_range_ok((user_addr_t)(uintptr_t)head, len))
		return -EFAULT;

	thread->robust_list = head;
	thread->robust_list_len = len;
	return 0;
}

long sys_get_robust_list(const struct syscall_ctx *ctx)
{
	int pid = syscall_arg_int(ctx, 0);
	void **uhead = syscall_arg_ptr(ctx, 1);
	size_t *ulen = syscall_arg_ptr(ctx, 2);
	struct thread *thread = current_thread();
	void *head;
	size_t len;

	if (pid != 0 && pid != thread->tid)
		return -ESRCH;
	if (!uhead || !ulen)
		return -EFAULT;

	head = thread->robust_list;
	len = thread->robust_list_len;
	if (copy_to_user(uhead, &head, sizeof(head)) ||
	    copy_to_user(ulen, &len, sizeof(len)))
		return -EFAULT;
	return 0;
}

long sys_prctl(const struct syscall_ctx *ctx)
{
	int option = syscall_arg_int(ctx, 0);
	unsigned long arg2 = (unsigned long)syscall_arg_raw(ctx, 1);
	struct process *process = current_process();

	switch (option) {
	case PR_SET_NAME: {
		char name[16];

		if (!arg2 ||
		    copy_from_user(name, (const void *)arg2, sizeof(name)))
			return -EFAULT;
		name[sizeof(name) - 1] = '\0';
		strlcpy(process->name, name, sizeof(process->name));
		return 0;
	}
	case PR_GET_NAME: {
		char name[16] = { 0 };

		if (!arg2)
			return -EFAULT;
		strlcpy(name, process->name, sizeof(name));
		if (copy_to_user((void *)arg2, name, sizeof(name)))
			return -EFAULT;
		return 0;
	}
	case PR_SET_PDEATHSIG:
	case PR_SET_DUMPABLE:
		return 0;
	case PR_GET_PDEATHSIG:
		if (arg2 &&
		    copy_to_user((void *)arg2, &(int){ 0 }, sizeof(int)))
			return -EFAULT;
		return 0;
	case PR_GET_DUMPABLE:
		return 1;
	case PR_SET_NO_NEW_PRIVS:
		if (arg2 != 1)
			return -EINVAL;
		return 0;
	case PR_GET_NO_NEW_PRIVS:
		return 0;
	default:
		return -EINVAL;
	}
}

long sys_getcpu(const struct syscall_ctx *ctx)
{
	unsigned int *ucpu = syscall_arg_ptr(ctx, 0);
	unsigned int *unode = syscall_arg_ptr(ctx, 1);
	unsigned int cpu = (unsigned int)current_thread()->cpu;
	unsigned int node = 0;

	if (ucpu && copy_to_user(ucpu, &cpu, sizeof(cpu)))
		return -EFAULT;
	if (unode && copy_to_user(unode, &node, sizeof(node)))
		return -EFAULT;
	return 0;
}

long sys_sched_get_priority_max(const struct syscall_ctx *ctx)
{
	int policy = syscall_arg_int(ctx, 0);

	switch (policy) {
	case SCHED_FIFO:
	case SCHED_RR:
		return 99;
	case SCHED_NORMAL:
	case SCHED_BATCH:
	case SCHED_IDLE:
		return 0;
	default:
		return -EINVAL;
	}
}

long sys_sched_get_priority_min(const struct syscall_ctx *ctx)
{
	int policy = syscall_arg_int(ctx, 0);

	switch (policy) {
	case SCHED_FIFO:
	case SCHED_RR:
		return 1;
	case SCHED_NORMAL:
	case SCHED_BATCH:
	case SCHED_IDLE:
		return 0;
	default:
		return -EINVAL;
	}
}
