#include <crater/printk.h>
#include <crater/input.h>
#include <crater/vfs.h>
#include <crater/panic.h>

struct sysrq {
	const char* name;
	const char* help;
	bool multiple_keycodes;
	union {
		unsigned int keycode;
		unsigned int* keycodes;
	};
	int (*func)(unsigned int);
};

static int write_acpi_device(char c) {
	struct vnode* vnode;
	int err = vfs_open(NULL, "/dev/acpi/acpi", 0, &vnode);
	if (err)
		return err;

	size_t write;
	err = vfs_write(vnode, &c, 1, 0, 0, &write);
	bug(vfs_close(vnode, 0) != 0);
	VOP_RELEASE(vnode);

	return err;
}

static int sysrq_reboot(unsigned int keycode) {
	(void)keycode;
	return write_acpi_device('r');
}

static int sysrq_poweroff(unsigned int keycode) {
	(void)keycode;
	return write_acpi_device('p');
}

static int sysrq_loglevel(unsigned int keycode) {
	switch (keycode) {
	case KEYCODE_0:
		printk_set_level(0);
		return 0;
	case KEYCODE_1:
		printk_set_level(1);
		return 0;
	case KEYCODE_2:
		printk_set_level(2);
		return 0;
	case KEYCODE_3:
		printk_set_level(3);
		return 0;
	case KEYCODE_4:
		printk_set_level(4);
		return 0;
	case KEYCODE_5:
		printk_set_level(5);
		return 0;
	case KEYCODE_6:
		printk_set_level(6);
		return 0;
	}
	return -EINVAL;
}

static unsigned int loglevel_keycodes[] = {
	KEYCODE_0, KEYCODE_1, KEYCODE_2, KEYCODE_3, KEYCODE_4, KEYCODE_5, KEYCODE_6, KEYCODE_RESERVED
};

static struct sysrq sysrq_arr[] = {
	{ .name = "reboot", .multiple_keycodes = false, .keycode = KEYCODE_B, .help = "Reboot the system (b)", .func = sysrq_reboot },
	{ .name = "poweroff", .multiple_keycodes = false, .keycode = KEYCODE_O, .help = "Power off the system (o)", .func = sysrq_poweroff },
	{ .name = "loglevel", .multiple_keycodes = true, .keycodes = loglevel_keycodes, .help = "Set the loglevel (0,6)", .func = sysrq_loglevel }
};

static void do_sysrq(unsigned int keycode) {
	if (keycode == KEYCODE_H) {
		for (size_t i = 0; i < ARRAY_SIZE(sysrq_arr); i++)
			printk(PRINTK_INFO "sysrq: %s\n", sysrq_arr[i].help);
		return;
	}

	struct sysrq* rq = NULL;
	for (size_t i = 0; i < ARRAY_SIZE(sysrq_arr); i++) {
		if (!sysrq_arr[i].multiple_keycodes) {
			if (sysrq_arr[i].keycode != keycode)
				continue;
			rq = &sysrq_arr[i];
			goto loop_out;
		}
		unsigned int* code = sysrq_arr[i].keycodes;
		while (*code != KEYCODE_RESERVED) {
			if (*code == keycode) {
				rq = &sysrq_arr[i];
				goto loop_out;
			}
			code++;
		}
	}

loop_out:
	if (!rq)
		return;

	int err = rq->func(keycode);
	if (err)
		printk(PRINTK_ERR "sysrq: %s failed with code %d\n", rq->name, err);
}

static bool sysrq_active = false;

static bool sysrq_input_event(struct input_handler* handler, struct input_device* dev, const struct input_event* ev) {
	(void)handler;
	if (ev->keycode == KEYCODE_SYSREQ) {
		if (ev->action == INPUT_KEY_PRESSED)
			sysrq_active = input_key_down(dev, KEYCODE_LEFTCTRL) || input_key_down(dev, KEYCODE_RIGHTCTRL);
		else if (ev->action == INPUT_KEY_RELEASED)
			sysrq_active = false;
		return false;
	}

	/* Releases always go through, so consumers never think a modifier is still held */
	if (!sysrq_active || ev->action == INPUT_KEY_RELEASED)
		return false;

	if (ev->action == INPUT_KEY_PRESSED)
		do_sysrq(ev->keycode);
	return true;
}

static struct input_handler sysrq_handler = {
	.name = "sysrq",
	.prio = 1000,
	.connect = NULL,
	.disconnect = NULL,
	.event = sysrq_input_event,
	.private = NULL
};

static void sysrq_init(void) {
	input_handler_register(&sysrq_handler);
}

INIT_TASK_DEFINE(sysrq_init_task, INIT_TASK_SCOPE_BSP, sysrq_init);
