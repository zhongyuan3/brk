/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_DIRENT_H
#define _UAPI_LINUX_DIRENT_H

#include <uapi/linux/types.h>

/*
 * getdents64() output record.  Layout is ABI: d_name starts at offset 19
 * and records are aligned to 8 bytes by the caller-visible d_reclen.
 */
struct linux_dirent64 {
	__u64 d_ino;
	__s64 d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};

#endif
