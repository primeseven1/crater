#include <crater/tty.h>
#include <crater/input.h>
#include <crater/printk.h>

#include "term.h"

static struct tty* active_tty = NULL;

static void write(struct tty* tty, const char* buf, size_t len) {
	if (likely(tty == active_tty))
		vt_term_write(buf, len);
}

static void destroy(struct tty* tty) {
	bug(tty == active_tty);
}

static const struct tty_ops vt_tty_ops = {
	.write = write,
	.destroy = destroy
};

static bool vt_input_event(struct input_handler* handler, struct input_device* device, const struct input_event* ev) {
	(void)device;

	struct kb_state* state = (struct kb_state*)handler->private;
	if (kb_state_update(state, ev)) {
		input_set_leds_all(state->locks); /* Locks are shared, so every keyboard shows them */
		return true;
	}
	if (ev->action == INPUT_KEY_RELEASED)
		return true;

	char key = kb_keymap_lookup(state, ev->keycode);
	if (key != 0) {
		if ((state->mods & KB_MOD_CTRL) && key >= 0x40)
			key &= 0x1f;
		tty_input(active_tty, &key, 1);
	}

	return true;
}

static struct kb_state vt_kb_state = { .mods = 0, .locks = 0 };

static struct input_handler vt_input_handler = {
	.name = "vt",
	.connect = NULL,
	.disconnect = NULL,
	.event = vt_input_event,
	.prio = 100,
	.private = &vt_kb_state,
	.link = LIST_NODE_INITIALIZER
};

void vt_tty_init(void) {
	struct tty* tty = tty_create(&vt_tty_ops, NULL);
	if (!tty)
		return;

	int err = tty_register(tty, 4, 0, "tty0", 0600);
	if (err == 0) {
		active_tty = tty;
		input_handler_register(&vt_input_handler);
	} else {
		tty_release(tty);
	}
}
