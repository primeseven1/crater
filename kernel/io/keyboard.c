#include <crater/input.h>

static const char keymap_normal[KEYCODE_COUNT] = {
	[KEYCODE_A] = 'a',
	[KEYCODE_B] = 'b',
	[KEYCODE_C] = 'c',
	[KEYCODE_D] = 'd',
	[KEYCODE_E] = 'e',
	[KEYCODE_F] = 'f',
	[KEYCODE_G] = 'g',
	[KEYCODE_H] = 'h',
	[KEYCODE_I] = 'i',
	[KEYCODE_J] = 'j',
	[KEYCODE_K] = 'k',
	[KEYCODE_L] = 'l',
	[KEYCODE_M] = 'm',
	[KEYCODE_N] = 'n',
	[KEYCODE_O] = 'o',
	[KEYCODE_P] = 'p',
	[KEYCODE_Q] = 'q',
	[KEYCODE_R] = 'r',
	[KEYCODE_S] = 's',
	[KEYCODE_T] = 't',
	[KEYCODE_U] = 'u',
	[KEYCODE_V] = 'v',
	[KEYCODE_W] = 'w',
	[KEYCODE_X] = 'x',
	[KEYCODE_Y] = 'y',
	[KEYCODE_Z] = 'z',
	[KEYCODE_1] = '1',
	[KEYCODE_2] = '2',
	[KEYCODE_3] = '3',
	[KEYCODE_4] = '4',
	[KEYCODE_5] = '5',
	[KEYCODE_6] = '6',
	[KEYCODE_7] = '7',
	[KEYCODE_8] = '8',
	[KEYCODE_9] = '9',
	[KEYCODE_0] = '0',
	[KEYCODE_MINUS] = '-',
	[KEYCODE_EQUAL] = '=',
	[KEYCODE_LEFTBRACE] = '[',
	[KEYCODE_RIGHTBRACE] = ']',
	[KEYCODE_SEMICOLON] = ';',
	[KEYCODE_APOSTROPHE] = '\'',
	[KEYCODE_GRAVE] = '`',
	[KEYCODE_BACKSLASH] = '\\',
	[KEYCODE_COMMA] = ',',
	[KEYCODE_DOT] = '.',
	[KEYCODE_SLASH] = '/',
	[KEYCODE_SPACE] = ' ',
	[KEYCODE_TAB] = '\t',
	[KEYCODE_ENTER] = '\r',
	[KEYCODE_BACKSPACE] = 0x7f,
	[KEYCODE_ESCAPE] = 0x1b,
	[KEYCODE_KEYPADASTERISK] = '*',
	[KEYCODE_KEYPADMINUS] = '-',
	[KEYCODE_KEYPADPLUS] = '+',
	[KEYCODE_KEYPADSLASH] = '/',
	[KEYCODE_KEYPADENTER] = '\r',
};

static const char keymap_shift[KEYCODE_COUNT] = {
	[KEYCODE_A] = 'A',
	[KEYCODE_B] = 'B',
	[KEYCODE_C] = 'C',
	[KEYCODE_D] = 'D',
	[KEYCODE_E] = 'E',
	[KEYCODE_F] = 'F',
	[KEYCODE_G] = 'G',
	[KEYCODE_H] = 'H',
	[KEYCODE_I] = 'I',
	[KEYCODE_J] = 'J',
	[KEYCODE_K] = 'K',
	[KEYCODE_L] = 'L',
	[KEYCODE_M] = 'M',
	[KEYCODE_N] = 'N',
	[KEYCODE_O] = 'O',
	[KEYCODE_P] = 'P',
	[KEYCODE_Q] = 'Q',
	[KEYCODE_R] = 'R',
	[KEYCODE_S] = 'S',
	[KEYCODE_T] = 'T',
	[KEYCODE_U] = 'U',
	[KEYCODE_V] = 'V',
	[KEYCODE_W] = 'W',
	[KEYCODE_X] = 'X',
	[KEYCODE_Y] = 'Y',
	[KEYCODE_Z] = 'Z',
	[KEYCODE_1] = '!',
	[KEYCODE_2] = '@',
	[KEYCODE_3] = '#',
	[KEYCODE_4] = '$',
	[KEYCODE_5] = '%',
	[KEYCODE_6] = '^',
	[KEYCODE_7] = '&',
	[KEYCODE_8] = '*',
	[KEYCODE_9] = '(',
	[KEYCODE_0] = ')',
	[KEYCODE_MINUS] = '_',
	[KEYCODE_EQUAL] = '+',
	[KEYCODE_LEFTBRACE] = '{',
	[KEYCODE_RIGHTBRACE] = '}',
	[KEYCODE_SEMICOLON] = ':',
	[KEYCODE_APOSTROPHE] = '"',
	[KEYCODE_GRAVE] = '~',
	[KEYCODE_BACKSLASH] = '|',
	[KEYCODE_COMMA] = '<',
	[KEYCODE_DOT] = '>',
	[KEYCODE_SLASH] = '?',
	[KEYCODE_SPACE] = ' ',
	[KEYCODE_TAB] = '\t',
	[KEYCODE_ENTER] = '\r',
	[KEYCODE_BACKSPACE] = 0x7f,
	[KEYCODE_ESCAPE] = 0x1b,
	[KEYCODE_KEYPADASTERISK] = '*',
	[KEYCODE_KEYPADMINUS] = '-',
	[KEYCODE_KEYPADPLUS] = '+',
	[KEYCODE_KEYPADSLASH] = '/',
	[KEYCODE_KEYPADENTER] = '\r',
};

