#ifndef _UAPI_MQUEUE_H
#define _UAPI_MQUEUE_H

#include <uapi/types.h>

/* Largest message priority accepted by mq_send(). */
#define MQ_PRIO_MAX 32768

/* Maximum length of a message-queue name, including the leading '/'. */
#define MQUEUE_NAME_MAX 255

struct __brk_mq_attr {
	__brk_long_t mq_flags;
	__brk_long_t mq_maxmsg;
	__brk_long_t mq_msgsize;
	__brk_long_t mq_curmsgs;
};

#endif
