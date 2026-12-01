#include <arch/asm/page.h>
#include <arch/trapframe.h>
#include <assert.h>
#include <brk/mm.h>
#include <brk/mutex.h>
#include <brk/process.h>
#include <brk/string.h>
#include <brk/thread_types.h>
#include <brk/trap.h>
#include <brk/types.h>
#include <brk/uaccess.h>
#include <riscv/csr.h>
#include <stddef.h>
#include <uapi/asm-generic/siginfo.h>
#include <uapi/asm/ptrace.h>
#include <uapi/asm/sigcontext.h>
#include <uapi/errno.h>
#include <uapi/linux/mman.h>
#include <uapi/signal.h>

/*
 * Kernel-side view of the RISC-V Linux signal frame.  The user-visible
 * ucontext uses the same bytes; this local definition avoids pulling the
 * Linux sigset_t typedef into the kernel, which already has its own.
 */
struct kernel_ucontext {
	unsigned long uc_flags;
	struct kernel_ucontext *uc_link;
	stack_t uc_stack;
	__brk_sigset_t uc_sigmask;
	u8 __unused[1024 / 8 - sizeof(__brk_sigset_t)];
	struct sigcontext uc_mcontext;
};

struct rt_sigframe {
	siginfo_t info;
	struct kernel_ucontext uc;
};

static_assert(sizeof(struct rt_sigframe) == 1088, "rt_sigframe layout");
static_assert(offsetof(struct rt_sigframe, info) == 0, "rt_sigframe.info");
static_assert(offsetof(struct rt_sigframe, uc) == 128, "rt_sigframe.uc");
static_assert(offsetof(struct kernel_ucontext, uc_mcontext) == 176,
	      "ucontext.uc_mcontext");

unsigned long arch_frame_size(void)
{
	return sizeof(struct trap_frame);
}

void arch_frame_init(struct trap_frame *frame)
{
	memset(frame, 0, sizeof(*frame));
}

void arch_frame_copy(struct trap_frame *dst, const struct trap_frame *src)
{
	memcpy(dst, src, sizeof(*dst));
}

void arch_frame_reset_user_fp(struct trap_frame *frame)
{
	memset(frame->f, 0, sizeof(frame->f));
	frame->fcsr = 0;
}

void arch_frame_set_ret(struct trap_frame *frame, long value)
{
	frame->a0 = (unsigned long)value;
}

void arch_frame_set_kernel_tp(struct trap_frame *frame, unsigned long value)
{
	frame->kernel_tp = value;
}

void arch_frame_set_user_tp(struct trap_frame *frame, unsigned long value)
{
	frame->tp = value;
}

void arch_setup_user_entry(struct trap_frame *frame, user_addr_t pc,
			   user_addr_t sp, int argc, user_addr_t argv,
			   user_addr_t envp)
{
	frame->sepc = pc;
	frame->sp = sp;
	frame->a0 = (unsigned long)argc;
	frame->a1 = (unsigned long)argv;
	frame->a2 = (unsigned long)envp;
}

void arch_setup_user_thread(struct trap_frame *frame,
			    const struct trap_frame *parent, user_addr_t entry,
			    user_addr_t stack, user_addr_t arg, user_addr_t tls)
{
	frame->sp = stack;
	frame->sepc = entry;
	frame->a0 = arg;
	frame->gp = parent->gp;
	frame->tp = tls ? tls : parent->tp;
}

void arch_setup_clone_thread(struct trap_frame *frame,
			     const struct trap_frame *parent, user_addr_t stack,
			     user_addr_t tls)
{
	memcpy(frame, parent, sizeof(*frame));
	frame->sp = stack;
	frame->tp = tls;
	frame->a0 = 0;
}

static void save_user_regs(const struct trap_frame *tf,
			   struct user_regs_struct *r)
{
	memset(r, 0, sizeof(*r));
	r->pc = tf->sepc;
	r->ra = tf->ra;
	r->sp = tf->sp;
	r->gp = tf->gp;
	r->tp = tf->tp;
	r->t0 = tf->t0;
	r->t1 = tf->t1;
	r->t2 = tf->t2;
	r->s0 = tf->s0;
	r->s1 = tf->s1;
	r->a0 = tf->a0;
	r->a1 = tf->a1;
	r->a2 = tf->a2;
	r->a3 = tf->a3;
	r->a4 = tf->a4;
	r->a5 = tf->a5;
	r->a6 = tf->a6;
	r->a7 = tf->a7;
	r->s2 = tf->s2;
	r->s3 = tf->s3;
	r->s4 = tf->s4;
	r->s5 = tf->s5;
	r->s6 = tf->s6;
	r->s7 = tf->s7;
	r->s8 = tf->s8;
	r->s9 = tf->s9;
	r->s10 = tf->s10;
	r->s11 = tf->s11;
	r->t3 = tf->t3;
	r->t4 = tf->t4;
	r->t5 = tf->t5;
	r->t6 = tf->t6;
}

