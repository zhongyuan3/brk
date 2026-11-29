#ifndef _BRK_FDTABLE_H
#define _BRK_FDTABLE_H

#include <brk/fs_types.h>
#include <brk/spinlock_types.h>
#include <brk/types.h>
#include <stdbool.h>
#include <uapi/limits.h>

struct file_desc_table {
	struct file *files[OPEN_MAX];
	/* One close-on-exec bit per descriptor. */
	u64 cloexec;
	spinlock_t lock;
};

void fdtable_init(struct file_desc_table *table);
void fdtable_deinit(struct file_desc_table *table);

/**
 * fdtable_copy() - Copy a file descriptor table
 * @dst: The file descriptor table to copy to
 * @src: The file descriptor table to copy from
 *
 * @dst must be empty before calling this function.
 */
void fdtable_copy(struct file_desc_table *dst, struct file_desc_table *src);

/**
 * fdtable_alloc_fd() - Allocate a new file descriptor for the file system file
 * @table: The file descriptor table to allocate the file descriptor for
 * @file: The file system file to allocate the file descriptor for
 *
 * This function takes ownership of the @file.  The new descriptor does not
 * have close-on-exec set.
 *
 * Return: The new file descriptor on success, or an error code on failure.
 */
int fdtable_alloc_fd(struct file_desc_table *table, struct file *file);

/**
 * fdtable_close_fd() - Close a file descriptor for the file system file
 * @table: The file descriptor table to close the file descriptor for
 * @fd: The file descriptor to close
 *
 * This function decrements the reference count of the file system file.
 *
 * Return: 0 on success, or an error code on failure.
 */
int fdtable_close_fd(struct file_desc_table *table, int fd);

/**
 * fdtable_get_file() - Get the file system file for a file descriptor
 * @table: The file descriptor table to get the file system file for
 * @fd: The file descriptor to get the file system file for
 *
 * This function increments the reference count of the file system file.
 * The caller must call file_put() on the returned file after use.
 */
struct file *fdtable_get_file(struct file_desc_table *table, int fd);

/**
 * fdtable_dup_fd() - Duplicate a file descriptor
 * @table: The file descriptor table to duplicate the file descriptor for
 * @fd: The file descriptor to duplicate
 *
 * Return: The new file descriptor on success, or an error code on failure.
 */
int fdtable_dup_fd(struct file_desc_table *table, int fd);

/**
 * fdtable_dup_fd_from() - Duplicate a file descriptor at or above @minfd
 * @table: The file descriptor table to duplicate the file descriptor for
 * @oldfd: The file descriptor to duplicate
 * @minfd: Lowest acceptable new descriptor
 * @cloexec: Set close-on-exec on the new descriptor
 */
int fdtable_dup_fd_from(struct file_desc_table *table, int oldfd, int minfd,
			bool cloexec);

/**
 * fdtable_dup_fd2() - Duplicate a file descriptor to a specific number
 * @table: The file descriptor table to duplicate the file descriptor for
 * @oldfd: The file descriptor to duplicate
 * @newfd: The new file descriptor
 * @cloexec: Set close-on-exec on the new descriptor
 *
 * If @newfd is already open, it is closed and replaced.  Return 0 on success
 * or a negative errno.
 */
int fdtable_dup_fd2(struct file_desc_table *table, int oldfd, int newfd,
		    bool cloexec);

/* Return 1/0 for the close-on-exec bit, or -EBADF if @fd is not open. */
int fdtable_get_cloexec(struct file_desc_table *table, int fd);
int fdtable_set_cloexec(struct file_desc_table *table, int fd, bool cloexec);
/* Close every descriptor marked close-on-exec (used by execve). */
void fdtable_close_on_exec(struct file_desc_table *table);

#endif
