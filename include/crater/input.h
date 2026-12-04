#pragma once

#include <crater/spinlock.h>
#include <crater/list.h>
#include <crater/time.h>

#define KEYCODE_RESERVED 0
#define KEYCODE_ESCAPE 1
#define KEYCODE_1 2
#define KEYCODE_2 3
#define KEYCODE_3 4
#define KEYCODE_4 5
#define KEYCODE_5 6
#define KEYCODE_6 7
#define KEYCODE_7 8
#define KEYCODE_8 9
#define KEYCODE_9 10
#define KEYCODE_0 11
#define KEYCODE_MINUS 12
#define KEYCODE_EQUAL 13
#define KEYCODE_BACKSPACE 14
#define KEYCODE_TAB 15
#define KEYCODE_Q 16
#define KEYCODE_W 17
#define KEYCODE_E 18
#define KEYCODE_R 19
#define KEYCODE_T 20
#define KEYCODE_Y 21
#define KEYCODE_U 22
#define KEYCODE_I 23
#define KEYCODE_O 24
#define KEYCODE_P 25
#define KEYCODE_LEFTBRACE 26
#define KEYCODE_RIGHTBRACE 27
#define KEYCODE_ENTER 28
#define KEYCODE_LEFTCTRL 29
#define KEYCODE_A 30
#define KEYCODE_S 31
#define KEYCODE_D 32
#define KEYCODE_F 33
#define KEYCODE_G 34
#define KEYCODE_H 35
#define KEYCODE_J 36
#define KEYCODE_K 37
#define KEYCODE_L 38
#define KEYCODE_SEMICOLON 39
#define KEYCODE_APOSTROPHE 40
#define KEYCODE_GRAVE 41
#define KEYCODE_LEFTSHIFT 42
#define KEYCODE_BACKSLASH 43
#define KEYCODE_Z 44
#define KEYCODE_X 45
#define KEYCODE_C 46
#define KEYCODE_V 47
#define KEYCODE_B 48
#define KEYCODE_N 49
#define KEYCODE_M 50
#define KEYCODE_COMMA 51
#define KEYCODE_DOT 52
#define KEYCODE_SLASH 53
#define KEYCODE_RIGHTSHIFT 54
#define KEYCODE_KEYPADASTERISK 55
#define KEYCODE_LEFTALT 56
#define KEYCODE_SPACE 57
#define KEYCODE_CAPSLOCK 58
#define KEYCODE_F1 59
#define KEYCODE_F2 60
#define KEYCODE_F3 61
#define KEYCODE_F4 62
#define KEYCODE_F5 63
#define KEYCODE_F6 64
#define KEYCODE_F7 65
#define KEYCODE_F8 66
#define KEYCODE_F9 67
#define KEYCODE_F10 68
#define KEYCODE_NUMLOCK 69
#define KEYCODE_SCROLLLOCK 70
#define KEYCODE_KEYPAD7 71
#define KEYCODE_KEYPAD8 72
#define KEYCODE_KEYPAD9 73
#define KEYCODE_KEYPADMINUS 74
#define KEYCODE_KEYPAD4 75
#define KEYCODE_KEYPAD5 76
#define KEYCODE_KEYPAD6 77
#define KEYCODE_KEYPADPLUS 78
#define KEYCODE_KEYPAD1 79
#define KEYCODE_KEYPAD2 80
#define KEYCODE_KEYPAD3 81
#define KEYCODE_KEYPAD0 82
#define KEYCODE_KEYPADDOT 83
#define KEYCODE_F11 84
#define KEYCODE_F12 85
#define KEYCODE_KEYPADENTER 86
#define KEYCODE_RIGHTCTRL 87
#define KEYCODE_KEYPADSLASH 88
#define KEYCODE_SYSREQ 89
#define KEYCODE_RIGHTALT 90
#define KEYCODE_LINEFEED 91
#define KEYCODE_HOME 92
#define KEYCODE_UP 93
#define KEYCODE_PAGEUP 94
#define KEYCODE_LEFT 95
#define KEYCODE_RIGHT 96
#define KEYCODE_END 97
#define KEYCODE_DOWN 98
#define KEYCODE_PAGEDOWN 99
#define KEYCODE_INSERT 100
#define KEYCODE_DELETE 101

#define KEYCODE_MAX KEYCODE_DELETE
#define KEYCODE_COUNT 128

enum input_led_flags {
	INPUT_LED_SCROLLLOCK = (1u << 0),
	INPUT_LED_NUMLOCK = (1u << 1),
	INPUT_LED_CAPSLOCK = (1u << 2)
};

struct input_device;

struct input_device_ops {
	void (*set_leds)(struct input_device*, unsigned int);
};

