#ifndef _UAPI_IOCTL_H
#define _UAPI_IOCTL_H

#include <uapi/asm-generic/ioctls.h>
#include <uapi/asm-generic/termios.h>
#include <uapi/types.h>

/*
 * Legacy winsize spelling.  New code should use struct winsize from
 * <uapi/asm-generic/termios.h>; the layout is identical.
 */
struct __brk_winsize {
	__brk_u16 ws_row;
	__brk_u16 ws_col;
	__brk_u16 ws_xpixel;
	__brk_u16 ws_ypixel;
};

#endif
