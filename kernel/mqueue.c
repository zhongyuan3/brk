#include <brk/error.h>
#include <brk/fdtable.h>
#include <brk/fs.h>
#include <brk/kmalloc.h>
#include <brk/ktime.h>
#include <brk/list.h>
#include <brk/mqueue.h>
#include <brk/mutex.h>
#include <brk/permission.h>
#include <brk/process.h>
#include <brk/refcnt.h>
#include <brk/spinlock.h>
#include <brk/string.h>
#include <brk/syscall.h>
#include <brk/task.h>
#include <brk/timekeeper.h>
#include <brk/uaccess.h>
#include <brk/wait.h>
#include <stdbool.h>
#include <stdint.h>
#include <uapi/errno.h>
#include <uapi/fcntl.h>
#include <uapi/mqueue.h>
#include <uapi/poll.h>
#include <uapi/time.h>

#define MQUEUE_HASH_BITS 6
#define MQUEUE_HASH_SIZE (1 << MQUEUE_HASH_BITS)

#define MQUEUE_DEFAULT_MAXMSG 10
#define MQUEUE_DEFAULT_MSGSIZE 8192
#define MQUEUE_MAX_MAXMSG 64
#define MQUEUE_MAX_MSGSIZE 8192
#define MQUEUE_MAX_QUEUES 128
#define MQUEUE_MAX_BYTES (1024 * 1024)

struct mqueue_msg {
	struct list_head link;
	unsigned int prio;
	size_t len;
	u8 data[];
};

struct mqueue {
	struct hlist_node hash;
	char *name;
	refcnt_t refs;
	spinlock_t lock;
	struct list_head msgs;
	unsigned int curmsgs;
	unsigned int maxmsg;
	unsigned int msgsize;
	umode_t mode;
	kuid_t uid;
	kgid_t gid;
	bool unlinked;
	wait_queue_head_t rwait;
	wait_queue_head_t wwait;
};

struct mqueue_file {
	struct mqueue *mq;
	bool nonblock;
};

static struct hlist_head mqueue_hash[MQUEUE_HASH_SIZE];
static mutex_t mqueue_registry_lock;
static unsigned int mqueue_count;

static const struct file_ops mqueue_fops;

static unsigned int mqueue_hash_name(const char *name)
{
	unsigned int h = 2166136261u;

	for (; *name; name++) {
		h ^= (unsigned char)*name;
		h *= 16777619u;
	}
	return h & (MQUEUE_HASH_SIZE - 1);
}

/* Registry lock must be held. */
static struct mqueue *mqueue_lookup(const char *name)
{
	struct mqueue *mq;
	struct hlist_head *head = &mqueue_hash[mqueue_hash_name(name)];

	hlist_for_each_entry(mq, head, hash) {
		if (!strcmp(mq->name, name))
			return mq;
	}
	return NULL;
}

static void mqueue_get(struct mqueue *mq)
{
	refcnt_inc(&mq->refs);
}

static void mqueue_put(struct mqueue *mq)
{
	struct mqueue_msg *msg;

	if (!mq)
		return;
	if (refcnt_dec_fetch(&mq->refs) > 0)
		return;

	while (!list_empty(&mq->msgs)) {
		msg = list_first_entry(&mq->msgs, struct mqueue_msg, link);
		list_del(&msg->link);
		kfree(msg);
	}
	kfree(mq->name);
	kfree(mq);
}

static int mqueue_permission(const struct mqueue *mq, int mask)
{
	struct process *process = current_process();
	umode_t mode = mq->mode;
	umode_t perm;
	kuid_t fsuid;
	kgid_t fsgid;
	bool in_group = false;
	irqstate_t flags;

	if (!mask)
		return 0;
	if (capable(CAP_DAC_OVERRIDE))
		return 0;

	flags = spin_lock_irqsave(&process->cred_lock);
	fsuid = process->cred.fsuid;
	fsgid = process->cred.fsgid;
	for (int i = 0; i < process->cred.ngroups; i++) {
		if (process->cred.groups[i] == mq->gid) {
			in_group = true;
			break;
		}
	}
	spin_unlock_irqrestore(&process->cred_lock, flags);

	if (mq->uid == fsuid)
		perm = (mode >> 6) & 7;
	else if (mq->gid == fsgid || in_group)
		perm = (mode >> 3) & 7;
	else
		perm = mode & 7;

	return (perm & (umode_t)mask) == (umode_t)mask ? 0 : -EACCES;
}

