#include <arch/asm/page.h>
#include <brk/align.h>
#include <brk/assert.h>
#include <brk/dcache.h>
#include <brk/error.h>
#include <brk/fs.h>
#include <brk/kmalloc.h>
#include <brk/ktime.h>
#include <brk/list.h>
#include <brk/mm_types.h>
#include <brk/mutex.h>
#include <brk/pagecache.h>
#include <brk/path.h>
#include <brk/pgalloc.h>
#include <brk/printk.h>
#include <brk/rwsem.h>
#include <brk/spinlock.h>
#include <brk/string.h>
#include <brk/task.h>
#include <brk/types.h>
#include <uapi/dirent.h>
#include <uapi/errno.h>
#include <uapi/stat.h>

#define TMPFS_MAGIC 0x706d74

#define TMPFS_ROOT_INO 1
#define TMPFS_INODE_PER_PAGE (PAGE_SIZE / sizeof(struct tmpfs_inode))
#define TMPFS_DIR_ENT_MIN_LEN 24

struct tmpfs_dir_entry {
	u32 d_ino;
	s32 d_off;
	u16 d_entry_len;
	u8 d_name_len;
	u8 d_type;
	char d_name[];
};

struct tmpfs_inode {
	struct page *i_page;
	struct page_cache *i_mapping;
	u32 i_size;
	u32 i_no;
	umode_t i_mode;
	u32 i_nlink;
	u32 i_rdev;
	u32 i_atime;
	u32 i_atime_nsec;
	u32 i_mtime;
	u32 i_mtime_nsec;
	u32 i_ctime;
	u32 i_ctime_nsec;
	u32 i_uid;
	u32 i_gid;
};

struct tmpfs_super_block {
	struct page *s_imap;
	mutex_t s_lock;
	u32 s_icnt;
};

static void tmpfs_stamp_times(struct tmpfs_inode *ip)
{
	ktime_t now = ktime_realtime();

	ip->i_atime = (u32)ktime_to_sec(now);
	ip->i_atime_nsec = (u32)ktime_to_nsec(now);
	ip->i_mtime = (u32)ktime_to_sec(now);
	ip->i_mtime_nsec = (u32)ktime_to_nsec(now);
	ip->i_ctime = (u32)ktime_to_sec(now);
	ip->i_ctime_nsec = (u32)ktime_to_nsec(now);
}

static void tmpfs_inode_times_to_vfs(const struct tmpfs_inode *t,
				     struct inode *inode)
{
	inode->atime = ktime_from_sec_nsec(t->i_atime, t->i_atime_nsec);
	inode->mtime = ktime_from_sec_nsec(t->i_mtime, t->i_mtime_nsec);
	inode->ctime = ktime_from_sec_nsec(t->i_ctime, t->i_ctime_nsec);
}

static void tmpfs_vfs_times_to_inode(const struct inode *inode,
				     struct tmpfs_inode *t)
{
	t->i_atime = (u32)ktime_to_sec(inode->atime);
	t->i_atime_nsec = (u32)ktime_to_nsec(inode->atime);
	t->i_mtime = (u32)ktime_to_sec(inode->mtime);
	t->i_mtime_nsec = (u32)ktime_to_nsec(inode->mtime);
	t->i_ctime = (u32)ktime_to_sec(inode->ctime);
	t->i_ctime_nsec = (u32)ktime_to_nsec(inode->ctime);
}

static struct page *tmpfs_inode_data_page(struct tmpfs_inode *inode, off_t pos)
{
	struct page *pg = inode->i_page;

	if (!pg) {
		pg = page_zalloc(0);
		if (!pg)
			return NULL;
		pg->tmpfs_next = NULL;
		inode->i_page = pg;
	}

	for (off_t i = 0, j = pos / PAGE_SIZE; i < j; ++i) {
		if (pg->tmpfs_next) {
			pg = pg->tmpfs_next;
		} else {
			struct page *new_pg = page_zalloc(0);
			if (!new_pg)
				return NULL;
			new_pg->tmpfs_next = NULL;
			pg->tmpfs_next = new_pg;
			pg = new_pg;
		}
	}

	return pg;
}

static struct page *tmpfs_inode_data_page_ro(struct tmpfs_inode *inode,
					     off_t pos)
{
	struct page *pg = inode->i_page;

	for (off_t i = 0, j = pos / PAGE_SIZE; pg && i < j; ++i)
		pg = pg->tmpfs_next;

	return pg;
}

static struct tmpfs_inode *tmpfs_inode_get(struct tmpfs_super_block *sb,
					   u32 ino)
{
	struct page *pg;
	struct tmpfs_inode *ip;

	kassert(ino > 0);

	--ino;

	if (ino >= sb->s_icnt)
		return NULL;

	pg = sb->s_imap;
	for (size_t i = 0, j = ino / TMPFS_INODE_PER_PAGE; i < j; ++i)
		pg = pg->tmpfs_next;

	ip = (struct tmpfs_inode *)page_to_virt(pg) +
	     (ino % TMPFS_INODE_PER_PAGE);

	return ip;
}

static struct tmpfs_inode *tmpfs_inode_alloc(struct tmpfs_super_block *sb,
					     umode_t mode, dev_t rdev,
					     kuid_t uid, kgid_t gid)
{
	struct tmpfs_inode *imap;
	struct page **pg, *new_pg;
	u32 ino = 1;

	pg = &sb->s_imap;

again:
	for (; *pg; pg = &((*pg)->tmpfs_next)) {
		imap = (struct tmpfs_inode *)page_to_virt(*pg);
		for (size_t i = 0; i < TMPFS_INODE_PER_PAGE; ++i) {
			if (imap[i].i_no == 0) {
				imap[i].i_page = NULL;
				imap[i].i_mapping = NULL;
				imap[i].i_size = 0;
				imap[i].i_no = ino;
				imap[i].i_mode = mode;
				imap[i].i_nlink = 1;
				imap[i].i_rdev = rdev;
				imap[i].i_uid = uid;
				imap[i].i_gid = gid;
				tmpfs_stamp_times(&imap[i]);
				return &imap[i];
			}
			++ino;
		}
	}

	new_pg = page_zalloc(0);
	if (!new_pg)
		return NULL;
	new_pg->tmpfs_next = NULL;
	*pg = new_pg;
	sb->s_icnt += TMPFS_INODE_PER_PAGE;
	goto again;
}

