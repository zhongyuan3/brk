#include <brk/chrdev.h>
#include <brk/device.h>
#include <brk/fs.h>
#include <brk/printk.h>
#include <brk/rand.h>
#include <brk/string.h>
#include <brk/types.h>
#include <uapi/errno.h>
#include <uapi/stat.h>

static ssize_t null_read(struct file *file, char *buf, size_t size, loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)size;
	(void)pos;
	return 0;
}

static ssize_t null_write(struct file *file, const char *buf, size_t size,
			  loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)pos;
	return (ssize_t)size;
}

static ssize_t zero_read(struct file *file, char *buf, size_t size, loff_t *pos)
{
	(void)file;
	(void)pos;
	memset(buf, 0, size);
	return (ssize_t)size;
}

static ssize_t zero_write(struct file *file, const char *buf, size_t size,
			  loff_t *pos)
{
	(void)file;
	(void)buf;
	(void)pos;
	return (ssize_t)size;
}

static ssize_t random_read(struct file *file, char *buf, size_t size,
			   loff_t *pos)
{
	(void)file;
	(void)pos;
	for (size_t i = 0; i < size; i += sizeof(u32)) {
		u32 v = rand_u32();
		size_t n = size - i;

		if (n > sizeof(v))
			n = sizeof(v);
		memcpy(buf + i, &v, n);
	}
	return (ssize_t)size;
}

static int mem_open(struct inode *inode, struct file *file)
{
	(void)inode;
	(void)file;
	return 0;
}

static const struct file_ops null_fops = {
	.open = mem_open,
	.read = null_read,
	.write = null_write,
};

static const struct file_ops zero_fops = {
	.open = mem_open,
	.read = zero_read,
	.write = zero_write,
};

static const struct file_ops random_fops = {
	.open = mem_open,
	.read = random_read,
	.write = null_write,
};

static struct char_dev *null_cd;
static struct char_dev *zero_cd;
static struct char_dev *random_cd;
static struct char_dev *urandom_cd;
static struct device null_dev;
static struct device zero_dev;
static struct device random_dev;
static struct device urandom_dev;

static int mem_register(const char *name, unsigned int minor,
			const struct file_ops *fops, struct char_dev **cd_out,
			struct device *dev)
{
	dev_t devno;
	int err;

	err = chrdev_alloc_region(1, minor, 1, &devno);
	if (err) {
		pr_err("mem: alloc %s failed: %d\n", name, err);
		return err;
	}

	*cd_out = chrdev_alloc();
	if (!*cd_out)
		return -ENOMEM;
	(*cd_out)->dev = devno;
	(*cd_out)->fops = fops;
	err = chrdev_register(*cd_out);
	if (err) {
		pr_err("mem: chrdev %s failed: %d\n", name, err);
		return err;
	}

	device_init(dev, name);
	dev->devt = devno;
	dev->mode = S_IFCHR | 0666;
	err = device_register(dev);
	if (err)
		pr_err("mem: device %s failed: %d\n", name, err);
	return err;
}

int mem_dev_init(void)
{
	int err;

	err = mem_register("null", 3, &null_fops, &null_cd, &null_dev);
	if (err)
		return err;
	err = mem_register("zero", 5, &zero_fops, &zero_cd, &zero_dev);
	if (err)
		return err;
	err = mem_register("random", 8, &random_fops, &random_cd, &random_dev);
	if (err)
		return err;
	return mem_register("urandom", 9, &random_fops, &urandom_cd,
			    &urandom_dev);
}