static int mqueue_copy_name(const char *uname, char *name)
{
	size_t i;

	if (!uname)
		return -EFAULT;

	for (i = 0; i <= MQUEUE_NAME_MAX; i++) {
		char c;

		if (copy_from_user(&c, uname + i, 1))
			return -EFAULT;
		if (!c) {
			if (i == 0)
				return -EINVAL;
			name[i] = '\0';
			break;
		}
		name[i] = c;
	}
	if (i > MQUEUE_NAME_MAX)
		return -ENAMETOOLONG;

	if (name[0] != '/' || name[1] == '\0')
		return -EINVAL;
	for (i = 1; name[i]; i++) {
		if (name[i] == '/')
			return -EINVAL;
	}
	return 0;
}

static struct mqueue *mqueue_create(const char *name, unsigned int maxmsg,
				    unsigned int msgsize, umode_t mode,
				    kuid_t uid, kgid_t gid)
{
	struct mqueue *mq;
	size_t len = strlen(name);

	mq = kzalloc(sizeof(*mq));
	if (!mq)
		return NULL;
	mq->name = kmalloc(len + 1);
	if (!mq->name) {
		kfree(mq);
		return NULL;
	}
	memcpy(mq->name, name, len + 1);

	refcnt_init(&mq->refs, 1);
	spinlock_init(&mq->lock, "mqueue.lock");
	list_init(&mq->msgs);
	mq->maxmsg = maxmsg;
	mq->msgsize = msgsize;
	mq->mode = mode;
	mq->uid = uid;
	mq->gid = gid;
	wait_queue_init(&mq->rwait, &mq->lock, "mqueue.rwait");
	wait_queue_init(&mq->wwait, &mq->lock, "mqueue.wwait");
	hlist_add_head(&mq->hash, &mqueue_hash[mqueue_hash_name(name)]);
	mqueue_count++;
	return mq;
}

static int mqueue_validate_attr(const struct __brk_mq_attr *attr,
				unsigned int *maxmsg, unsigned int *msgsize)
{
	s64 max = attr->mq_maxmsg;
	s64 size = attr->mq_msgsize;

	if (max == 0)
		max = MQUEUE_DEFAULT_MAXMSG;
	if (size == 0)
		size = MQUEUE_DEFAULT_MSGSIZE;
	if (max < 0 || size < 0)
		return -EINVAL;
	if (max > MQUEUE_MAX_MAXMSG || size > MQUEUE_MAX_MSGSIZE)
		return -EINVAL;
	if ((u64)max * (u64)size > MQUEUE_MAX_BYTES)
		return -EINVAL;

	*maxmsg = (unsigned int)max;
	*msgsize = (unsigned int)size;
	return 0;
}

static int mqueue_timeout(const struct __brk_timespec *utime, bool *timed,
			  u64 *deadline)
{
	struct __brk_timespec ts;
	ktime_t now;
	ktime_t abs;
	u64 rel;

	if (!utime) {
		*timed = false;
		return 0;
	}
	if (copy_from_user(&ts, utime, sizeof(ts)))
		return -EFAULT;
	if (ts.tv_sec < 0 || ts.tv_nsec < 0 ||
	    ts.tv_nsec >= (__brk_long_t)NS_PER_SEC)
		return -EINVAL;

	now = ktime_realtime();
	abs = ktime_from_timespec(&ts);
	rel = abs > now ? (u64)(abs - now) : 0;
	*deadline = ktime_get_mono_ns() + rel;
	*timed = true;
	return 0;
}

