#include <crater/input.h>
#include "i8042.h"

#define I8042_SCANCODE_RELEASED 0x80
#define I8042_SCANCODE_EXTENDED 0xe0

static const u8 normal_codes[128] = {
	KEYCODE_RESERVED,
	KEYCODE_ESCAPE,
	KEYCODE_1, KEYCODE_2, KEYCODE_3, KEYCODE_4, KEYCODE_5, KEYCODE_6, KEYCODE_7, KEYCODE_8, KEYCODE_9, KEYCODE_0, KEYCODE_MINUS, KEYCODE_EQUAL, KEYCODE_BACKSPACE,
	KEYCODE_TAB, KEYCODE_Q, KEYCODE_W, KEYCODE_E, KEYCODE_R, KEYCODE_T, KEYCODE_Y, KEYCODE_U, KEYCODE_I, KEYCODE_O, KEYCODE_P, KEYCODE_LEFTBRACE, KEYCODE_RIGHTBRACE,
	KEYCODE_ENTER, KEYCODE_LEFTCTRL,
	KEYCODE_A, KEYCODE_S, KEYCODE_D, KEYCODE_F, KEYCODE_G, KEYCODE_H, KEYCODE_J, KEYCODE_K, KEYCODE_L, KEYCODE_SEMICOLON, KEYCODE_APOSTROPHE,
	KEYCODE_GRAVE,
	KEYCODE_LEFTSHIFT,
	KEYCODE_BACKSLASH,
	KEYCODE_Z, KEYCODE_X, KEYCODE_C, KEYCODE_V, KEYCODE_B, KEYCODE_N, KEYCODE_M, KEYCODE_COMMA, KEYCODE_DOT, KEYCODE_SLASH,
	KEYCODE_RIGHTSHIFT,
	KEYCODE_KEYPADASTERISK,
	KEYCODE_LEFTALT,
	KEYCODE_SPACE,
	KEYCODE_CAPSLOCK,
	KEYCODE_F1, KEYCODE_F2, KEYCODE_F3, KEYCODE_F4, KEYCODE_F5, KEYCODE_F6, KEYCODE_F7, KEYCODE_F8, KEYCODE_F9, KEYCODE_F10,
	KEYCODE_NUMLOCK,
	KEYCODE_SCROLLLOCK,
	KEYCODE_KEYPAD7, KEYCODE_KEYPAD8, KEYCODE_KEYPAD9,
	KEYCODE_KEYPADMINUS, KEYCODE_KEYPAD4, KEYCODE_KEYPAD5, KEYCODE_KEYPAD6, KEYCODE_KEYPADPLUS,
	KEYCODE_KEYPAD1, KEYCODE_KEYPAD2, KEYCODE_KEYPAD3, KEYCODE_KEYPAD0,
	KEYCODE_KEYPADDOT,
	KEYCODE_RESERVED, KEYCODE_RESERVED, KEYCODE_RESERVED,
	KEYCODE_F11, KEYCODE_F12
};

static const u8 ext_codes[] = {
	[0x1C] = KEYCODE_KEYPADENTER,
	[0x1D] = KEYCODE_RIGHTCTRL, 
	[0x35] = KEYCODE_KEYPADSLASH,
	[0x37] = KEYCODE_SYSREQ,
	[0x38] = KEYCODE_RIGHTALT,
	[0x47] = KEYCODE_HOME,
	[0x48] = KEYCODE_UP,
	[0x49] = KEYCODE_PAGEUP,
	[0x4B] = KEYCODE_LEFT,
	[0x4D] = KEYCODE_RIGHT,
	[0x4F] = KEYCODE_END,
	[0x50] = KEYCODE_DOWN,
	[0x51] = KEYCODE_PAGEDOWN,
	[0x52] = KEYCODE_INSERT,
	[0x53] = KEYCODE_DELETE
};

#define I8042_LED_MAX_RESENDS 3
#define I8042_LED_SCROLLLOCK (1 << 0)
#define I8042_LED_NUMLOCK (1 << 1)
#define I8042_LED_CAPSLOCK (1 << 2)

