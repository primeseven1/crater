#include <crater/tty.h>
#include <crater/cmdline.h>
#include <crater/format.h>
#include <crater/printk.h>
#include <crater/console.h>

static int console_open(struct chrdev* chrdev, int flags, const struct cred* cred) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->open ? tty->chrdev.ops->open(&tty->chrdev, flags, cred) : 0;
}

static int console_close(struct chrdev* chrdev, int flags, const struct cred* cred) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->close ? tty->chrdev.ops->close(&tty->chrdev, flags, cred) : 0;
}

static int console_read(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->read(&tty->chrdev, uio, ioflags, cred);
}

static int console_write(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->write(&tty->chrdev, uio, ioflags, cred);
}

static int console_ioctl(struct chrdev* chrdev, unsigned long req, void __user* arg, const struct cred* cred) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->ioctl(&tty->chrdev, req, arg, cred);
}

static short console_poll(struct chrdev* chrdev, struct poll_table* pt) {
	struct tty* tty = (struct tty*)chrdev->private;
	return tty->chrdev.ops->poll(&tty->chrdev, pt);
}

static int console_isatty(struct chrdev* chrdev) {
	(void)chrdev;
	return 0;
}

static struct tty* console_gettty(struct chrdev* chrdev) {
	struct tty* tty = (struct tty*)chrdev->private;
	tty_hold(tty);
	return tty;
}

static void console_inactive(struct chrdev* chrdev) {
	(void)chrdev;
	bug("Unreachable");
}

static struct chrdev_ops console_chrdev_ops = {
	.open = console_open,
	.close = console_close,
	.read = console_read,
	.write = console_write,
	.ioctl = console_ioctl,
	.poll = console_poll,
	.isatty = console_isatty,
	.gettty = console_gettty,
	.inactive = console_inactive
};

static struct chrdev console_chrdev = {
	.major = 5,
	.minor = 1,
	.ops = &console_chrdev_ops,
	.private = NULL,
	.dead = atomic_init(false),
	.refcnt = atomic_init(1),
	.link = LIST_NODE_INITIALIZER
};

static int try_open_console(const char* console, struct tty** out_tty) {
	char path[32];
	int count = snprintf(path, sizeof(path), "/dev/%s", console);
	if (count < 0 || (size_t)count >= sizeof(path))
		return -ENOENT;

	struct vnode* vnode;
	int err = vfs_open(NULL, path, VFS_FLAG_NOFOLLOW, &vnode);
	if (err)
		return err;

	struct vattr attrs;
	VOP_LOCK(vnode);
	err = VOP_GETATTR(vnode, &attrs, current_cred());
	VOP_UNLOCK(vnode);

	struct tty* tty_device;
	if (err == 0) {
		if (attrs.type == VTYPE_DIR)
			err = -EISDIR;
		else if (attrs.type != VTYPE_CHDEV)
			err = -EINVAL;
		else
			err = tty_get(attrs.rdevmajor, attrs.rdevminor, &tty_device);
	}

	bug(vfs_close(vnode, 0) != 0);
	if (err)
		return err;

	*out_tty = tty_device;
	return 0;
}

void console_echo(const char* buf, size_t count) {
	if (!console_chrdev.private)
		return;

	struct uio uio;
	struct iovec iov = { .iov_base = (char*)buf, .iov_len = count };
	bug(uio_init(&uio, &iov, 1, 0, UIO_SYSSPACE, UIO_WRITE) != 0);

	console_chrdev_ops.write(&console_chrdev, &uio, 0, current_cred()); /* current_cred() is fine for now, but kernel credentials are needed here */
}

void console_init(void) {
	const char* console = cmdline_get("console");
	if (!console)
		console = "tty0";

	struct tty* tty;
	int err = try_open_console(console, &tty);
	if (err) {
		err = try_open_console("tty0", &tty);
		if (err) {
			printk(PRINTK_CRIT "console: No console device: %d\n", err);
			return;
		}
	}

	console_chrdev.private = tty;
	err = chrdev_register(&console_chrdev, "console", 0600);
	if (err) {
		console_chrdev.private = NULL;
		tty_release(tty);
		printk(PRINTK_CRIT "console: Failed to register console device: %d\n", err);
	}
}
