#ifndef _BRK_STAT_H
#define _BRK_STAT_H

#include <brk/stat_types.h>
#include <uapi/asm-generic/stat.h>
#include <uapi/asm-generic/statfs.h>

/*
 * Convert kernel-internal status into the Linux ABI layouts.  These are the
 * only places where struct kstat/kstatfs and struct stat/statfs meet.
 */
void kstat_to_stat(const struct kstat *ks, struct stat *st);
void kstatfs_to_statfs(const struct kstatfs *ks, struct statfs *st);

#endif