enum input_key_action {
	INPUT_KEY_RELEASED,
	INPUT_KEY_PRESSED,
	INPUT_KEY_REPEATED
};

struct input_event {
	unsigned int keycode;
	enum input_key_action action;
	struct timespec time; /* When the driver reported it */
};

struct input_device {
	const char* name;
	const struct input_device_ops* ops;
	void* private;
	unsigned long keys_down[KEYCODE_COUNT / (sizeof(unsigned long) * 8)]; /* Only touched by the worker */
	unsigned int leds;
	struct list_node link;
};

struct input_handler {
	const char* name;
	unsigned int prio; /* Higher priorities run first */
	void (*connect)(struct input_handler*, struct input_device*); /* Device was registered */
	void (*disconnect)(struct input_handler*, struct input_device*); /* Device is going away */
	bool (*event)(struct input_handler*, struct input_device*, const struct input_event*); /* Handle an event. Return true to consume */
	void* private; /* Data for the handler */
	struct list_node link;
};

/**
 * @brief Register an input device
 * @param dev The device
 * @retval 0 Successful
 * @retval -ENOMEM Out of memory
 */
int input_device_register(struct input_device* dev);

/**
 * @brief Unregister an input device
 * @param dev The device
 */
void input_device_unregister(struct input_device* dev);

/**
 * @brief Report a key going down or up
 *
 * Safe to call from an interrupt handler. The event is queued, and handlers see it
 * later in the input worker thread.
 *
 * @param dev The device
 * @param keycode The key (KEYCODE_*)
 * @param pressed true if the key went down, false if it went up
 */
void input_report_key(struct input_device* dev, unsigned int keycode, bool pressed);

/**
 * @brief Check if a key is held down on a device
 *
 * Only meaningful from a handler callback. Reflects the event being handled.
 *
 * @param dev The device
 * @param keycode The key
 * @return true if the key is down
 */
bool input_key_down(const struct input_device* dev, unsigned int keycode);

/**
 * @brief Set a device's LEDs
 *
 * This should only be called from an input handler context.
 *
 * @param dev The device
 * @param leds INPUT_LED_* flags
 */
void input_set_leds(struct input_device* dev, enum input_led_flags leds);

/**
 * @brief Set LED's on all registered devices
 *
 * This should only be called from an input event handler.
 * If it's not, this code can set LED's with the input mutex
 * unlocked.
 *
 * @param leds The LED's to set
 */
void input_set_leds_all(enum input_led_flags leds);

/**
 * @brief Register an input handler
 * @param handler The handler, with name, priority, and callbacks filled in
 */
void input_handler_register(struct input_handler* handler);

/**
 * @brief Unregister an input handler
 *
 * The driver must first disable its IRQ (or stop reporting keys) before
 * calling this function.
 *
 * @param handler The handler
 */
void input_handler_unregister(struct input_handler* handler);

enum kb_mod_flags {
	KB_MOD_LEFTSHIFT = (1u << 0),
	KB_MOD_RIGHTSHIFT = (1u << 1),
	KB_MOD_LEFTCTRL = (1u << 2),
	KB_MOD_RIGHTCTRL = (1u << 3),
	KB_MOD_LEFTALT = (1u << 4),
	KB_MOD_RIGHTALT = (1u << 5),
	KB_MOD_SHIFT = (KB_MOD_LEFTSHIFT | KB_MOD_RIGHTSHIFT),
	KB_MOD_CTRL = (KB_MOD_LEFTCTRL | KB_MOD_RIGHTCTRL),
	KB_MOD_ALT = (KB_MOD_LEFTALT | KB_MOD_RIGHTALT)
};

struct kb_state {
	enum kb_mod_flags mods; /* KB_MOD_* held right now */
	enum input_led_flags locks; /* INPUT_LED_* locks that are on */
};

/**
 * @brief Update keyboard state with an event
 *
 * Modifiers follow the key being held. Locks toggle when the key is first pressed,
 * not on release or repeat.
 *
 * @param state The state
 * @param ev The event
 * @return true if the key was a modifier or lock key, and produces nothing else
 */
bool kb_state_update(struct kb_state* state, const struct input_event* ev);

/**
 * @brief Look up the character a key produces (US layout)
 *
 * Keys with no character (arrows, function keys, the keypad with Num Lock off)
 * return 0, the caller handles those by keycode. Enter gives '\r' and Backspace
 * gives DEL (0x7f).
 *
 * @param state The keyboard state
 * @param keycode The key
 *
 * @return The character, or zero if there is none
 */
char kb_keymap_lookup(const struct kb_state* state, unsigned int keycode);
