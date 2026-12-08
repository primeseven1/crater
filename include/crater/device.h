#pragma once

#include <crater/vfs.h>

#define CHRDEV_MAJOR_MEM 1
#define CHRDEV_MAJOR_ACPI 2
#define CHRDEV_MAJOR_TTY 4
#define CHRDEV_MAJOR_TTY_AUX 5

struct chrdev;
struct tty;

struct chrdev_ops {
	int (*open)(struct chrdev*, int flags, const struct cred*);
	int (*close)(struct chrdev*, int flags, const struct cred*);
	int (*read)(struct chrdev*, struct uio*, int ioflags, const struct cred*);
	int (*write)(struct chrdev*, struct uio*, int ioflags, const struct cred*);
	int (*ioctl)(struct chrdev*, unsigned long req, void __user* arg, const struct cred*);
	short (*poll)(struct chrdev*, struct poll_table*);
	int (*isatty)(struct chrdev*);
	int (*gettty)(struct chrdev*, struct tty**);
	void (*inactive)(struct chrdev*);
};

struct chrdev {
	const struct chrdev_ops* ops;
	void* private;
	bool __atomic dead, unregister_allowed;
	unsigned long __atomic refcnt;
	struct list_node link;
};

struct devfs_device_info {
	enum vtype vtype;
	int major, minor;
	union {
		struct chrdev* chrdev;
	} device;
};

static inline void chrdev_hold(struct chrdev* chrdev) {
	atomic_fetch_add(&chrdev->refcnt, 1);
}

static inline void chrdev_release(struct chrdev* chrdev) {
	if (atomic_sub_fetch(&chrdev->refcnt, 1) == 0 && chrdev->ops->inactive)
		chrdev->ops->inactive(chrdev);
}

#define __CHRDEV_OP(c, op, nopret, deadret, ...) \
	({ \
		static_assert(__builtin_types_compatible_p(typeof(nopret), typeof(deadret))); \
		struct chrdev* ____c = (c); \
		typeof(nopret) ____ret; \
		if (atomic_load(&____c->dead) == false) \
			____ret = ____c->ops->op ? ____c->ops->op(____c, ##__VA_ARGS__) : (nopret); \
		else \
			____ret = (deadret); \
		____ret; \
	})

#define CHRDEV_OPEN(c, f, cr) __CHRDEV_OP(c, open, 0, -ENXIO, f, cr)
#define CHRDEV_CLOSE(c, f, cr) \
	({ \
		struct chrdev* ____c = (c); \
		____c->ops->close ? ____c->ops->close(____c, f, cr) : 0; \
	})
#define CHRDEV_READ(c, u, iof, cr) __CHRDEV_OP((c), read, (int)-EINVAL, (int)-ENXIO, (u), (iof), (cr))
#define CHRDEV_WRITE(c, u, iof, cr) __CHRDEV_OP((c), write, (int)-EINVAL, (int)-ENXIO, (u), (iof), (cr))
#define CHRDEV_IOCTL(c, r, a, cr) __CHRDEV_OP((c), ioctl, (int)-ENOTTY, (int)-ENXIO, (r), (a), (cr))
#define CHRDEV_POLL(c, pt) __CHRDEV_OP((c), poll, (short)POLL_EVENTS_DEFAULT, (short)POLL_EVENTS_ALWAYS, (pt))
#define CHRDEV_ISATTY(c) __CHRDEV_OP((c), isatty, (int)-ENOTTY, (int)-ENXIO)
#define CHRDEV_GETTTY(c, o) __CHRDEV_OP((c), gettty, (int)-ENOTTY, (int)-ENXIO, (o))

/**
 * @brief Register a character device
 *
 * @param chrdev The character device
 * @param path The devfs path, or NULL to not create a devfs path
 * @param mode The file mode
 *
 * @retval 0 Successful
 * @retval -EINVAL Invalid character device
 * @retval -EEXIST Device with the same major/minor exists already
 */
int chrdev_register(struct chrdev* chrdev, int major, int minor);

/**
 * @brief Unregister a character device
 *
 * @param chrdev The character device to unregister
 *
 * @retval 0 Successful
 * @retval -ENXIO Device doesn't exist in the registry
 * @retval -EPERM Cannot unregister device
 */
int chrdev_unregister(int major, int minor);

/**
 * @brief Get a character device by its major and minor numbers
 *
 * @param[in] major Major device number
 * @param[in] minor Minor device number
 * @param[out] out The character device return value
 *
 * @retval 0 Successful
 * @retval -EINVAL Major or minor are negative
 * @retval -ENXIO Device doesn't exist in registry
 */
int chrdev_get(int major, int minor, struct chrdev** out);

/**
 * @brief Get a device vnode from a chrdev/blkdev vnode
 *
 * @param[in] physical The chrdev/blkdev node, expected to be locked
 * @param[out] out Where the output vnode is stored
 * @param[in] cred The credentials
 *
 * @retval 0 Successful
 * @retval -EINVAL physical or out are NULL
 * @retval -ENXIO Device does not exist
 * @retval -ENOMEM Out of memory
 */
int devfs_get_node(struct vnode* physical, struct vnode** out, const struct cred* cred);

/**
 * @brief Register a device with devfs
 *
 * @param info The device info
 * @param path Path to the device relative to the mounted devfs
 * @param mode The mode
 *
 * @retval -EINVAL Path is empty or there is something wrong with the device info
 * @retval -EISDIR Path ends in a /
 * @retval -EEXIST Device with the same path already exists
 * @retval 0 Successful
 */
int devfs_register(const struct devfs_device_info* info, const char* path, mode_t mode);

/**
 * @brief Unregister a device from devfs
 * @param info The device info
 * @retval -ENOENT Device not registered
 */
int devfs_unregister(const struct devfs_device_info* info);
