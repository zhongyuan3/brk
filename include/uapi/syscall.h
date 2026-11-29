/*
 * BRK kernel system-call ABI: Linux-compatible syscall numbers.
 *
 * The authoritative definitions live in <uapi/asm/unistd.h> (which pulls in
 * the asm-generic table).  Numbers are ABI and are never repacked.  New
 * syscalls must reuse Linux's names, numbers, argument order and structure
 * layouts; there is no BRK-private syscall range.
 *
 * Userspace libraries define their own SYS_* aliases (musl generates them
 * from these __NR_* values); the kernel does not export a second namespace.
 */
#ifndef _UAPI_SYSCALL_H
#define _UAPI_SYSCALL_H

#include <uapi/asm/unistd.h>

#endif