static void tmpfs_inode_free_data_pages(struct tmpfs_inode *inode)
{
	struct page *curr, *next;

	curr = inode->i_page;
	while (curr) {
		next = curr->tmpfs_next;
		page_free(curr, 0);
		curr = next;
	}
	memset(inode, 0, sizeof(*inode));
}

static void tmpfs_inode_free(struct tmpfs_super_block *sb, u32 ino)
{
	struct tmpfs_inode *ip;

	ip = tmpfs_inode_get(sb, ino);
	if (!ip)
		return;

	if (ip->i_mapping) {
		page_cache_destroy(ip->i_mapping);
		ip->i_mapping = NULL;
	}
	tmpfs_inode_free_data_pages(ip);
}

static struct tmpfs_inode *tmpfs_inode_alloc_dir(struct tmpfs_super_block *sb,
						 umode_t mode, kuid_t uid,
						 kgid_t gid)
{
	struct tmpfs_inode *ip;
	struct page *pg;
	struct tmpfs_dir_entry *ent;

	mode |= S_IFDIR;
	ip = tmpfs_inode_alloc(sb, mode, 0, uid, gid);
	if (!ip)
		return NULL;

	pg = page_zalloc(0);
	if (!pg) {
		tmpfs_inode_free(sb, ip->i_no);
		return NULL;
	}
	pg->tmpfs_next = NULL;
	ip->i_page = pg;
	ip->i_size = PAGE_SIZE;

	ent = (struct tmpfs_dir_entry *)page_to_virt(pg);
	ent->d_ino = ip->i_no;
	ent->d_off = 0;
	ent->d_entry_len = PAGE_SIZE;
	ent->d_name_len = 1;
	ent->d_type = DT_DIR;
	ent->d_name[0] = '.';
	ip->i_nlink += 1;

	return ip;
}

static int tmpfs_inode_read(struct tmpfs_super_block *sb, struct inode *inode)
{
	struct tmpfs_inode *t_inode;

	t_inode = tmpfs_inode_get(sb, inode->ino);
	if (!t_inode)
		return -ENOENT;

	inode->mode = t_inode->i_mode;
	inode->nlink = t_inode->i_nlink;
	inode->size = t_inode->i_size;
	inode->rdev = t_inode->i_rdev;
	inode->uid = t_inode->i_uid;
	inode->gid = t_inode->i_gid;
	inode->private_data = t_inode; /* Cache the inode */
	tmpfs_inode_times_to_vfs(t_inode, inode);

	return 0;
}

static int tmpfs_dir_add_entry_to(struct tmpfs_dir_entry *entries, u32 ino,
				  const char *name, size_t name_len, u8 type,
				  s32 *pos)
{
	u16 n = PAGE_SIZE;
	u16 new_ent_min_len = align_up(20 + name_len, 4);
	struct tmpfs_dir_entry *new_ent;
	struct tmpfs_dir_entry *ent = entries;
	u16 ent_len, ent_min_len;

	while (n >= TMPFS_DIR_ENT_MIN_LEN) {
		ent_len = ent->d_entry_len;

		if (ent->d_ino == 0 && ent_len >= new_ent_min_len) {
			new_ent = ent;
			new_ent->d_ino = ino;
			new_ent->d_off = *pos;
			new_ent->d_name_len = name_len;
			new_ent->d_type = type;
			memcpy(new_ent->d_name, name, name_len);
			return 0;
		}

		ent_min_len = align_up(20 + ent->d_name_len, 4);
		if (ent->d_ino > 0 &&
		    ent_len - ent_min_len >= new_ent_min_len) {
			ent->d_entry_len = ent_min_len;
			new_ent = (struct tmpfs_dir_entry *)((u8 *)ent +
							     ent_min_len);
			new_ent->d_entry_len = ent_len - ent_min_len;
			new_ent->d_ino = ino;
			new_ent->d_off = *pos + ent_min_len;
			new_ent->d_name_len = name_len;
			new_ent->d_type = type;
			memcpy(new_ent->d_name, name, name_len);
			return 0;
		}

		*pos += ent_len;
		ent = (struct tmpfs_dir_entry *)((u8 *)ent + ent_len);
		n -= ent_len;
	}

	return -ENOMEM;
}

static int tmpfs_dir_del_entry_from(struct tmpfs_dir_entry *entries,
				    unsigned int name_len, const char *name)
{
	struct tmpfs_dir_entry *curr = entries;
	struct tmpfs_dir_entry *prev = NULL;
	u16 n = PAGE_SIZE;
	u16 ent_len;

	while (n >= TMPFS_DIR_ENT_MIN_LEN) {
		ent_len = curr->d_entry_len;
		if (curr->d_ino > 0 && curr->d_name_len == name_len &&
		    !memcmp(curr->d_name, name, name_len)) {
			if (prev)
				prev->d_entry_len += ent_len;
			else {
				curr->d_ino = 0;
				curr->d_name_len = 0;
				curr->d_type = DT_UNKNOWN;
			}
			return 0;
		}

		prev = curr;
		n -= ent_len;
		curr = (struct tmpfs_dir_entry *)((u8 *)curr + ent_len);
	}

	return -ENOENT;
}

static u8 tmpfs_imode_to_dt(umode_t mode)
{
	if (S_ISLNK(mode))
		return DT_LNK;
	if (S_ISREG(mode))
		return DT_REG;
	if (S_ISDIR(mode))
		return DT_DIR;
	if (S_ISCHR(mode))
		return DT_CHR;
	if (S_ISBLK(mode))
		return DT_BLK;
	if (S_ISFIFO(mode))
		return DT_FIFO;
	if (S_ISSOCK(mode))
		return DT_SOCK;
	return DT_UNKNOWN;
}

static int tmpfs_dir_add_entry(struct tmpfs_inode *dir,
			       struct tmpfs_inode *entry, unsigned int name_len,
			       const char *name)
{
	struct page **pg, *new_pg;
	struct tmpfs_dir_entry *entries;
	u8 dt;
	s32 pos = 0;

	dt = tmpfs_imode_to_dt(entry->i_mode);
	if (dt == DT_UNKNOWN)
		return -EINVAL;

	pg = &dir->i_page;

again:
	for (; *pg; pg = &((*pg)->tmpfs_next)) {
		entries = (struct tmpfs_dir_entry *)page_to_virt(*pg);
		if (tmpfs_dir_add_entry_to(entries, entry->i_no, name, name_len,
					   dt, &pos) == 0)
			return 0;
	}

	new_pg = page_zalloc(0);
	if (!new_pg)
		return -ENOMEM;
	new_pg->tmpfs_next = NULL;
	*pg = new_pg;
	dir->i_size += PAGE_SIZE;
	entries = (struct tmpfs_dir_entry *)page_to_virt(new_pg);
	entries[0].d_ino = 0;
	goto again;
}

