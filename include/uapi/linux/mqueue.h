/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_MQUEUE_H
#define _UAPI_LINUX_MQUEUE_H

#include <uapi/linux/types.h>

#define MQ_PRIO_MAX 32768
#define MQUEUE_NAME_MAX 255

struct mq_attr {
	__kernel_long_t mq_flags;
	__kernel_long_t mq_maxmsg;
	__kernel_long_t mq_msgsize;
	__kernel_long_t mq_curmsgs;
	__kernel_long_t __reserved[4];
};

#endif
