#include <crater/usercopy.h>
#include <crater/slab.h>
#include <crater/uio.h>
#include <crater/fd.h>

#include <arch/context.h>
#include <arch/asm/linkage.h>

static int readv(int fd, struct iovec* iov, int iov_count, size_t* rcount) {
	struct file* file = fd_get(fd);
	if (!file)
		return -EBADF;

	int err = 0;
	mutex_acquire(&file->offset_flags_mtx);

	if (!(file->flags & FILE_READ)) {
		err = -EBADF;
		goto out;
	}

	off_t offset = file->offset;
	if (unlikely(offset < 0)) {
		err = -EBADFD;
		goto out;
	}

	struct uio uio;
	err = uio_init(&uio, iov, iov_count, offset, UIO_USERSPACE, UIO_READ);
	if (err)
		goto out;
	err = vfs_readv(file->vnode, &uio, file_flags_to_vfs_flags(file->flags), rcount);
	if (err)
		goto out;

	file->offset = offset + *rcount;
out:
	mutex_release(&file->offset_flags_mtx);
	fd_release(file);
	return err;
}

__diag_ignore("-Wmissing-prototypes");

__asmlinkage long syscall_readv(const struct arch_context* ctx, int fd, const struct iovec __user* iov, int iov_count) {
	(void)ctx;
	if (iov_count < 0 || iov_count > IOV_MAX)
		return -EINVAL;

	struct iovec* iov_kernel = kmalloc(sizeof(*iov_kernel) * iov_count, MM_ZONE_NORMAL);
	if (!iov_kernel)
		return -ENOMEM;

	size_t read_count;
	int err = usercopy_from_user(iov_kernel, iov, sizeof(*iov_kernel) * iov_count);
	if (err == 0)
		err = readv(fd, iov_kernel, iov_count, &read_count);

	kfree(iov_kernel);
	return (err == 0) ? (long)read_count : err;
}

__asmlinkage long syscall_read(const struct arch_context* ctx, int fd, char __user* buf, size_t len) {
	(void)ctx;

	struct iovec iov = { .iov_base_user = buf, .iov_len = len };
	size_t read_count;
	int err = readv(fd, &iov, 1, &read_count);

	return (err == 0) ? (long)read_count : err;
}
