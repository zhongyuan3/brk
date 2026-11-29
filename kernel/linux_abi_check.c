#include <assert.h>
#include <stddef.h>
#include <uapi/asm-generic/fcntl.h>
#include <uapi/asm-generic/ioctls.h>
#include <uapi/asm-generic/mman-common.h>
#include <uapi/asm-generic/mman.h>
#include <uapi/asm-generic/poll.h>
#include <uapi/asm-generic/resource.h>
#include <uapi/asm-generic/siginfo.h>
#include <uapi/asm-generic/signal.h>
#include <uapi/asm-generic/stat.h>
#include <uapi/asm-generic/statfs.h>
#include <uapi/asm-generic/termbits.h>
#include <uapi/asm-generic/termios.h>
#include <uapi/asm/sigcontext.h>
#include <uapi/asm/ucontext.h>
#include <uapi/linux/capability.h>
#include <uapi/linux/dirent.h>
#include <uapi/linux/fcntl.h>
#include <uapi/linux/if.h>
#include <uapi/linux/mman.h>
#include <uapi/linux/mqueue.h>
#include <uapi/linux/sched.h>
#include <uapi/linux/socket.h>
#include <uapi/linux/sysinfo.h>
#include <uapi/linux/time_types.h>
#include <uapi/linux/times.h>
#include <uapi/linux/utsname.h>

/*
 * Lock down the Linux UAPI layouts used by BRK.
 *
 * These assertions are the guardrail for the syscall ABI refactor: a layout
 * change that is invisible to the kernel build but breaks userspace fails
 * the build here instead.
 */

/* struct stat */
static_assert(sizeof(struct stat) == 128, "struct stat size");
static_assert(offsetof(struct stat, st_dev) == 0, "stat.st_dev");
static_assert(offsetof(struct stat, st_ino) == 8, "stat.st_ino");
static_assert(offsetof(struct stat, st_mode) == 16, "stat.st_mode");
static_assert(offsetof(struct stat, st_nlink) == 20, "stat.st_nlink");
static_assert(offsetof(struct stat, st_uid) == 24, "stat.st_uid");
static_assert(offsetof(struct stat, st_gid) == 28, "stat.st_gid");
static_assert(offsetof(struct stat, st_rdev) == 32, "stat.st_rdev");
static_assert(offsetof(struct stat, st_size) == 48, "stat.st_size");
static_assert(offsetof(struct stat, st_blksize) == 56, "stat.st_blksize");
static_assert(offsetof(struct stat, st_blocks) == 64, "stat.st_blocks");
static_assert(offsetof(struct stat, st_atime) == 72, "stat.st_atime");
static_assert(offsetof(struct stat, st_atime_nsec) == 80, "stat.st_atime_nsec");
static_assert(offsetof(struct stat, st_mtime) == 88, "stat.st_mtime");
static_assert(offsetof(struct stat, st_ctime) == 104, "stat.st_ctime");

/* struct statfs */
static_assert(sizeof(struct statfs) == 120, "struct statfs size");
static_assert(sizeof(struct statfs64) == 120, "struct statfs64 size");
static_assert(offsetof(struct statfs, f_fsid) == 56, "statfs.f_fsid");
static_assert(offsetof(struct statfs, f_namelen) == 64, "statfs.f_namelen");
static_assert(offsetof(struct statfs, f_frsize) == 72, "statfs.f_frsize");
static_assert(offsetof(struct statfs, f_flags) == 80, "statfs.f_flags");
static_assert(offsetof(struct statfs, f_spare) == 88, "statfs.f_spare");

/* getdents64 */
static_assert(sizeof(struct linux_dirent64) == 24, "linux_dirent64 size");
static_assert(offsetof(struct linux_dirent64, d_off) == 8,
	      "linux_dirent64.d_off");
static_assert(offsetof(struct linux_dirent64, d_reclen) == 16,
	      "linux_dirent64.d_reclen");
static_assert(offsetof(struct linux_dirent64, d_type) == 18,
	      "linux_dirent64.d_type");
static_assert(offsetof(struct linux_dirent64, d_name) == 19,
	      "linux_dirent64.d_name");

/* Signals */
static_assert(sizeof(sigset_t) == 8, "sigset_t size");
static_assert(sizeof(struct sigaction) == 24, "struct sigaction size");
static_assert(offsetof(struct sigaction, sa_handler) == 0,
	      "sigaction.sa_handler");
static_assert(offsetof(struct sigaction, sa_flags) == 8, "sigaction.sa_flags");
static_assert(offsetof(struct sigaction, sa_mask) == 16, "sigaction.sa_mask");
static_assert(sizeof(siginfo_t) == 128, "siginfo_t size");
static_assert(offsetof(siginfo_t, si_signo) == 0, "siginfo.si_signo");
static_assert(offsetof(siginfo_t, si_errno) == 4, "siginfo.si_errno");
static_assert(offsetof(siginfo_t, si_code) == 8, "siginfo.si_code");
static_assert(offsetof(siginfo_t, _sifields) == 16, "siginfo._sifields");
static_assert(offsetof(siginfo_t, si_pid) == 16, "siginfo.si_pid");
static_assert(offsetof(siginfo_t, si_uid) == 20, "siginfo.si_uid");
static_assert(offsetof(siginfo_t, si_status) == 24, "siginfo.si_status");
static_assert(sizeof(stack_t) == 24, "stack_t size");

/*
 * RISC-V signal frame.  The kernel and libc must agree on every offset:
 * the handler receives these structures and rt_sigreturn consumes them.
 */
