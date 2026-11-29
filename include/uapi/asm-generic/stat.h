/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_ASM_GENERIC_STAT_H
#define _UAPI_ASM_GENERIC_STAT_H

#include <uapi/asm-generic/bitsperlong.h>
#include <uapi/linux/types.h>

#define STAT_HAVE_NSEC 1

/*
 * Linux RISC-V `struct stat` (asm-generic layout, 64-bit).
 *
 * Layout is ABI: 128 bytes on rv64.  st_dev/st_rdev use new_encode_dev();
 * st_blocks counts 512-byte blocks.
 */
struct stat {
	__kernel_ulong_t st_dev;
	__kernel_ulong_t st_ino;
	__kernel_mode_t st_mode;
	__kernel_nlink_t st_nlink;
	__kernel_uid_t st_uid;
	__kernel_gid_t st_gid;
	__kernel_ulong_t st_rdev;
	__kernel_ulong_t __pad1;
	__kernel_long_t st_size;
	int st_blksize;
	int __pad2;
	__kernel_long_t st_blocks;
	__kernel_long_t st_atime;
	__kernel_ulong_t st_atime_nsec;
	__kernel_long_t st_mtime;
	__kernel_ulong_t st_mtime_nsec;
	__kernel_long_t st_ctime;
	__kernel_ulong_t st_ctime_nsec;
	__u32 __unused4;
	__u32 __unused5;
};

#endif