static void mqueue_insert(struct mqueue *mq, struct mqueue_msg *msg)
{
	struct mqueue_msg *cur;
	struct list_head *before = &mq->msgs;

	list_for_each_entry(cur, &mq->msgs, link) {
		if (msg->prio > cur->prio) {
			before = &cur->link;
			break;
		}
	}
	list_add_tail(&msg->link, before);
	mq->curmsgs++;
}

static long mqueue_send(struct file *file, const char *umsg, size_t len,
			unsigned int prio, const struct __brk_timespec *utime)
{
	struct mqueue_file *mf = file->private_data;
	struct mqueue *mq = mf->mq;
	struct mqueue_msg *msg;
	u64 deadline = 0;
	bool timed;
	int ret;

	if (!(file->mode & FMODE_WRITE))
		return -EBADF;
	if (len > mq->msgsize)
		return -EMSGSIZE;
	if (prio >= MQ_PRIO_MAX)
		return -EINVAL;
	if (len && !user_range_ok((user_addr_t)(uintptr_t)umsg, len))
		return -EFAULT;

	ret = mqueue_timeout(utime, &timed, &deadline);
	if (ret)
		return ret;

	msg = kmalloc(sizeof(*msg) + len);
	if (!msg)
		return -ENOMEM;
	msg->prio = prio;
	msg->len = len;
	if (len && copy_from_user(msg->data, umsg, len)) {
		kfree(msg);
		return -EFAULT;
	}

	for (;;) {
		spin_lock(&mq->lock);
		if (mq->curmsgs < mq->maxmsg) {
			mqueue_insert(mq, msg);
			spin_unlock(&mq->lock);
			wake_up(&mq->rwait);
			return 0;
		}
		spin_unlock(&mq->lock);

		if (mf->nonblock) {
			kfree(msg);
			return -EAGAIN;
		}
		if (timed) {
			u64 now = ktime_get_mono_ns();

			if ((s64)(now - deadline) >= 0) {
				kfree(msg);
				return -ETIMEDOUT;
			}
			ret = wait_event_interruptible_timeout_locked(
				&mq->wwait, &mq->lock, mq->curmsgs < mq->maxmsg,
				(ktime_t)(deadline - now));
		} else {
			ret = wait_event_interruptible_locked(
				&mq->wwait, &mq->lock,
				mq->curmsgs < mq->maxmsg);
		}
		if (ret < 0) {
			kfree(msg);
			return ret;
		}
	}
}

static long mqueue_receive(struct file *file, char *umsg, size_t len,
			   unsigned int *uprio,
			   const struct __brk_timespec *utime)
{
	struct mqueue_file *mf = file->private_data;
	struct mqueue *mq = mf->mq;
	struct mqueue_msg *msg;
	u64 deadline = 0;
	bool timed;
	int ret;

	if (!(file->mode & FMODE_READ))
		return -EBADF;
	if (len < mq->msgsize)
		return -EMSGSIZE;
	if (len && !user_range_ok((user_addr_t)(uintptr_t)umsg, len))
		return -EFAULT;
	if (uprio &&
	    !user_range_ok((user_addr_t)(uintptr_t)uprio, sizeof(*uprio)))
		return -EFAULT;

	ret = mqueue_timeout(utime, &timed, &deadline);
	if (ret)
		return ret;

	for (;;) {
		spin_lock(&mq->lock);
		if (!list_empty(&mq->msgs)) {
			msg = list_first_entry(&mq->msgs, struct mqueue_msg,
					       link);
			list_del(&msg->link);
			mq->curmsgs--;
			spin_unlock(&mq->lock);
			wake_up(&mq->wwait);
			break;
		}
		spin_unlock(&mq->lock);

		if (mf->nonblock)
			return -EAGAIN;
		if (timed) {
			u64 now = ktime_get_mono_ns();

			if ((s64)(now - deadline) >= 0)
				return -ETIMEDOUT;
			ret = wait_event_interruptible_timeout_locked(
				&mq->rwait, &mq->lock, !list_empty(&mq->msgs),
				(ktime_t)(deadline - now));
		} else {
			ret = wait_event_interruptible_locked(
				&mq->rwait, &mq->lock, !list_empty(&mq->msgs));
		}
		if (ret < 0)
			return ret;
	}

	if (copy_to_user(umsg, msg->data, msg->len)) {
		kfree(msg);
		return -EFAULT;
	}
	if (uprio) {
		unsigned int prio = msg->prio;

		if (copy_to_user(uprio, &prio, sizeof(prio))) {
			kfree(msg);
			return -EFAULT;
		}
	}

	ret = (int)msg->len;
	kfree(msg);
	return ret;
}