struct rt_sigframe {
	siginfo_t info;
	struct ucontext uc;
};

static_assert(sizeof(struct user_regs_struct) == 256, "user_regs_struct size");
static_assert(sizeof(struct __riscv_d_ext_state) == 264,
	      "__riscv_d_ext_state size");
static_assert(sizeof(union __riscv_fp_state) == 528, "__riscv_fp_state size");
static_assert(sizeof(struct sigcontext) == 784, "sigcontext size");
static_assert(offsetof(struct sigcontext, sc_regs) == 0, "sigcontext.sc_regs");
static_assert(offsetof(struct sigcontext, sc_fpregs) == 256,
	      "sigcontext.sc_fpregs");
static_assert(sizeof(struct ucontext) == 960, "ucontext size");
static_assert(offsetof(struct ucontext, uc_mcontext) == 176,
	      "ucontext.uc_mcontext");
static_assert(sizeof(struct rt_sigframe) == 1088, "rt_sigframe size");
static_assert(offsetof(struct rt_sigframe, info) == 0, "rt_sigframe.info");
static_assert(offsetof(struct rt_sigframe, uc) == 128, "rt_sigframe.uc");

/* Terminal */
static_assert(sizeof(struct termios) == 36, "struct termios size");
static_assert(offsetof(struct termios, c_cc) == 17, "termios.c_cc");
static_assert(sizeof(struct termios2) == 44, "struct termios2 size");
static_assert(offsetof(struct termios2, c_ispeed) == 36, "termios2.c_ispeed");
static_assert(offsetof(struct termios2, c_ospeed) == 40, "termios2.c_ospeed");
static_assert(sizeof(struct winsize) == 8, "struct winsize size");

/* System information */
static_assert(sizeof(struct sysinfo) == 112, "struct sysinfo size");
static_assert(sizeof(struct new_utsname) == 390, "struct new_utsname size");

/* Resource limits and accounting */
static_assert(sizeof(struct rlimit) == 16, "struct rlimit size");
static_assert(sizeof(struct rlimit64) == 16, "struct rlimit64 size");
static_assert(sizeof(struct rusage) == 144, "struct rusage size");
static_assert(sizeof(struct timeval) == 16, "struct timeval size");
static_assert(sizeof(struct timespec) == 16, "struct timespec size");
static_assert(sizeof(struct tms) == 32, "struct tms size");

/* fcntl */
static_assert(sizeof(struct flock) == 32, "struct flock size");
static_assert(sizeof(struct flock64) == 32, "struct flock64 size");

/* poll / uio / sockets */
static_assert(sizeof(struct pollfd) == 8, "struct pollfd size");
static_assert(sizeof(struct iovec) == 16, "struct iovec size");
static_assert(sizeof(struct sockaddr) == 16, "struct sockaddr size");
static_assert(sizeof(struct sockaddr_in) == 16, "struct sockaddr_in size");
static_assert(sizeof(struct sockaddr_in6) == 28, "struct sockaddr_in6 size");
static_assert(sizeof(struct sockaddr_un) == 110, "struct sockaddr_un size");
static_assert(sizeof(struct sockaddr_storage) == 128,
	      "struct sockaddr_storage size");
static_assert(sizeof(struct linger) == 8, "struct linger size");
static_assert(sizeof(struct ucred) == 12, "struct ucred size");
static_assert(sizeof(struct msghdr) == 56, "struct msghdr size");
static_assert(offsetof(struct msghdr, msg_name) == 0, "msghdr.msg_name");
static_assert(offsetof(struct msghdr, msg_namelen) == 8, "msghdr.msg_namelen");
static_assert(offsetof(struct msghdr, msg_iov) == 16, "msghdr.msg_iov");
static_assert(offsetof(struct msghdr, msg_iovlen) == 24, "msghdr.msg_iovlen");
static_assert(offsetof(struct msghdr, msg_control) == 32, "msghdr.msg_control");
static_assert(offsetof(struct msghdr, msg_controllen) == 40,
	      "msghdr.msg_controllen");
static_assert(offsetof(struct msghdr, msg_flags) == 48, "msghdr.msg_flags");
static_assert(sizeof(struct cmsghdr) == 16, "struct cmsghdr size");
static_assert(sizeof(struct mmsghdr) == 64, "struct mmsghdr size");

/* clone3 */
static_assert(sizeof(struct clone_args) == 88, "struct clone_args size");

/* mqueue */
static_assert(sizeof(struct mq_attr) == 64, "struct mq_attr size");

/* networking ioctls */
static_assert(sizeof(struct ifmap) == 24, "struct ifmap size");
static_assert(sizeof(struct ifreq) == 40, "struct ifreq size");
static_assert(offsetof(struct ifreq, ifr_ifru) == 16, "ifreq.ifr_ifru");
static_assert(sizeof(struct ifconf) == 16, "struct ifconf size");
static_assert(sizeof(struct rtentry) == 120, "struct rtentry size");
static_assert(offsetof(struct rtentry, rt_dev) == 88, "rtentry.rt_dev");
static_assert(offsetof(struct rtentry, rt_metric) == 80, "rtentry.rt_metric");

/* capabilities */
static_assert(sizeof(cap_user_header_t) == 8, "cap_user_header_t size");
static_assert(sizeof(cap_user_data_t) == 12, "cap_user_data_t size");
static_assert(CAP_LAST_CAP == 40, "CAP_LAST_CAP");
