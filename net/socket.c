#include <brk/fs.h>
#include <brk/kmalloc.h>
#include <brk/netdevice.h>
#include <brk/raw.h>
#include <brk/socket.h>
#include <brk/string.h>
#include <brk/tcp.h>
#include <brk/types.h>
#include <brk/udp.h>
#include <uapi/errno.h>
#include <uapi/fcntl.h>
#include <uapi/poll.h>
#include <uapi/socket.h>

int sock_create(int family, int type, int protocol, struct socket **res)
{
	struct socket *sock;
	int err;

	if (!res)
		return -EINVAL;
	if (family != AF_INET)
		return -EAFNOSUPPORT;

	sock = kzalloc(sizeof(*sock));
	if (!sock)
		return -ENOMEM;

	sock->type = type;

	switch (type) {
	case SOCK_DGRAM:
		err = udp_sock_create(sock, protocol);
		break;
	case SOCK_STREAM:
		err = tcp_sock_create(sock, protocol);
		break;
	case SOCK_RAW:
		err = raw_sock_create(sock, protocol);
		break;
	default:
		err = -ESOCKTNOSUPPORT;
		break;
	}

	if (err) {
		kfree(sock);
		return err;
	}

	*res = sock;
	return 0;
}

void sock_release(struct socket *sock)
{
	if (!sock)
		return;

	if (sock->ops && sock->ops->release)
		sock->ops->release(sock);

	kfree(sock);
}

static ssize_t socket_read(struct file *file, char *buf, size_t size,
			   loff_t *pos)
{
	struct socket *sock = file->private_data;

	(void)pos;

	if (!sock || !sock->ops || !sock->ops->recvmsg)
		return -ENOTSOCK;

	return sock->ops->recvmsg(sock, buf, size, NULL, NULL, 0);
}

static ssize_t socket_write(struct file *file, const char *buf, size_t size,
			    loff_t *pos)
{
	struct socket *sock = file->private_data;

	(void)pos;

	if (!sock || !sock->ops || !sock->ops->sendmsg)
		return -ENOTSOCK;

	return sock->ops->sendmsg(sock, buf, size, NULL, 0, 0);
}

static int socket_file_release(struct inode *inode, struct file *file)
{
	(void)inode;

	if (file->private_data) {
		sock_release(file->private_data);
		file->private_data = NULL;
	}
	return 0;
}

static loff_t socket_llseek(struct file *file, loff_t offset, int whence)
{
	(void)file;
	(void)offset;
	(void)whence;
	return -ESPIPE;
}

static long socket_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long err;

	(void)file;
	err = netdev_ioctl(cmd, arg);
	return err == -EOPNOTSUPP ? -ENOTTY : err;
}

static int socket_setfl(struct file *file, unsigned int flags)
{
	struct socket *sock = file->private_data;

	if (!sock)
		return -EINVAL;
	sock->nonblock = (flags & O_NONBLOCK) != 0;
	return 0;
}

static unsigned int socket_file_poll(struct file *file, unsigned int events)
{
	struct socket *sock = file->private_data;

	if (!sock || !sock->ops || !sock->ops->poll)
		return POLLERR;

	return sock->ops->poll(sock, events);
}

const struct file_ops socket_file_ops = {
	.release = socket_file_release,
	.read = socket_read,
	.write = socket_write,
	.llseek = socket_llseek,
	.ioctl = socket_ioctl,
	.poll = socket_file_poll,
	.setfl = socket_setfl,
};