static void restore_user_regs(struct trap_frame *tf,
			      const struct user_regs_struct *r)
{
	tf->sepc = r->pc;
	tf->ra = r->ra;
	tf->sp = r->sp;
	tf->gp = r->gp;
	tf->tp = r->tp;
	tf->t0 = r->t0;
	tf->t1 = r->t1;
	tf->t2 = r->t2;
	tf->s0 = r->s0;
	tf->s1 = r->s1;
	tf->a0 = r->a0;
	tf->a1 = r->a1;
	tf->a2 = r->a2;
	tf->a3 = r->a3;
	tf->a4 = r->a4;
	tf->a5 = r->a5;
	tf->a6 = r->a6;
	tf->a7 = r->a7;
	tf->s2 = r->s2;
	tf->s3 = r->s3;
	tf->s4 = r->s4;
	tf->s5 = r->s5;
	tf->s6 = r->s6;
	tf->s7 = r->s7;
	tf->s8 = r->s8;
	tf->s9 = r->s9;
	tf->s10 = r->s10;
	tf->s11 = r->s11;
	tf->t3 = r->t3;
	tf->t4 = r->t4;
	tf->t5 = r->t5;
	tf->t6 = r->t6;
}

static user_addr_t signal_trampoline(struct uvm_space *mm)
{
	static const u32 code[2] = {
		0x08b00893u, /* li a7, 139 (rt_sigreturn) */
		0x00000073u, /* ecall */
	};
	user_addr_t addr = 0;
	int err;

	if (!mm)
		return 0;
	if (mm->sigtramp)
		return mm->sigtramp;

	mutex_lock(&mm->lock);
	if (!mm->sigtramp) {
		err = uvm_mmap_anon(mm, 0, PAGE_SIZE,
				    PROT_READ | PROT_WRITE | PROT_EXEC,
				    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0, &addr);
		if (!err)
			err = uvm_handle_fault(mm, addr, true, false);
		if (!err) {
			memcpy((void *)(uintptr_t)addr, code, sizeof(code));
			fence_i();
			mm->sigtramp = addr;
		}
	}
	mutex_unlock(&mm->lock);
	return mm->sigtramp;
}

bool arch_prepare_signal_trampoline(struct uvm_space *mm)
{
	return signal_trampoline(mm) != 0;
}

bool arch_setup_signal_frame(struct thread *thread, int sig,
			     user_addr_t handler)
{
	struct trap_frame *regs = thread->frame;
	struct uvm_space *mm = thread->process->mm;
	struct __brk_sigaction *act = &thread->process->sigactions.actions[sig];
	struct rt_sigframe *frame;
	user_addr_t sp;
	user_addr_t tramp;

	tramp = signal_trampoline(mm);
	if (!tramp)
		return false;

	sp = regs->sp;
	if ((act->sa_flags & SA_ONSTACK) && thread->altstack_size &&
	    !(thread->altstack_flags & SS_DISABLE))
		sp = thread->altstack_sp + thread->altstack_size;

	sp -= sizeof(*frame);
	sp &= ~0xFULL;
	if (!user_range_ok(sp, sizeof(*frame)))
		return false;

	frame = (struct rt_sigframe *)(uintptr_t)sp;
	memset(frame, 0, sizeof(*frame));

	frame->info.si_signo = sig;
	frame->info.si_code = SI_USER;

	frame->uc.uc_flags = 0;
	frame->uc.uc_link = NULL;
	frame->uc.uc_stack.ss_sp = (void *)(uintptr_t)thread->altstack_sp;
	frame->uc.uc_stack.ss_flags = thread->altstack_flags;
	frame->uc.uc_stack.ss_size = thread->altstack_size;
	frame->uc.uc_sigmask = thread->blocked;

	save_user_regs(regs, &frame->uc.uc_mcontext.sc_regs);
	for (int i = 0; i < 32; i++)
		frame->uc.uc_mcontext.sc_fpregs.d.f[i] = regs->f[i];
	frame->uc.uc_mcontext.sc_fpregs.d.fcsr = (__u32)regs->fcsr;

	thread->sigframe_sp = sp;

	regs->sp = sp;
	regs->sepc = handler;
	regs->a0 = (unsigned long)sig;
	regs->a1 = sp + offsetof(struct rt_sigframe, info);
	regs->a2 = sp + offsetof(struct rt_sigframe, uc);
	regs->ra = tramp;
	return true;
}

int arch_restore_signal_frame(struct thread *thread, u64 *ret)
{
	struct rt_sigframe *frame;
	struct trap_frame *regs = thread->frame;

	if (!thread->sigframe_sp)
		return -EINVAL;
	if (!user_range_ok(thread->sigframe_sp, sizeof(*frame)))
		return -EFAULT;

	frame = (struct rt_sigframe *)(uintptr_t)thread->sigframe_sp;

	thread->blocked = frame->uc.uc_sigmask;
	restore_user_regs(regs, &frame->uc.uc_mcontext.sc_regs);
	for (int i = 0; i < 32; i++)
		regs->f[i] = frame->uc.uc_mcontext.sc_fpregs.d.f[i];
	regs->fcsr = frame->uc.uc_mcontext.sc_fpregs.d.fcsr;

	if (!(frame->uc.uc_stack.ss_flags & SS_ONSTACK)) {
		thread->altstack_sp =
			(user_addr_t)(uintptr_t)frame->uc.uc_stack.ss_sp;
		thread->altstack_size = frame->uc.uc_stack.ss_size;
		thread->altstack_flags = frame->uc.uc_stack.ss_flags;
	}

	thread->sigframe_sp = 0;
	thread->in_handler = false;
	*ret = regs->a0;
	return 0;
}