static u8 leds_to_mask(unsigned int leds) {
	u8 mask = 0;
	if (leds & INPUT_LED_SCROLLLOCK)
		mask |= I8042_LED_SCROLLLOCK;
	if (leds & INPUT_LED_NUMLOCK)
		mask |= I8042_LED_NUMLOCK;
	if (leds & INPUT_LED_CAPSLOCK)
		mask |= I8042_LED_CAPSLOCK;
	return mask;
}

static void led_start(struct i8042_keyboard* device) {
	device->led_mask = device->led_next;
	device->led_dirty = false;
	device->led_resends = 0;
	device->led_state = I8042_LED_WAIT_CMD_ACK;
	i8042_data_write(I8042_PORT_COMMAND_SET_LEDS);
}

void i8042_keyboard_set_leds(struct input_device* input, unsigned int leds) {
	struct i8042_keyboard* device = container_of(input, struct i8042_keyboard, input);

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&device->led_lock, &irq_flags);

	device->led_next = leds_to_mask(leds);
	if (device->led_ready && device->led_state == I8042_LED_IDLE)
		led_start(device);
	else
		device->led_dirty = true; /* Sent once the device is ready, or the current command finishes */

	spinlock_release_irq_restore(&device->led_lock, &irq_flags);
}

static bool led_response(struct i8042_keyboard* device, u8 byte) {
	bool handled = true;
	spinlock_acquire(&device->led_lock);

	if (device->led_state == I8042_LED_IDLE) {
		handled = false;
	} else if (byte == I8042_RESEND) {
		if (device->led_resends++ < I8042_LED_MAX_RESENDS)
			i8042_data_write(device->led_state == I8042_LED_WAIT_CMD_ACK ? I8042_PORT_COMMAND_SET_LEDS : device->led_mask);
		else
			device->led_state = I8042_LED_IDLE; /* Give up */
	} else if (device->led_state == I8042_LED_WAIT_CMD_ACK) {
		device->led_state = I8042_LED_WAIT_MASK_ACK;
		device->led_resends = 0;
		i8042_data_write(device->led_mask);
	} else {
		device->led_state = I8042_LED_IDLE;
		if (device->led_dirty && device->led_next != device->led_mask)
			led_start(device);
	}

	spinlock_release(&device->led_lock);
	return handled;
}

static irqreturn_t i8042_keyboard_irq(unsigned int irqnum, void* devid) {
	(void)irqnum;

	struct i8042_keyboard* device = (struct i8042_keyboard*)devid;
	u8 scancode = i8042_data_read();
	if ((scancode == I8042_ACK || scancode == I8042_RESEND) && led_response(device, scancode))
		return IRQ_HANDLED;

	/* Just return here, since another IRQ will be generated with the second keycode */
	if (scancode == I8042_SCANCODE_EXTENDED) {
		device->in_extended = true;
		return IRQ_HANDLED;
	}

	const bool pressed = !(scancode & I8042_SCANCODE_RELEASED);
	scancode &= ~I8042_SCANCODE_RELEASED;

	const bool extended = device->in_extended;
	device->in_extended = false;
	if (unlikely((extended && scancode >= ARRAY_SIZE(ext_codes)) || (!extended && scancode >= ARRAY_SIZE(normal_codes))))
		return IRQ_HANDLED;

	const u8* codes = extended ? ext_codes : normal_codes;
	input_report_key(&device->input, codes[scancode], pressed); /* Ignores KEYCODE_RESERVED */

	return IRQ_HANDLED;
}

void i8042_keyboard_make_leds_ready(struct i8042_keyboard* device) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&device->led_lock, &irq_flags);

	device->led_ready = true;
	if (device->led_dirty && device->led_state == I8042_LED_IDLE)
		led_start(device);

	spinlock_release_irq_restore(&device->led_lock, &irq_flags);
}

int i8042_setup_keyboard_irq(struct i8042_keyboard* device) {
	return request_irq(device->irq, i8042_keyboard_irq, IRQ_FLAG_TRIGGER_RISING, "i8042k", device);
}