/* Keypad keys that are digits with Num Lock on, and navigation keys without it */
static const char keymap_keypad[KEYCODE_COUNT] = {
	[KEYCODE_KEYPAD7] = '7', [KEYCODE_KEYPAD8] = '8', [KEYCODE_KEYPAD9] = '9',
	[KEYCODE_KEYPAD4] = '4', [KEYCODE_KEYPAD5] = '5', [KEYCODE_KEYPAD6] = '6',
	[KEYCODE_KEYPAD1] = '1', [KEYCODE_KEYPAD2] = '2', [KEYCODE_KEYPAD3] = '3',
	[KEYCODE_KEYPAD0] = '0', [KEYCODE_KEYPADDOT] = '.'
};

static const enum kb_mod_flags modifier_flags[KEYCODE_COUNT] = {
	[KEYCODE_LEFTSHIFT] = KB_MOD_LEFTSHIFT,
	[KEYCODE_RIGHTSHIFT] = KB_MOD_RIGHTSHIFT,
	[KEYCODE_LEFTCTRL] = KB_MOD_LEFTCTRL,
	[KEYCODE_RIGHTCTRL] = KB_MOD_RIGHTCTRL,
	[KEYCODE_LEFTALT] = KB_MOD_LEFTALT,
	[KEYCODE_RIGHTALT] = KB_MOD_RIGHTALT
};

static const enum input_led_flags lock_flags[KEYCODE_COUNT] = {
	[KEYCODE_CAPSLOCK] = INPUT_LED_CAPSLOCK,
	[KEYCODE_NUMLOCK] = INPUT_LED_NUMLOCK,
	[KEYCODE_SCROLLLOCK] = INPUT_LED_SCROLLLOCK
};

bool kb_state_update(struct kb_state* state, const struct input_event* ev) {
	if (ev->keycode >= KEYCODE_COUNT)
		return false;

	const unsigned int mod = modifier_flags[ev->keycode];
	if (mod) {
		if (ev->action == INPUT_KEY_RELEASED)
			state->mods &= ~mod;
		else
			state->mods |= mod;
		return true;
	}

	const unsigned int lock = lock_flags[ev->keycode];
	if (lock) {
		/* Only the first press toggles, a release or a held key doesn't */
		if (ev->action == INPUT_KEY_PRESSED)
			state->locks ^= lock;
		return true;
	}

	return false;
}

char kb_keymap_lookup(const struct kb_state* state, unsigned int keycode) {
	if (keycode >= KEYCODE_COUNT)
		return '\0';

	if (keymap_keypad[keycode])
		return (state->locks & INPUT_LED_NUMLOCK) ? keymap_keypad[keycode] : '\0';

	bool shift = state->mods & KB_MOD_SHIFT;
	const char c = keymap_normal[keycode];
	if (c >= 'a' && c <= 'z' && (state->locks & INPUT_LED_CAPSLOCK))
		shift = !shift;

	return (unsigned char)(shift ? keymap_shift[keycode] : c);
}
