/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_UIO_H
#define _UAPI_LINUX_UIO_H

#include <uapi/linux/types.h>

struct iovec {
	void *iov_base;
	__kernel_size_t iov_len;
};

#endif
