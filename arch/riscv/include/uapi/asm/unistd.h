/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_ASM_UNISTD_H
#define _UAPI_ASM_UNISTD_H

#include <uapi/asm-generic/unistd.h>

/*
 * RISC-V-specific syscalls occupy the arch-specific block starting at
 * __NR_arch_specific_syscall (244).  Linux assigns hwprobe and
 * flush_icache the last two slots of that block.
 */
#define __NR_riscv_hwprobe 258
#define __NR_riscv_flush_icache 259

#endif