static int tmpfs_dir_del_entry(struct tmpfs_inode *dir, unsigned int name_len,
			       const char *name)
{
	struct page **pg;
	struct tmpfs_dir_entry *entries;

	pg = &dir->i_page;
	for (; *pg; pg = &((*pg)->tmpfs_next)) {
		entries = (struct tmpfs_dir_entry *)page_to_virt(*pg);
		if (tmpfs_dir_del_entry_from(entries, name_len, name) == 0)
			return 0;
	}

	return -ENOENT;
}

static struct tmpfs_inode *__tmpfs_dir_lookup(struct tmpfs_super_block *sb,
					      struct tmpfs_dir_entry *entries,
					      const char *name, u32 name_len)
{
	struct tmpfs_dir_entry *ent = entries;
	u16 n = PAGE_SIZE;

	while (n >= TMPFS_DIR_ENT_MIN_LEN) {
		if (ent->d_ino > 0 && ent->d_name_len == name_len &&
		    !memcmp(ent->d_name, name, name_len))
			return tmpfs_inode_get(sb, ent->d_ino);

		n -= ent->d_entry_len;
		ent = (struct tmpfs_dir_entry *)((u8 *)ent + ent->d_entry_len);
	}

	return NULL;
}

static struct tmpfs_inode *tmpfs_dir_lookup(struct tmpfs_super_block *sb,
					    struct tmpfs_inode *dir,
					    const char *name, u32 name_len)
{
	struct page *pg;
	struct tmpfs_dir_entry *entries;
	struct tmpfs_inode *inode;

	for (pg = dir->i_page; pg; pg = pg->tmpfs_next) {
		entries = (struct tmpfs_dir_entry *)page_to_virt(pg);
		inode = __tmpfs_dir_lookup(sb, entries, name, name_len);
		if (inode)
			return inode;
	}

	return NULL;
}

static void tmpfs_free_super(struct tmpfs_super_block *sb);

static umode_t tmpfs_root_mode(const void *data)
{
	const char *opts = data;
	unsigned int mode = 0755;

	if (!opts)
		return mode;
	if (strncmp(opts, "mode=", 5))
		return mode;

	opts += 5;
	if (*opts < '0' || *opts > '7')
		return mode;

	mode = 0;
	while (*opts >= '0' && *opts <= '7') {
		mode = (mode << 3) + (unsigned int)(*opts - '0');
		opts++;
	}
	if (*opts || mode > 07777)
		return 0755;

	return mode;
}

static struct tmpfs_super_block *tmpfs_alloc_super(umode_t root_mode)
{
	struct tmpfs_super_block *sb;
	struct tmpfs_inode *root_ip;
	int err;

	sb = kzalloc(sizeof(*sb));
	if (!sb)
		return NULL;
	sb->s_imap = page_zalloc(0);
	if (!sb->s_imap) {
		kfree(sb);
		return NULL;
	}
	sb->s_icnt = TMPFS_INODE_PER_PAGE;
	mutex_init(&sb->s_lock, "tmpfs_super_block.s_lock");

	root_ip = tmpfs_inode_alloc_dir(sb, root_mode, 0, 0);
	if (!root_ip) {
		tmpfs_free_super(sb);
		return NULL;
	}
	err = tmpfs_dir_add_entry(root_ip, root_ip, 2, "..");
	if (err) {
		tmpfs_free_super(sb);
		return NULL;
	}

	return sb;
}

static void tmpfs_free_super(struct tmpfs_super_block *sb)
{
	struct tmpfs_inode *imap;
	struct page *curr, *next;

	curr = sb->s_imap;
	while (curr) {
		next = curr->tmpfs_next;
		imap = (struct tmpfs_inode *)page_to_virt(curr);
		for (size_t i = 0; i < TMPFS_INODE_PER_PAGE; ++i) {
			if (imap[i].i_no == 0)
				continue;
			if (imap[i].i_mapping) {
				page_cache_destroy(imap[i].i_mapping);
				imap[i].i_mapping = NULL;
			}
			tmpfs_inode_free_data_pages(&imap[i]);
		}
		page_free(curr, 0);
		curr = next;
	}

	kfree(sb);
}

static int tmpfs_read_file_at(struct tmpfs_inode *inode, void *buf, size_t n,
			      off_t *pos, size_t *wcnt)
{
	size_t size, target, start;
	struct page *pg;
	u8 *data, *b;
	off_t off = *pos;

	if (off >= (off_t)inode->i_size) {
		if (wcnt)
			*wcnt = 0;
		return 0;
	}

	pg = tmpfs_inode_data_page_ro(inode, off);
	if (!pg)
		return -EIO;

	target = n;
	b = buf;
	while (1) {
		data = (u8 *)page_to_virt(pg);
		size = inode->i_size - off;
		start = off % PAGE_SIZE;
		if (size > PAGE_SIZE - start)
			size = PAGE_SIZE - start;
		if (size > n)
			size = n;
		memcpy(b, data + start, size);

		n -= size;
		off += size;
		pg = pg->tmpfs_next;

		if (n == 0 || !pg)
			break;
	}

	if (wcnt)
		*wcnt = target - n;
	*pos = off;

	return 0;
}

static int tmpfs_write_file_at(struct tmpfs_inode *ip, const void *buf,
			       size_t n, off_t *pos, size_t *rcnt)
{
	struct page *pg, *new_pg;
	size_t target = n, size, start;
	off_t off = *pos;
	u8 *data;
	const u8 *b = buf;
	int ret = 0;

	pg = tmpfs_inode_data_page(ip, off);
	if (!pg)
		return -ENOMEM;

	while (n > 0) {
		start = off % PAGE_SIZE;
		size = PAGE_SIZE - start;
		if (size > n)
			size = n;
		data = (u8 *)page_to_virt(pg);
		memcpy(data + start, b, size);
		n -= size;
		off += size;
		b += size;
		if (n == 0)
			break;
		if (!pg->tmpfs_next) {
			new_pg = page_alloc(0);
			if (!new_pg) {
				ret = -ENOMEM;
				break;
			}
			new_pg->tmpfs_next = NULL;
			pg->tmpfs_next = new_pg;
			pg = new_pg;
		} else {
			pg = pg->tmpfs_next;
		}
	}

	if (rcnt)
		*rcnt = target - n;
	*pos = off;

	return ret;
}

