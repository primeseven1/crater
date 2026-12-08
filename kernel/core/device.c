#include <crater/device.h>
#include <crater/init.h>
#include <crater/hashtable.h>
#include <crater/panic.h>
#include <crater/mm.h>
#include <crater/printk.h>

static struct hashtable* chrdev_tbl;
static MUTEX_DEFINE(chrdev_mtx);

int chrdev_register(struct chrdev* chrdev, int major, int minor) {
	if (!chrdev || major < 0 || minor < 0 || !chrdev->ops)
		return -EINVAL;

	const int key[] = { major, minor };
	mutex_acquire(&chrdev_mtx);

	struct chrdev* tmp;
	int err = hashtable_search(chrdev_tbl, key, sizeof(key), &tmp);
	if (err == 0) {
		err = -EEXIST;
	} else {
		atomic_store(&chrdev->dead, false);
		err = hashtable_insert(chrdev_tbl, key, sizeof(key), &chrdev);
		if (err == 0)
			chrdev_hold(chrdev);
	}

	mutex_release(&chrdev_mtx);
	return err;
}

int chrdev_unregister(int major, int minor) {
	if (major < 0 || minor < 0)
		return -EINVAL;

	const int key[] = { major, minor };
	mutex_acquire(&chrdev_mtx);

	struct chrdev* chrdev;
	int err = hashtable_search(chrdev_tbl, key, sizeof(key), &chrdev);
	if (err == 0) {
		if (atomic_load(&chrdev->unregister_allowed)) {
			bug(hashtable_remove(chrdev_tbl, key, sizeof(key)) != 0);
			atomic_store(&chrdev->dead, true);
			chrdev_release(chrdev);
		} else {
			err = -EPERM;
		}
	} else if (err == -ENOENT) {
		err = -ENXIO;
	}

	mutex_release(&chrdev_mtx);
	return err;
}

int chrdev_get(int major, int minor, struct chrdev** out) {
	if (major < 0 || minor < 0 || !out)
		return -EINVAL;

	int key[] = { major, minor };
	mutex_acquire(&chrdev_mtx);

	struct chrdev* chrdev;
	int err = hashtable_search(chrdev_tbl, key, sizeof(key), &chrdev);
	if (err == 0) {
		chrdev_hold(chrdev);
		*out = chrdev;
	} else if (err == -ENOENT) {
		err = -ENXIO;
	}

	mutex_release(&chrdev_mtx);
	return err;
}

static void device_init(void) {
	chrdev_tbl = hashtable_create(128, sizeof(struct chrdev*));
	if (!chrdev_tbl)
		out_of_memory();
}

INIT_TASK_DECLARE(heap_init_task);
INIT_TASK_DEFINE(device_init_task, INIT_TASK_SCOPE_BSP, device_init, &heap_init_task);
