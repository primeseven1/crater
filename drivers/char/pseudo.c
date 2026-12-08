#include <crater/device.h>
#include <crater/panic.h>
#include <crater/printk.h>
#include <crater/init.h>

#define MEM_MINOR_NULL 3
#define MEM_MINOR_ZERO 5
#define MEM_MINOR_FULL 7

static void inactive(struct chrdev* chrdev) {
	(void)chrdev;
	bug("Unreachable");
}

static int null_read(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)uio;
	(void)ioflags;
	(void)cred;
	return 0;
}

static int null_write(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)ioflags;
	(void)cred;
	uio_skip(uio->resid, uio);
	return 0;
}

static int zero_read(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)ioflags;
	(void)cred;
	return uio_zero(uio->resid, uio);
}

static int zero_write(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)ioflags;
	(void)cred;
	uio_skip(uio->resid, uio);
	return 0;
}

static int full_read(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)ioflags;
	(void)cred;
	return uio_zero(uio->resid, uio);
}

static int full_write(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)chrdev;
	(void)uio;
	(void)ioflags;
	(void)cred;
	return -ENOSPC;
}

static const struct chrdev_ops null_ops = {
	.open = NULL,
	.close = NULL,
	.read = null_read,
	.write = null_write,
	.ioctl = NULL,
	.poll = NULL,
	.inactive = inactive
};

static struct chrdev null_chrdev = {
	.ops = &null_ops,
	.private = NULL,
	.dead = atomic_init(false),
	.refcnt = atomic_init(1),
	.link = LIST_NODE_INITIALIZER
};

static const struct chrdev_ops zero_ops = {
	.open = NULL,
	.close = NULL,
	.read = zero_read,
	.write = zero_write,
	.ioctl = NULL,
	.poll = NULL,
	.inactive = inactive
};

static struct chrdev zero_chrdev = {
	.ops = &zero_ops,
	.private = NULL,
	.dead = atomic_init(false),
	.refcnt = atomic_init(1),
	.link = LIST_NODE_INITIALIZER
};

static const struct chrdev_ops full_ops = {
	.open = NULL,
	.close = NULL,
	.read = full_read,
	.write = full_write,
	.ioctl = NULL,
	.poll = NULL,
	.inactive = inactive
};

static struct chrdev full_chrdev = {
	.ops = &full_ops,
	.private = NULL,
	.dead = atomic_init(false),
	.refcnt = atomic_init(1),
	.link = LIST_NODE_INITIALIZER
};

static void pseudo_devices_init(void) {
	/* We don't particularly care about failure here, the kernel doesn't really need these for anything so we'll just continue */
	chrdev_register(&null_chrdev, CHRDEV_MAJOR_MEM, MEM_MINOR_NULL);
	chrdev_register(&zero_chrdev, CHRDEV_MAJOR_MEM, MEM_MINOR_ZERO);
	chrdev_register(&full_chrdev, CHRDEV_MAJOR_MEM, MEM_MINOR_FULL);
	const struct devfs_device_info null = { .vtype = VTYPE_CHDEV, .major = CHRDEV_MAJOR_MEM, .minor = MEM_MINOR_NULL, .device.chrdev = &null_chrdev };
	const struct devfs_device_info zero = { .vtype = VTYPE_CHDEV, .major = CHRDEV_MAJOR_MEM, .minor = MEM_MINOR_ZERO, .device.chrdev = &zero_chrdev };
	const struct devfs_device_info full = { .vtype = VTYPE_CHDEV, .major = CHRDEV_MAJOR_MEM, .minor = MEM_MINOR_FULL, .device.chrdev = &full_chrdev };
	devfs_register(&null, "null", 0666);
	devfs_register(&zero, "zero", 0666);
	devfs_register(&full, "full", 0666);
}

INIT_TASK_DECLARE(device_init_task);
INIT_TASK_DEFINE(pseudo_devices_init_task, INIT_TASK_SCOPE_BSP, pseudo_devices_init, &device_init_task);
