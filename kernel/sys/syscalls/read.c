#include <crater/usercopy.h>
#include <crater/slab.h>
#include <crater/uio.h>
#include <crater/fd.h>

#include <arch/context.h>
#include <arch/asm/linkage.h>

static int readv(int fd, struct iovec* iov, int iov_count, off_t pos, size_t* rcount) {
	struct file* file = fd_get(fd);
	if (!file)
		return -EBADF;

	int err = 0;

	const int file_flags = atomic_load(&file->flags);
	const bool seekable = file_seekable(file);
	if (!(file_flags & FILE_READ)) {
		err = -EBADF;
		goto out_no_unlock;
	} else if (pos >= 0 && !seekable) {
		err = -ESPIPE;
		goto out_no_unlock;
	}

	const bool use_file_offset = (pos < 0 && seekable);
	if (use_file_offset)
		mutex_acquire(&file->offset_mtx);

	off_t offset = 0;
	if (use_file_offset)
		offset = file->offset;
	else if (pos >= 0)
		offset = pos;
	if (unlikely(offset < 0)) {
		err = -EBADFD;
		goto out;
	}

	struct uio uio;
	err = uio_init(&uio, iov, iov_count, offset, UIO_USERSPACE, UIO_READ);
	if (err)
		goto out;
	err = vfs_readv(file->vnode, &uio, file_flags_to_vfs_flags(file_flags), rcount);
	if (err)
		goto out;
	if (use_file_offset)
		file->offset = offset + *rcount;

out:
	if (use_file_offset)
		mutex_release(&file->offset_mtx);
out_no_unlock:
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
		err = readv(fd, iov_kernel, iov_count, -1, &read_count);

	kfree(iov_kernel);
	return (err == 0) ? (long)read_count : err;
}

__asmlinkage long syscall_read(const struct arch_context* ctx, int fd, void __user* buf, size_t len) {
	(void)ctx;

	struct iovec iov = { .iov_base_user = buf, .iov_len = len };
	size_t read_count;
	int err = readv(fd, &iov, 1, -1, &read_count);

	return (err == 0) ? (long)read_count : err;
}

__asmlinkage long syscall_pread(const struct arch_context* ctx, int fd, void __user* buf, size_t len, off_t pos) {
	(void)ctx;
	if (pos < 0)
		return -EINVAL;

	struct iovec iov = { .iov_base_user = buf, .iov_len = len };
	size_t read_count;
	int err = readv(fd, &iov, 1, pos, &read_count);

	return (err == 0) ? (long)read_count : err;
}