static void tmpfs_inode_attach_fops(struct inode *inode)
{
	if (S_ISCHR(inode->mode))
		inode->fops = &chrdev_fops;
	else if (S_ISBLK(inode->mode))
		inode->fops = &blkdev_fops;
	else if (S_ISDIR(inode->mode))
		inode->fops = &tmpfs_dir_fops;
	else
		inode->fops = &tmpfs_file_fops;
}

/*
 * Regular tmpfs files keep their data in the page cache and never write it
 * anywhere else.  A freshly allocated cache page is already zero-filled, so
 * read_page() has nothing to fetch.
 */
static int tmpfs_read_page(struct page_cache *mapping, struct cached_page *cp)
{
	(void)mapping;
	(void)cp;
	return 0;
}

static int tmpfs_write_page(struct page_cache *mapping, struct cached_page *cp)
{
	(void)mapping;
	(void)cp;
	return 0;
}

static const struct page_cache_ops tmpfs_page_cache_ops = {
	.read_page = tmpfs_read_page,
	.write_page = tmpfs_write_page,
	.no_reclaim = true,
};

static int tmpfs_init_new_inode(struct tmpfs_super_block *sb,
				struct inode *inode)
{
	struct tmpfs_inode *t_inode;
	int err;

	inode->ops = &tmpfs_iops;
	err = tmpfs_inode_read(sb, inode);
	if (err) {
		inode_fail_new(inode);
		return err;
	}
	t_inode = inode->private_data;
	if (S_ISREG(inode->mode)) {
		/*
		 * The page cache is the only store for regular-file data.
		 * Keep the mapping in the persistent tmpfs inode so it
		 * survives eviction of the VFS inode.
		 */
		if (!t_inode->i_mapping) {
			t_inode->i_mapping = page_cache_create(
				t_inode, &tmpfs_page_cache_ops);
			if (!t_inode->i_mapping) {
				inode_fail_new(inode);
				return -ENOMEM;
			}
		}
		inode->mapping = t_inode->i_mapping;
	}
	tmpfs_inode_attach_fops(inode);
	inode_unlock_new(inode);
	return 0;
}

int tmpfs_mount(struct mount_args *args, struct mount_result *result)
{
	struct super_block *sb;
	struct tmpfs_super_block *t_sb;
	struct inode *root_inode;
	struct dentry *root_dentry;

	sb = super_block_alloc(args->type);
	if (!sb)
		return -ENOMEM;

	sb->block_size = PAGE_SIZE;
	sb->magic = TMPFS_MAGIC;
	sb->flags = args->flags;
	sb->ops = &tmpfs_sops;
	sb->default_dops = &generic_dop;

	t_sb = tmpfs_alloc_super(tmpfs_root_mode(args->data));
	if (!t_sb) {
		super_block_free(sb);
		return -ENOMEM;
	}
	sb->private_data = t_sb;

	root_inode = inode_get_locked(sb, TMPFS_ROOT_INO);
	if (!root_inode) {
		tmpfs_free_super(t_sb);
		super_block_free(sb);
		return -ENOMEM;
	}
	if (tmpfs_init_new_inode(t_sb, root_inode)) {
		inode_put(root_inode);
		tmpfs_free_super(t_sb);
		super_block_free(sb);
		return -EIO;
	}

	root_dentry = dentry_make_root(root_inode);
	if (!root_dentry) {
		inode_put(root_inode);
		tmpfs_free_super(t_sb);
		super_block_free(sb);
		return -ENOMEM;
	}

	sb->root = dentry_get(root_dentry);

	spin_lock(&args->type->lock);
	list_add_tail(&sb->instance, &args->type->super_blocks);
	spin_unlock(&args->type->lock);

	result->root = root_dentry;
	result->sb = sb;

	return 0;
}

static int tmpfs_write_inode(struct inode *inode, int sync)
{
	(void)sync;

	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;

	mutex_lock(&t_sb->s_lock);
	t_inode->i_nlink = inode->nlink;
	t_inode->i_mode = inode->mode;
	t_inode->i_size = inode->size;
	t_inode->i_uid = inode->uid;
	t_inode->i_gid = inode->gid;
	tmpfs_vfs_times_to_inode(inode, t_inode);
	mutex_unlock(&t_sb->s_lock);

	return 0;
}

static void tmpfs_evict_inode(struct inode *inode)
{
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;

	mutex_lock(&t_sb->s_lock);
	if (inode->nlink > 0) {
		t_inode->i_nlink = inode->nlink;
		t_inode->i_mode = inode->mode;
		t_inode->i_size = inode->size;
		t_inode->i_uid = inode->uid;
		t_inode->i_gid = inode->gid;
		tmpfs_vfs_times_to_inode(inode, t_inode);
	} else {
		tmpfs_inode_free(t_sb, t_inode->i_no);
	}
	/*
	 * A live tmpfs inode keeps its page-cache mapping; the VFS must not
	 * destroy it with the inode.  Unlinked inodes dropped it above.
	 */
	inode->mapping = NULL;
	mutex_unlock(&t_sb->s_lock);
}

static void tmpfs_put_super(struct super_block *sb)
{
	struct tmpfs_super_block *t_sb = sb->private_data;
	struct file_system_type *type = sb->type;

	spin_lock(&type->lock);
	list_del(&sb->instance);
	spin_unlock(&type->lock);

	dentry_put(sb->root);
	sb->root = NULL;

	tmpfs_free_super(t_sb);
	sb->private_data = NULL;
}