static int mqueue_getattr(struct mqueue_file *mf, struct __brk_mq_attr *uattr)
{
	struct mqueue *mq = mf->mq;
	struct __brk_mq_attr attr;

	if (!uattr)
		return -EFAULT;

	spin_lock(&mq->lock);
	attr.mq_flags = mf->nonblock ? O_NONBLOCK : 0;
	attr.mq_maxmsg = mq->maxmsg;
	attr.mq_msgsize = mq->msgsize;
	attr.mq_curmsgs = mq->curmsgs;
	spin_unlock(&mq->lock);

	if (copy_to_user(uattr, &attr, sizeof(attr)))
		return -EFAULT;
	return 0;
}

static int mqueue_setattr(struct mqueue_file *mf,
			  const struct __brk_mq_attr *unew,
			  struct __brk_mq_attr *uold)
{
	struct mqueue *mq = mf->mq;
	struct __brk_mq_attr newattr;

	if (!unew)
		return -EFAULT;
	if (copy_from_user(&newattr, unew, sizeof(newattr)))
		return -EFAULT;

	if (uold) {
		struct __brk_mq_attr old;

		spin_lock(&mq->lock);
		old.mq_flags = mf->nonblock ? O_NONBLOCK : 0;
		old.mq_maxmsg = mq->maxmsg;
		old.mq_msgsize = mq->msgsize;
		old.mq_curmsgs = mq->curmsgs;
		spin_unlock(&mq->lock);
		if (copy_to_user(uold, &old, sizeof(old)))
			return -EFAULT;
	}

	mf->nonblock = (newattr.mq_flags & O_NONBLOCK) != 0;
	return 0;
}

static int mqueue_release(struct inode *inode, struct file *file)
{
	struct mqueue_file *mf = file->private_data;

	(void)inode;
	if (mf) {
		mqueue_put(mf->mq);
		kfree(mf);
		file->private_data = NULL;
	}
	return 0;
}

static ssize_t mqueue_read(struct file *file, char *buf, size_t size,
			   loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)size;
	(void)pos;
	return -EINVAL;
}

static ssize_t mqueue_write(struct file *file, const char *buf, size_t size,
			    loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)size;
	(void)pos;
	return -EINVAL;
}

static loff_t mqueue_llseek(struct file *file, loff_t offset, int whence)
{
	(void)file;
	(void)offset;
	(void)whence;
	return -ESPIPE;
}

static unsigned int mqueue_poll(struct file *file, unsigned int events)
{
	struct mqueue_file *mf = file->private_data;
	struct mqueue *mq = mf->mq;
	unsigned int revents = 0;

	(void)events;
	spin_lock(&mq->lock);
	if ((file->mode & FMODE_READ) && mq->curmsgs > 0)
		revents |= POLLIN | POLLRDNORM;
	if ((file->mode & FMODE_WRITE) && mq->curmsgs < mq->maxmsg)
		revents |= POLLOUT | POLLWRNORM;
	spin_unlock(&mq->lock);
	return revents;
}

static const struct file_ops mqueue_fops = {
	.release = mqueue_release,
	.read = mqueue_read,
	.write = mqueue_write,
	.llseek = mqueue_llseek,
	.poll = mqueue_poll,
};

