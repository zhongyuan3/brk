#ifndef _UAPI_SIGNAL_H
#define _UAPI_SIGNAL_H

#include <uapi/types.h>

/*
 * Internal signal table bound.  Signals are numbered 1..(NSIG - 1); the
 * action array is indexed by signal number, so it needs one extra slot.
 * The user-visible Linux limit is 64 (_NSIG).
 */
#define NSIG 65

#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGIOT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGSTKFLT 16
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXCPU 24
#define SIGXFSZ 25
#define SIGVTALRM 26
#define SIGPROF 27
#define SIGWINCH 28
#define SIGIO 29
#define SIGPOLL SIGIO
#define SIGPWR 30
#define SIGSYS 31
#define SIGRTMIN 32
#define SIGRTMAX (NSIG - 1)

#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
#define SIG_ERR ((void (*)(int)) - 1)

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

#define SA_NOCLDSTOP 0x00000001
#define SA_NOCLDWAIT 0x00000002
#define SA_SIGINFO 0x00000004
#define SA_ONSTACK 0x08000000
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000

#define SS_ONSTACK 1
#define SS_DISABLE 2

#define MINSIGSTKSZ 2048
#define SIGSTKSZ 8192

/* Linux kernel-facing signal structures (no SA_RESTORER on rv64). */
struct sigaction {
	void (*sa_handler)(int);
	__brk_ulong_t sa_flags;
	__brk_sigset_t sa_mask;
};

typedef struct {
	void *ss_sp;
	int ss_flags;
	__brk_size_t ss_size;
} stack_t;

struct __brk_sigaction {
	void (*sa_handler)(int);
	__brk_sigset_t sa_mask;
	__brk_ulong_t sa_flags;
};

struct __brk_stack {
	__brk_ulong_t ss_sp;
	__brk_s32 ss_flags;
	__brk_u32 __pad;
	__brk_size_t ss_size;
};

/* waitid() id types. */
#define P_ALL 0
#define P_PID 1
#define P_PGID 2

/* waitid()/waitpid() options. */
#define WNOHANG 0x00000001
#define WUNTRACED 0x00000002
#define WSTOPPED WUNTRACED
#define WEXITED 0x00000004
#define WCONTINUED 0x00000008
#define WNOWAIT 0x01000000
#define __WNOTHREAD 0x20000000
#define __WALL 0x40000000
#define __WCLONE 0x80000000

/* si_code values for child state changes. */
#define CLD_EXITED 1
#define CLD_KILLED 2
#define CLD_DUMPED 3
#define CLD_TRAPPED 4
#define CLD_STOPPED 5
#define CLD_CONTINUED 6

union __brk_sigval {
	int sival_int;
	void *sival_ptr;
};

typedef union __brk_sigval __brk_sigval_t;

/* Legacy minimal siginfo used by waitid until it moves to siginfo_t. */
typedef struct {
	int si_signo;
	int si_errno;
	int si_code;
	int __pad0;
	__brk_pid_t si_pid;
	__brk_uid_t si_uid;
	int si_status;
	int __pad1;
	__brk_sigval_t si_value;
} __brk_siginfo_t;

#endif