static struct dentry *tmpfs_lookup(struct inode *dir, struct dentry *dentry,
				   unsigned int flags)
{
	(void)flags;

	struct inode *inode;
	struct tmpfs_inode *t_dir, *t_inode;
	struct tmpfs_super_block *t_sb;
	struct super_block *sb;
	u32 ino;

	t_dir = dir->private_data;
	sb = dir->sb;
	t_sb = sb->private_data;

	mutex_lock(&t_sb->s_lock);
	t_inode = tmpfs_dir_lookup(t_sb, t_dir, dentry->name.name,
				   dentry->name.len);
	if (!t_inode) {
		mutex_unlock(&t_sb->s_lock);
		return NULL;
	}
	ino = t_inode->i_no;
	mutex_unlock(&t_sb->s_lock);

	inode = inode_get_locked(sb, ino);
	if (!inode)
		return ERR_PTR(-ENOMEM);

	spin_lock(&inode->lock);
	bool is_new = (inode->state & I_NEW) != 0;
	spin_unlock(&inode->lock);
	if (is_new && tmpfs_init_new_inode(t_sb, inode)) {
		inode_put(inode);
		return ERR_PTR(-EIO);
	}

	return dentry_splice_alias(inode, dentry);
}

static int tmpfs_create(struct inode *dir, struct dentry *dentry, umode_t mode,
			bool excl)
{
	(void)excl;

	struct inode *inode;
	struct tmpfs_inode *t_new_inode, *t_dir;
	struct tmpfs_super_block *t_sb;
	struct super_block *sb;
	struct process_fsids ids = process_current_fsids();
	int err;

	t_dir = dir->private_data;
	sb = dir->sb;
	t_sb = sb->private_data;

	/*
	 * The negative check in do_openat() happens before the parent
	 * directory rwsem is taken, so another CPU may have created (or
	 * linked) the name in the meantime.  Revalidate under the directory
	 * lock and never add a second entry with the same name.
	 */
	if (dentry->inode)
		return -EEXIST;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_lookup(t_sb, t_dir, dentry->name.name,
			     dentry->name.len)) {
		mutex_unlock(&t_sb->s_lock);
		return -EEXIST;
	}
	mode |= S_IFREG;
	t_new_inode = tmpfs_inode_alloc(t_sb, mode, 0, ids.fsuid, ids.fsgid);
	if (!t_new_inode) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	err = tmpfs_dir_add_entry(t_dir, t_new_inode, dentry->name.len,
				  dentry->name.name);
	if (err) {
		tmpfs_inode_free(t_sb, t_new_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return err;
	}
	mutex_unlock(&t_sb->s_lock);

	inode = inode_get_locked(sb, t_new_inode->i_no);
	if (!inode) {
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_new_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	if (tmpfs_init_new_inode(t_sb, inode)) {
		inode_put(inode);
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_new_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return -EIO;
	}

	dentry_instantiate(dentry, inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static int tmpfs_link(struct dentry *old_dentry, struct inode *dir,
		      struct dentry *new_dentry)
{
	struct inode *old_inode;
	struct tmpfs_inode *t_dir, *t_old_inode;
	struct tmpfs_super_block *t_sb;
	int err;

	t_dir = dir->private_data;
	t_sb = dir->sb->private_data;
	old_inode = old_dentry->inode;
	t_old_inode = old_inode->private_data;
	if (S_ISDIR(old_inode->mode))
		return -EPERM;
	if (new_dentry->inode)
		return -EEXIST;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_lookup(t_sb, t_dir, new_dentry->name.name,
			     new_dentry->name.len)) {
		mutex_unlock(&t_sb->s_lock);
		return -EEXIST;
	}
	err = tmpfs_dir_add_entry(t_dir, t_old_inode, new_dentry->name.len,
				  new_dentry->name.name);
	if (err) {
		mutex_unlock(&t_sb->s_lock);
		return err;
	}
	++t_old_inode->i_nlink;
	++old_inode->nlink;
	mutex_unlock(&t_sb->s_lock);

	/*
	 * dentry_instantiate() takes ownership of one inode reference.
	 * The new dentry needs its own reference: the old dentry keeps the
	 * one it already owns, otherwise both dentries would eventually put
	 * the same reference.
	 */
	inode_get(old_inode);
	dentry_instantiate(new_dentry, old_inode);
	inode_touch_ctime(old_inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static int tmpfs_unlink(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode;
	struct tmpfs_inode *t_inode, *t_dir;
	struct tmpfs_super_block *t_sb;

	inode = dentry->inode;
	t_inode = inode->private_data;
	t_dir = dir->private_data;
	t_sb = dir->sb->private_data;
	if (S_ISDIR(inode->mode))
		return -EISDIR;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_del_entry(t_dir, dentry->name.len, dentry->name.name)) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOENT;
	}
	if (t_inode->i_nlink > 0)
		--t_inode->i_nlink;

	if (inode->nlink > 0)
		--inode->nlink;
	mutex_unlock(&t_sb->s_lock);

	inode_touch_ctime(inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static int tmpfs_symlink(struct inode *dir, struct dentry *dentry,
			 const char *symname)
{
	struct inode *inode;
	struct tmpfs_inode *t_inode, *t_dir;
	struct tmpfs_super_block *t_sb;
	struct process_fsids ids = process_current_fsids();
	off_t pos = 0;
	size_t len, wcnt;
	u32 ino;
	int err;

	if (!symname)
		return -EINVAL;

	t_dir = dir->private_data;
	t_sb = dir->sb->private_data;
	len = strlen(symname);

	if (dentry->inode)
		return -EEXIST;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_lookup(t_sb, t_dir, dentry->name.name,
			     dentry->name.len)) {
		mutex_unlock(&t_sb->s_lock);
		return -EEXIST;
	}

	t_inode = tmpfs_inode_alloc(t_sb, S_IFLNK | 0777, 0, ids.fsuid,
				    ids.fsgid);
	if (!t_inode) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}

	err = tmpfs_write_file_at(t_inode, symname, len, &pos, &wcnt);
	if (err || wcnt != len) {
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return err ? err : -EIO;
	}

	err = tmpfs_dir_add_entry(t_dir, t_inode, dentry->name.len,
				  dentry->name.name);
	if (err) {
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return err;
	}

	ino = t_inode->i_no;
	mutex_unlock(&t_sb->s_lock);

	inode = inode_get_locked(dir->sb, ino);
	if (!inode)
		goto rollback;
	if (tmpfs_init_new_inode(t_sb, inode)) {
		inode_put(inode);
		goto rollback;
	}
	dentry_instantiate(dentry, inode);
	inode_touch_mtime_ctime(dir);

	return 0;

rollback:
	mutex_lock(&t_sb->s_lock);
	(void)tmpfs_dir_del_entry(t_dir, dentry->name.len, dentry->name.name);
	tmpfs_inode_free(t_sb, ino);
	mutex_unlock(&t_sb->s_lock);
	return -ENOMEM;
}

static int tmpfs_readlink(struct dentry *dentry, char *buf, int bufsiz)
{
	struct inode *inode = dentry->inode;
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;
	off_t pos = 0;
	size_t rcnt = 0;
	int err;

	if (!S_ISLNK(inode->mode))
		return -EINVAL;
	if (bufsiz <= 0)
		return -EINVAL;

	mutex_lock(&t_sb->s_lock);
	err = tmpfs_read_file_at(t_inode, buf, (size_t)(bufsiz - 1), &pos,
				 &rcnt);
	mutex_unlock(&t_sb->s_lock);
	if (err)
		return err;

	buf[rcnt] = '\0';
	return (int)rcnt;
}

static int tmpfs_mkdir(struct inode *dir, struct dentry *dentry, umode_t mode)
{
	struct inode *inode;
	struct super_block *sb;
	struct tmpfs_inode *t_inode, *t_dir;
	struct tmpfs_super_block *t_sb;
	struct process_fsids ids = process_current_fsids();
	int err;

	t_dir = dir->private_data;
	sb = dir->sb;
	t_sb = sb->private_data;

	if (dentry->inode)
		return -EEXIST;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_lookup(t_sb, t_dir, dentry->name.name,
			     dentry->name.len)) {
		mutex_unlock(&t_sb->s_lock);
		return -EEXIST;
	}
	t_inode = tmpfs_inode_alloc_dir(t_sb, mode, ids.fsuid, ids.fsgid);
	if (!t_inode) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	tmpfs_dir_add_entry(t_inode, t_dir, 2, "..");
	err = tmpfs_dir_add_entry(t_dir, t_inode, dentry->name.len,
				  dentry->name.name);
	if (err) {
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return err;
	}
	++t_dir->i_nlink;
	++dir->nlink;
	mutex_unlock(&t_sb->s_lock);

	inode = inode_get_locked(sb, t_inode->i_no);
	if (!inode) {
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_inode->i_no);
		if (t_dir->i_nlink > 0)
			--t_dir->i_nlink;
		if (dir->nlink > 0)
			--dir->nlink;
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	if (tmpfs_init_new_inode(t_sb, inode)) {
		inode_put(inode);
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_inode->i_no);
		if (t_dir->i_nlink > 0)
			--t_dir->i_nlink;
		if (dir->nlink > 0)
			--dir->nlink;
		mutex_unlock(&t_sb->s_lock);
		return -EIO;
	}
	dentry_instantiate(dentry, inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static bool tmpfs_dir_is_empty(struct tmpfs_inode *dir)
{
	struct page *pg;
	struct tmpfs_dir_entry *ent;
	u16 n;

	for (pg = dir->i_page; pg; pg = pg->tmpfs_next) {
		ent = (struct tmpfs_dir_entry *)page_to_virt(pg);
		n = PAGE_SIZE;
		while (n >= TMPFS_DIR_ENT_MIN_LEN) {
			if (ent->d_ino > 0) {
				if (!(ent->d_name_len == 1 &&
				      ent->d_name[0] == '.') &&
				    !(ent->d_name_len == 2 &&
				      ent->d_name[0] == '.' &&
				      ent->d_name[1] == '.'))
					return false;
			}
			n -= ent->d_entry_len;
			ent = (struct tmpfs_dir_entry *)((u8 *)ent +
							 ent->d_entry_len);
		}
	}

	return true;
}

static int tmpfs_rmdir(struct inode *dir, struct dentry *dentry)
{
	struct inode *inode;
	struct tmpfs_inode *t_dir, *t_inode;
	struct tmpfs_super_block *t_sb;
	int err;

	t_dir = dir->private_data;
	inode = dentry->inode;
	t_inode = inode->private_data;
	t_sb = dir->sb->private_data;
	if (!S_ISDIR(inode->mode))
		return -ENOTDIR;

	mutex_lock(&t_sb->s_lock);
	if (!tmpfs_dir_is_empty(t_inode)) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOTEMPTY;
	}

	err = tmpfs_dir_del_entry(t_dir, dentry->name.len, dentry->name.name);
	if (err) {
		mutex_unlock(&t_sb->s_lock);

		return err;
	}

	t_inode->i_nlink = 0;
	--t_dir->i_nlink;
	--dir->nlink;

	mutex_unlock(&t_sb->s_lock);

	inode_touch_ctime(inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static int tmpfs_rename(struct inode *old_dir, struct dentry *old_dentry,
			struct inode *new_dir, struct dentry *new_dentry,
			unsigned int flags)
{
	(void)old_dir;
	(void)old_dentry;
	(void)new_dir;
	(void)new_dentry;
	(void)flags;
	return -EOPNOTSUPP;
}

static int tmpfs_mknod(struct inode *dir, struct dentry *dentry, umode_t mode,
		       dev_t dev)
{
	struct inode *inode;
	struct tmpfs_inode *t_inode, *t_dir;
	struct tmpfs_super_block *t_sb;
	struct process_fsids ids = process_current_fsids();
	int err;

	t_dir = dir->private_data;
	t_sb = dir->sb->private_data;

	if (dentry->inode)
		return -EEXIST;

	mutex_lock(&t_sb->s_lock);
	if (tmpfs_dir_lookup(t_sb, t_dir, dentry->name.name,
			     dentry->name.len)) {
		mutex_unlock(&t_sb->s_lock);
		return -EEXIST;
	}

	t_inode = tmpfs_inode_alloc(t_sb, mode, dev, ids.fsuid, ids.fsgid);
	if (!t_inode) {
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	err = tmpfs_dir_add_entry(t_dir, t_inode, dentry->name.len,
				  dentry->name.name);
	if (err) {
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return err;
	}
	mutex_unlock(&t_sb->s_lock);

	inode = inode_get_locked(dir->sb, t_inode->i_no);
	if (!inode) {
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return -ENOMEM;
	}
	if (tmpfs_init_new_inode(t_sb, inode)) {
		inode_put(inode);
		mutex_lock(&t_sb->s_lock);
		(void)tmpfs_dir_del_entry(t_dir, dentry->name.len,
					  dentry->name.name);
		tmpfs_inode_free(t_sb, t_inode->i_no);
		mutex_unlock(&t_sb->s_lock);
		return -EIO;
	}
	dentry_instantiate(dentry, inode);
	inode_touch_mtime_ctime(dir);

	return 0;
}

static int tmpfs_getattr(struct inode *inode, struct kstat *stat, u32 mask,
			 unsigned int flags)
{
	(void)flags;
	(void)mask;

	memset(stat, 0, sizeof(*stat));
	stat->ino = inode->ino;
	stat->mode = inode->mode;
	stat->nlink = inode->nlink;
	stat->uid = inode->uid;
	stat->gid = inode->gid;
	stat->rdev = inode->rdev;
	stat->size = inode->size;
	stat->blksize = PAGE_SIZE;
	stat->blocks = (inode->size + 511) / 512;
	inode_times_to_kstat(inode, stat);
	return 0;
}

static int tmpfs_setattr(struct dentry *dentry, struct iattr *attr)
{
	struct inode *inode = dentry->inode;
	struct tmpfs_inode *t_inode;
	struct tmpfs_super_block *t_sb;
	struct page *pg, *prev, *next;
	u32 first_free;
	int err = 0;

	if (!inode || !inode->private_data)
		return -EINVAL;

	t_inode = inode->private_data;
	t_sb = inode->sb->private_data;

	down_write(&inode->rwsem);
	mutex_lock(&t_sb->s_lock);

	if (attr->valid & ATTR_SIZE) {
		if (attr->size < 0) {
			err = -EINVAL;
			goto out;
		}
		if (!S_ISREG(inode->mode)) {
			err = S_ISDIR(inode->mode) ? -EISDIR : -EINVAL;
			goto out;
		}

		if (inode->mapping) {
			err = truncate_inode_pages(inode->mapping, attr->size);
			if (err)
				goto out;
		} else if ((u64)attr->size < t_inode->i_size) {
			/*
			 * Keep the page that contains the new EOF (it may need
			 * its tail zeroed), free everything after it.
			 */
			first_free = (u32)(((u64)attr->size + PAGE_SIZE - 1) /
					   PAGE_SIZE);

			pg = t_inode->i_page;
			prev = NULL;
			for (u32 i = 0; pg && i < first_free; ++i) {
				prev = pg;
				pg = pg->tmpfs_next;
			}
			while (pg) {
				next = pg->tmpfs_next;
				page_free(pg, 0);
				pg = next;
			}
			if (prev)
				prev->tmpfs_next = NULL;
			else
				t_inode->i_page = NULL;

			if (attr->size % PAGE_SIZE) {
				struct page *last = tmpfs_inode_data_page_ro(
					t_inode, attr->size);

				if (last)
					memset((u8 *)page_to_virt(last) +
						       (attr->size % PAGE_SIZE),
					       0,
					       PAGE_SIZE - (attr->size %
							    PAGE_SIZE));
			}
		}

		t_inode->i_size = (u32)attr->size;
		inode->size = attr->size;
		tmpfs_stamp_times(t_inode);
		tmpfs_inode_times_to_vfs(t_inode, inode);
	}

	if (attr->valid & ATTR_MODE) {
		inode->mode = (inode->mode & S_IFMT) | (attr->mode & 07777);
		t_inode->i_mode = inode->mode;
		inode_touch_ctime(inode);
	}

	if (attr->valid & (ATTR_UID | ATTR_GID)) {
		if (attr->valid & ATTR_UID)
			inode->uid = attr->uid;
		if (attr->valid & ATTR_GID)
			inode->gid = attr->gid;
		inode->mode &= ~(S_ISUID | S_ISGID);
		t_inode->i_uid = inode->uid;
		t_inode->i_gid = inode->gid;
		t_inode->i_mode = inode->mode;
		inode_touch_ctime(inode);
	}

	if (attr->valid & (ATTR_ATIME | ATTR_MTIME | ATTR_CTIME)) {
		inode_times_set(
			inode, (attr->valid & ATTR_ATIME) ? &attr->atime : NULL,
			(attr->valid & ATTR_MTIME) ? &attr->mtime : NULL);
		inode_touch_ctime(inode);
		tmpfs_vfs_times_to_inode(inode, t_inode);
	}

out:
	mutex_unlock(&t_sb->s_lock);
	up_write(&inode->rwsem);
	return err;
}

static int tmpfs_file_open(struct inode *inode, struct file *file)
{
	(void)file;
	if (S_ISREG(inode->mode) || S_ISLNK(inode->mode))
		return 0;
	return -EINVAL;
}

static ssize_t tmpfs_file_read(struct file *file, char *buf, size_t size,
			       loff_t *pos)
{
	struct inode *inode = file->inode;
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;
	int err = 0;
	size_t rcnt = 0;

	if (S_ISREG(inode->mode))
		return generic_file_read(file, buf, size, pos);

	down_read(&inode->rwsem);

	mutex_lock(&t_sb->s_lock);
	err = tmpfs_read_file_at(t_inode, buf, size, pos, &rcnt);
	mutex_unlock(&t_sb->s_lock);

	if (err) {
		up_read(&inode->rwsem);
		return err;
	}

	up_read(&inode->rwsem);

	return rcnt;
}

static ssize_t tmpfs_file_write(struct file *file, const char *buf, size_t size,
				loff_t *pos)
{
	struct inode *inode = file->inode;
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;
	int err = 0;
	size_t wcnt = 0;

	if (S_ISREG(inode->mode)) {
		ssize_t ret = generic_file_write(file, buf, size, pos);

		if (ret > 0) {
			mutex_lock(&t_sb->s_lock);
			t_inode->i_size = (u32)inode->size;
			tmpfs_vfs_times_to_inode(inode, t_inode);
			mutex_unlock(&t_sb->s_lock);
		}
		return ret;
	}

	loff_t old_pos = *pos;

	down_write(&inode->rwsem);

	mutex_lock(&t_sb->s_lock);
	err = tmpfs_write_file_at(t_inode, buf, size, pos, &wcnt);
	mutex_unlock(&t_sb->s_lock);

	if (err) {
		up_write(&inode->rwsem);
		return err;
	}

	if (old_pos + (loff_t)wcnt > inode->size)
		inode->size = old_pos + (loff_t)wcnt;

	inode_touch_mtime(inode);
	mutex_lock(&t_sb->s_lock);
	t_inode->i_size = (u32)inode->size;
	tmpfs_vfs_times_to_inode(inode, t_inode);
	mutex_unlock(&t_sb->s_lock);

	up_write(&inode->rwsem);

	return wcnt;
}

static loff_t tmpfs_file_llseek(struct file *file, loff_t offset, int whence)
{
	struct inode *inode = file->inode;
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;
	int err = 0;
	loff_t new_pos = 0;

	if (whence == SEEK_SET)
		new_pos = offset;
	else if (whence == SEEK_CUR)
		new_pos = file->pos + offset;
	else if (whence == SEEK_END)
		new_pos = t_inode->i_size + offset;
	else
		return -EINVAL;

	if (new_pos < 0)
		return -EINVAL;

	mutex_lock(&t_sb->s_lock);
	mutex_unlock(&t_sb->s_lock);
	if (err)
		return err;

	return new_pos;
}

static int tmpfs_file_iterate_shared(struct file *file,
				     struct dir_iterator *ctx)
{
	(void)file;
	(void)ctx;
	return -ENOTDIR;
}

static int tmpfs_file_fsync(struct file *file, loff_t start, loff_t end,
			    int datasync)
{
	(void)file;
	(void)start;
	(void)end;
	(void)datasync;
	return 0;
}

static int tmpfs_file_flush(struct file *file)
{
	(void)file;
	return 0;
}

static long tmpfs_file_ioctl(struct file *file, unsigned int cmd,
			     unsigned long arg)
{
	(void)file;
	(void)cmd;
	(void)arg;
	return 0;
}

static int tmpfs_dir_open(struct inode *inode, struct file *file)
{
	(void)inode;
	(void)file;
	return 0;
}

static ssize_t tmpfs_dir_read(struct file *file, char *buf, size_t size,
			      loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)size;
	(void)pos;
	return -EISDIR;
}

static ssize_t tmpfs_dir_write(struct file *file, const char *buf, size_t size,
			       loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)size;
	(void)pos;
	return -EISDIR;
}

static loff_t tmpfs_dir_llseek(struct file *file, loff_t offset, int whence)
{
	loff_t new_pos = 0;

	if (whence == SEEK_SET)
		new_pos = offset;
	else if (whence == SEEK_CUR)
		new_pos = file->pos + offset;
	else
		return -EINVAL;

	if (new_pos < 0)
		return -EINVAL;
	return new_pos;
}

static int tmpfs_dir_iterate_shared(struct file *file, struct dir_iterator *ctx)
{
	struct inode *inode = file->inode;
	struct tmpfs_inode *t_inode = inode->private_data;
	struct tmpfs_super_block *t_sb = inode->sb->private_data;
	struct page *pg;
	struct tmpfs_dir_entry *ent;
	u16 n;
	loff_t remaining;

	mutex_lock(&t_sb->s_lock);
	remaining = ctx->pos;
	for (pg = t_inode->i_page; pg && remaining >= PAGE_SIZE;
	     pg = pg->tmpfs_next)
		remaining -= PAGE_SIZE;

	for (; pg; pg = pg->tmpfs_next) {
		ent = (struct tmpfs_dir_entry *)page_to_virt(pg);
		n = PAGE_SIZE;
		while (n >= TMPFS_DIR_ENT_MIN_LEN) {
			if (remaining > 0) {
				remaining -= ent->d_entry_len;
				ctx->pos += ent->d_entry_len;
				n -= ent->d_entry_len;
				ent = (struct tmpfs_dir_entry
					       *)((u8 *)ent + ent->d_entry_len);
				continue;
			}
			if (ent->d_ino > 0 &&
			    !ctx->actor(ctx, ent->d_name, ent->d_name_len,
					ent->d_off, ent->d_ino, ent->d_type)) {
				mutex_unlock(&t_sb->s_lock);
				return 0;
			}
			ctx->pos += ent->d_entry_len;
			n -= ent->d_entry_len;
			ent = (struct tmpfs_dir_entry *)((u8 *)ent +
							 ent->d_entry_len);
		}
	}
	mutex_unlock(&t_sb->s_lock);

	return 0;
}

static int tmpfs_dir_fsync(struct file *file, loff_t start, loff_t end,
			   int datasync)
{
	(void)file;
	(void)start;
	(void)end;
	(void)datasync;
	return 0;
}

static int tmpfs_dir_flush(struct file *file)
{
	(void)file;
	return 0;
}

static long tmpfs_dir_ioctl(struct file *file, unsigned int cmd,
			    unsigned long arg)
{
	(void)file;
	(void)cmd;
	(void)arg;
	return 0;
}

struct file_system_type tmpfs_fs_type = {
	.name = "tmpfs",
	.mount = tmpfs_mount,
	.lock = SPINLOCK_INITIALIZER("tmpfs_fs_lock"),
	.super_blocks = LIST_INITIALIZER(tmpfs_fs_type.super_blocks),
	.list = LIST_INITIALIZER(tmpfs_fs_type.list),
};

const struct super_block_ops tmpfs_sops = {
	.write_inode = tmpfs_write_inode,
	.evict_inode = tmpfs_evict_inode,
	.put_super = tmpfs_put_super,
};

const struct inode_ops tmpfs_iops = {
	.lookup = tmpfs_lookup,
	.create = tmpfs_create,
	.link = tmpfs_link,
	.unlink = tmpfs_unlink,
	.symlink = tmpfs_symlink,
	.readlink = tmpfs_readlink,
	.mkdir = tmpfs_mkdir,
	.rmdir = tmpfs_rmdir,
	.rename = tmpfs_rename,
	.mknod = tmpfs_mknod,
	.getattr = tmpfs_getattr,
	.setattr = tmpfs_setattr,
};

const struct file_ops tmpfs_file_fops = {
	.open = tmpfs_file_open,
	.read = tmpfs_file_read,
	.write = tmpfs_file_write,
	.llseek = tmpfs_file_llseek,
	.iterate_shared = tmpfs_file_iterate_shared,
	.fsync = tmpfs_file_fsync,
	.flush = tmpfs_file_flush,
	.ioctl = tmpfs_file_ioctl,
};

const struct file_ops tmpfs_dir_fops = {
	.open = tmpfs_dir_open,
	.read = tmpfs_dir_read,
	.write = tmpfs_dir_write,
	.llseek = tmpfs_dir_llseek,
	.iterate_shared = tmpfs_dir_iterate_shared,
	.fsync = tmpfs_dir_fsync,
	.flush = tmpfs_dir_flush,
	.ioctl = tmpfs_dir_ioctl,
};