static long mqueue_open(const char *uname, int oflag, umode_t mode,
			const struct __brk_mq_attr *uattr)
{
	char name[MQUEUE_NAME_MAX + 1];
	struct __brk_mq_attr attr;
	struct mqueue *mq = NULL;
	struct mqueue_file *mf;
	struct file *file;
	unsigned int maxmsg = 0;
	unsigned int msgsize = 0;
	bool got_ref = false;
	int acc;
	int err;
	int fd;

	if (oflag & ~(O_ACCMODE | O_CREAT | O_EXCL | O_NONBLOCK | O_CLOEXEC))
		return -EINVAL;
	acc = oflag & O_ACCMODE;
	if (acc == O_ACCMODE)
		return -EINVAL;
	if ((oflag & O_EXCL) && !(oflag & O_CREAT))
		return -EINVAL;

	err = mqueue_copy_name(uname, name);
	if (err)
		return err;

	memset(&attr, 0, sizeof(attr));
	if ((oflag & O_CREAT) && uattr) {
		if (copy_from_user(&attr, uattr, sizeof(attr)))
			return -EFAULT;
	}

	mutex_lock(&mqueue_registry_lock);
	mq = mqueue_lookup(name);
	if (mq) {
		int mask = 0;

		if ((oflag & O_CREAT) && (oflag & O_EXCL)) {
			err = -EEXIST;
			goto out;
		}
		if (acc != O_WRONLY)
			mask |= MAY_READ;
		if (acc != O_RDONLY)
			mask |= MAY_WRITE;
		err = mqueue_permission(mq, mask);
		if (err)
			goto out;
		mqueue_get(mq);
		got_ref = true;
	} else {
		umode_t cmode;
		kuid_t uid;
		kgid_t gid;

		if (!(oflag & O_CREAT)) {
			err = -ENOENT;
			goto out;
		}
		err = mqueue_validate_attr(&attr, &maxmsg, &msgsize);
		if (err)
			goto out;
		if (mqueue_count >= MQUEUE_MAX_QUEUES) {
			err = -ENOSPC;
			goto out;
		}

		cmode = mode & 0777 & ~process_get_umask(current_process());
		process_get_fsids(current_process(), &uid, &gid);
		mq = mqueue_create(name, maxmsg, msgsize, cmode, uid, gid);
		if (!mq) {
			err = -ENOMEM;
			goto out;
		}
		mqueue_get(mq);
		got_ref = true;
	}
out:
	mutex_unlock(&mqueue_registry_lock);
	if (err) {
		if (got_ref)
			mqueue_put(mq);
		return err;
	}

	mf = kzalloc(sizeof(*mf));
	if (!mf) {
		mqueue_put(mq);
		return -ENOMEM;
	}
	mf->mq = mq;
	mf->nonblock = (oflag & O_NONBLOCK) != 0;

	file = file_alloc_anon(&mqueue_fops, mf);
	if (IS_ERR(file)) {
		kfree(mf);
		mqueue_put(mq);
		return PTR_ERR(file);
	}

	file->mode = 0;
	if (acc != O_WRONLY)
		file->mode |= FMODE_READ;
	if (acc != O_RDONLY)
		file->mode |= FMODE_WRITE;

	fd = fdtable_alloc_fd(&current_process()->fdtable, file);
	if (fd < 0) {
		file_put(file);
		return fd;
	}
	file->f_flags = (oflag & O_NONBLOCK) ? O_NONBLOCK : 0;
	if (oflag & O_CLOEXEC)
		fdtable_set_cloexec(&current_process()->fdtable, fd, true);
	return fd;
}

static long mqueue_unlink(const char *uname)
{
	char name[MQUEUE_NAME_MAX + 1];
	struct mqueue *mq;
	int err;

	err = mqueue_copy_name(uname, name);
	if (err)
		return err;

	mutex_lock(&mqueue_registry_lock);
	mq = mqueue_lookup(name);
	if (!mq) {
		err = -ENOENT;
		goto out;
	}
	err = mqueue_permission(mq, MAY_WRITE);
	if (err)
		goto out;

	hlist_del_init(&mq->hash);
	mq->unlinked = true;
	mqueue_count--;
out:
	mutex_unlock(&mqueue_registry_lock);
	if (!err)
		mqueue_put(mq);
	return err;
}

