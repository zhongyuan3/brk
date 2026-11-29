/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_TYPES_H
#define _UAPI_LINUX_TYPES_H

/*
 * Linux UAPI scalar types for the kernel/user ABI.
 *
 * The kernel build is freestanding, so this header derives every type from
 * compiler predefined macros instead of <stdint.h>.  The widths match the
 * Linux RISC-V LP64 ABI; do not change them without updating
 * kernel/linux_abi_check.c.
 */

typedef __INT8_TYPE__ __s8;
typedef __INT16_TYPE__ __s16;
typedef __INT32_TYPE__ __s32;
typedef __INT64_TYPE__ __s64;

typedef __UINT8_TYPE__ __u8;
typedef __UINT16_TYPE__ __u16;
typedef __UINT32_TYPE__ __u32;
typedef __UINT64_TYPE__ __u64;

typedef __UINT64_TYPE__ __aligned_u64 __attribute__((aligned(8)));
typedef __UINT64_TYPE__ __aligned_be64 __attribute__((aligned(8)));
typedef __UINT64_TYPE__ __aligned_le64 __attribute__((aligned(8)));

typedef long __kernel_long_t;
typedef unsigned long __kernel_ulong_t;

typedef __SIZE_TYPE__ __kernel_size_t;
typedef __PTRDIFF_TYPE__ __kernel_ssize_t;

typedef long __kernel_time_t;
typedef long __kernel_clock_t;
typedef long __kernel_suseconds_t;

typedef long __kernel_off_t;
typedef long long __kernel_loff_t;

typedef int __kernel_pid_t;
typedef unsigned int __kernel_uid_t;
typedef unsigned int __kernel_gid_t;
typedef unsigned int __kernel_uid32_t;
typedef unsigned int __kernel_gid32_t;

typedef unsigned int __kernel_dev_t;
typedef unsigned int __kernel_mode_t;
typedef unsigned int __kernel_nlink_t;
typedef unsigned long __kernel_ino_t;

typedef unsigned short __kernel_sa_family_t;
typedef unsigned int __kernel_socklen_t;

typedef char *__kernel_caddr_t;

typedef struct {
	int __val[2];
} __kernel_fsid_t;

#endif
