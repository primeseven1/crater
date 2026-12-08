#pragma once

#include <crater/device.h>
#include <crater/termios.h>
#include <crater/ringbuffer.h>
#include <crater/waitq.h>
#include <crater/spinlock.h>

#define TTY_INPUT_SIZE 4096 /* Size of the input buffer */
#define TTY_LINE_MAX 1024 /* The longest line in canonical mode, including the newline */
#define TTY_LINES_MAX 256 /* How many finished lines can be waiting to be read */

struct tty;

struct tty_ops {
	void (*write)(struct tty*, const char* buf, size_t count);
	void (*destroy)(struct tty*);
};

struct tty {
	struct chrdev chrdev;
	int major, minor;
	const struct tty_ops* ops;
	void* private;
	spinlock_t lock; /* Protects everything below, except for read_wq */
	struct termios termios;
	struct winsize winsize;
	bool hungup;
	struct ringbuffer input; /* What read() takes from. In canonical mode only finished lines are in here */
	struct element_ringbuffer lines; /* Canonical mode: The length (u16) of every finished line in the input buffer */
	bool line_started; /* Canonical mode: A read() took a part of a line, line_left is what remains of it */
	size_t line_left;
	char line[TTY_LINE_MAX]; /* Canonical mode: The line being edited */
	size_t line_len;
	unsigned int line_column; /* The output column where the line being edited starts */
	bool lnext; /* The next character is taken literally (VLNEXT) */
	unsigned int column; /* Output column, used for tabs and erasing */
	struct waitq read_wq; /* Woken when there is something to read, or when the tty hangs up */
};

/**
 * @brief Create a tty
 *
 * The tty starts out in canonical mode with echo, like a regular terminal.
 * The caller owns a reference to the tty, which is dropped with tty_release().
 *
 * @param ops The driver operations, write is required
 * @param private Driver data, stored in tty->private
 *
 * @return The new tty, NULL if out of memory or if ops is invalid
 */
struct tty* tty_create(const struct tty_ops* ops, void* private);

/**
 * @brief Get a TTY from the major and minor numbers
 *
 * @param[in] major The major number
 * @param[in] minor The minor number
 * @param[out] out Where to store the resulting TTY
 *
 * @retval -ENOTTY Device is not a TTY
 * @retval -ENXIO Device does not exist at all
 */
int tty_get(int major, int minor, struct tty** out);

/**
 * @brief Acquire a TTY reference
 * @param tty The TTY
 */
void tty_hold(struct tty* tty);

/**
 * @brief Drop a reference to a tty
 *
 * The tty is freed once the last reference is gone, which includes the references from open files.
 * If the tty was registered, it needs to be unregistered with tty_unregister() first.
 *
 * @param tty The tty
 */
void tty_release(struct tty* tty);

/**
 * @brief Register a tty as a character device
 *
 * @param tty The tty
 * @param major The major device number
 * @param minor The minor device number
 * @param path The devfs path, or NULL to not create one
 * @param mode The file mode
 *
 * @retval 0 Successful
 * @retval -EINVAL Bad device numbers
 * @retval -EEXIST A device with the same major/minor (or path) exists already
 */
int tty_register(struct tty* tty, int major, int minor, const char* path, mode_t mode);

/**
 * @brief Hang up a tty and unregister its character device
 *
 * Files that still have the tty open keep working like they do after tty_hangup().
 *
 * @param tty The tty
 */
void tty_unregister(struct tty* tty);

/**
 * @brief Give input from the device to a tty
 *
 * This runs the input through the line discipline (line editing, echo, etc), and wakes up readers and pollers
 * when there is something for them to read. Safe to call from an interrupt context.
 *
 * @param tty The tty
 * @param buf The bytes that were received
 * @param count The number of bytes
 */
void tty_input(struct tty* tty, const char* buf, size_t count);

/**
 * @brief Hang up a tty
 *
 * After a hangup, input is ignored, read() returns what is left in the buffer and then end of file,
 * write() fails with -EIO, and poll() reports POLLHUP.
 *
 * @param tty The tty
 */
void tty_hangup(struct tty* tty);

/**
 * @brief Get the termios settings of a tty
 *
 * @param tty The tty
 * @param termios Where to store the settings
 */
void tty_get_termios(struct tty* tty, struct termios* termios);

/**
 * @brief Change the termios settings of a tty
 *
 * When canonical mode is turned off, everything typed so far (including the unfinished line) can be read right away.
 * When it is turned on, whatever is still unread counts as one line.
 *
 * @param tty The tty
 * @param termios The new settings
 * @param flush_input Throw away all of the input that hasn't been read first
 */
void tty_set_termios(struct tty* tty, const struct termios* termios, bool flush_input);

/**
 * @brief Get the window size of a tty
 *
 * @param tty The tty
 * @param winsize Where to store the window size
 */
void tty_get_winsize(struct tty* tty, struct winsize* winsize);

/**
 * @brief Set the window size of a tty
 *
 * @param tty The tty
 * @param winsize The new window size
 */
void tty_set_winsize(struct tty* tty, const struct winsize* winsize);