long sys_open_mq(const struct syscall_ctx *ctx)
{
	const char *name = syscall_arg_ptr(ctx, 0);
	int oflag = syscall_arg_int(ctx, 1);
	umode_t mode = (umode_t)syscall_arg_raw(ctx, 2);
	const struct __brk_mq_attr *attr = syscall_arg_ptr(ctx, 3);

	return mqueue_open(name, oflag, mode, attr);
}

long sys_unlink_mq(const struct syscall_ctx *ctx)
{
	const char *name = syscall_arg_ptr(ctx, 0);

	return mqueue_unlink(name);
}

static struct mqueue_file *mqueue_get_file(int fd, struct file **filep)
{
	struct file *file;

	file = fdtable_get_file(&current_process()->fdtable, fd);
	if (IS_ERR(file))
		return ERR_PTR(PTR_ERR(file));
	if (file->ops != &mqueue_fops) {
		file_put(file);
		return ERR_PTR(-EBADF);
	}
	*filep = file;
	return file->private_data;
}

long sys_send_mq(const struct syscall_ctx *ctx)
{
	int fd = syscall_arg_int(ctx, 0);
	const char *msg = syscall_arg_ptr(ctx, 1);
	size_t len = syscall_arg_size(ctx, 2);
	unsigned int prio = (unsigned int)syscall_arg_raw(ctx, 3);
	const struct __brk_timespec *timeout = syscall_arg_ptr(ctx, 4);
	struct file *file;
	struct mqueue_file *mf;
	long ret;

	mf = mqueue_get_file(fd, &file);
	if (IS_ERR(mf))
		return PTR_ERR(mf);
	ret = mqueue_send(file, msg, len, prio, timeout);
	file_put(file);
	return ret;
}

long sys_recv_mq(const struct syscall_ctx *ctx)
{
	int fd = syscall_arg_int(ctx, 0);
	char *msg = syscall_arg_ptr(ctx, 1);
	size_t len = syscall_arg_size(ctx, 2);
	unsigned int *prio = syscall_arg_ptr(ctx, 3);
	const struct __brk_timespec *timeout = syscall_arg_ptr(ctx, 4);
	struct file *file;
	struct mqueue_file *mf;
	long ret;

	mf = mqueue_get_file(fd, &file);
	if (IS_ERR(mf))
		return PTR_ERR(mf);
	ret = mqueue_receive(file, msg, len, prio, timeout);
	file_put(file);
	return ret;
}

long sys_get_mqattr(const struct syscall_ctx *ctx)
{
	int fd = syscall_arg_int(ctx, 0);
	struct __brk_mq_attr *attr = syscall_arg_ptr(ctx, 1);
	struct file *file;
	struct mqueue_file *mf;
	long ret;

	mf = mqueue_get_file(fd, &file);
	if (IS_ERR(mf))
		return PTR_ERR(mf);
	ret = mqueue_getattr(mf, attr);
	file_put(file);
	return ret;
}

long sys_set_mqattr(const struct syscall_ctx *ctx)
{
	int fd = syscall_arg_int(ctx, 0);
	const struct __brk_mq_attr *newattr = syscall_arg_ptr(ctx, 1);
	struct __brk_mq_attr *oldattr = syscall_arg_ptr(ctx, 2);
	struct file *file;
	struct mqueue_file *mf;
	long ret;

	mf = mqueue_get_file(fd, &file);
	if (IS_ERR(mf))
		return PTR_ERR(mf);
	ret = mqueue_setattr(mf, newattr, oldattr);
	file_put(file);
	return ret;
}

void mqueue_init(void)
{
	for (size_t i = 0; i < MQUEUE_HASH_SIZE; i++)
		hlist_head_init(&mqueue_hash[i]);
	mutex_init(&mqueue_registry_lock, "mqueue.registry");
	mqueue_count = 0;
}
