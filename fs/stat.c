#include <brk/dev_t.h>
#include <brk/stat.h>
#include <brk/string.h>
#include <brk/timeconst.h>

/* Linux's user-visible dev_t encoding (32-bit new_encode_dev). */
static __u32 new_encode_dev(dev_t dev)
{
	unsigned int major = MAJOR(dev);
	unsigned int minor = MINOR(dev);

	return (minor & 0xff) | (major << 8) | ((minor & ~0xff) << 12);
}

static void ktime_to_stat_timespec(ktime_t t, __kernel_long_t *sec,
				   __kernel_ulong_t *nsec)
{
	__kernel_long_t s = t / NS_PER_SEC;
	__kernel_long_t ns = t % NS_PER_SEC;

	if (ns < 0) {
		s--;
		ns += NS_PER_SEC;
	}
	*sec = s;
	*nsec = (__kernel_ulong_t)ns;
}

void kstat_to_stat(const struct kstat *ks, struct stat *st)
{
	memset(st, 0, sizeof(*st));

	st->st_dev = new_encode_dev(ks->dev);
	st->st_ino = ks->ino;
	st->st_mode = ks->mode;
	st->st_nlink = ks->nlink;
	st->st_uid = ks->uid;
	st->st_gid = ks->gid;
	st->st_rdev = new_encode_dev(ks->rdev);
	st->st_size = ks->size;
	st->st_blksize = (int)ks->blksize;
	st->st_blocks = ks->blocks;

	ktime_to_stat_timespec(ks->atime, &st->st_atime, &st->st_atime_nsec);
	ktime_to_stat_timespec(ks->mtime, &st->st_mtime, &st->st_mtime_nsec);
	ktime_to_stat_timespec(ks->ctime, &st->st_ctime, &st->st_ctime_nsec);
}

void kstatfs_to_statfs(const struct kstatfs *ks, struct statfs *st)
{
	memset(st, 0, sizeof(*st));

	st->f_type = ks->type;
	st->f_bsize = ks->bsize;
	st->f_blocks = ks->blocks;
	st->f_bfree = ks->bfree;
	st->f_bavail = ks->bavail;
	st->f_files = ks->files;
	st->f_ffree = ks->ffree;
	st->f_fsid.__val[0] = (int)(__u32)ks->fsid;
	st->f_fsid.__val[1] = (int)(__u32)((u64)ks->fsid >> 32);
	st->f_namelen = ks->namelen;
	st->f_frsize = ks->frsize;
	st->f_flags = ks->flags;
}
