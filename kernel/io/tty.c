#include <crater/tty.h>
#include <crater/poll.h>
#include <crater/slab.h>
#include <crater/usercopy.h>
#include <crater/format.h>

#define TTY_CHUNK_SIZE 256
#define CTRL(c) ((c) & 0x1f)

static const struct termios default_termios = {
	.c_iflag = ICRNL | IMAXBEL,
	.c_oflag = OPOST | ONLCR,
	.c_cflag = B38400 | CS8 | CREAD | HUPCL,
	.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN,
	.c_line = 0,
	.c_cc = {
		[VINTR] = CTRL('C'),
		[VQUIT] = CTRL('\\'),
		[VERASE] = 0x7f,
		[VKILL] = CTRL('U'),
		[VEOF] = CTRL('D'),
		[VTIME] = 0,
		[VMIN] = 1,
		[VSWTC] = _POSIX_VDISABLE,
		[VSTART] = CTRL('Q'),
		[VSTOP] = CTRL('S'),
		[VSUSP] = CTRL('Z'),
		[VEOL] = _POSIX_VDISABLE,
		[VREPRINT] = CTRL('R'),
		[VDISCARD] = CTRL('O'),
		[VWERASE] = CTRL('W'),
		[VLNEXT] = CTRL('V'),
		[VEOL2] = _POSIX_VDISABLE
	}
};

static inline bool is_ctrl(unsigned char c) {
	return c < 0x20 || c == 0x7f;
}

static inline bool is_blank(unsigned char c) {
	return c == ' ' || c == '\t';
}

/* With IUTF8, the bytes after the first one of a character don't take up any space on the screen */
static inline bool is_continuation(const struct tty* tty, unsigned char c) {
	return (tty->termios.c_iflag & IUTF8) && (c & 0xc0) == 0x80;
}

static inline bool is_cc(const struct tty* tty, unsigned char c, int index) {
	return c != _POSIX_VDISABLE && c == tty->termios.c_cc[index];
}

static void tty_output(struct tty* tty, const char* buf, size_t count) {
	const tcflag_t oflag = tty->termios.c_oflag;
	if (!(oflag & OPOST)) {
		tty->ops->write(tty, buf, count);
		return;
	}

	char out[TTY_CHUNK_SIZE];
	size_t len = 0;
	for (size_t i = 0; i < count; i++) {
		if (len + 2 > sizeof(out)) {
			tty->ops->write(tty, out, len);
			len = 0;
		}

		unsigned char c = buf[i];
		switch (c) {
		case '\n':
			if (oflag & ONLCR) {
				out[len++] = '\r';
				tty->column = 0;
			} else if (oflag & ONLRET) {
				tty->column = 0;
			}
			break;
		case '\r':
			if ((oflag & ONOCR) && tty->column == 0)
				continue;
			if (oflag & OCRNL) {
				c = '\n';
				if (oflag & ONLRET)
					tty->column = 0;
			} else {
				tty->column = 0;
			}
			break;
		case '\t':
			tty->column = (tty->column | 7) + 1;
			break;
		case '\b':
			if (tty->column)
				tty->column--;
			break;
		default:
			if ((oflag & OLCUC) && c >= 'a' && c <= 'z')
				c -= 'a' - 'A';
			if (!is_ctrl(c) && !is_continuation(tty, c))
				tty->column++;
			break;
		}

		out[len++] = c;
	}

	if (len)
		tty->ops->write(tty, out, len);
}

static void tty_echo(struct tty* tty, unsigned char c) {
	if ((tty->termios.c_lflag & ECHOCTL) && is_ctrl(c) && c != '\t' && c != '\n') {
		const char seq[] = { '^', (char)(c ^ 0100) };
		tty_output(tty, seq, sizeof(seq));
	} else {
		tty_output(tty, (const char*)&c, 1);
	}
}

static void tty_bell(struct tty* tty) {
	if (tty->termios.c_iflag & IMAXBEL)
		tty_output(tty, "\a", 1);
}

/* How many columns a character from the line takes up when it's echoed at a certain column */
static unsigned int tty_echo_width(const struct tty* tty, unsigned char c, unsigned int column) {
	if (c == '\t')
		return ((column | 7) + 1) - column;
	if (is_ctrl(c))
		return (tty->termios.c_lflag & ECHOCTL) ? 2 : 0;
	return is_continuation(tty, c) ? 0 : 1;
}

static void tty_erase_char(struct tty* tty) {
	if (tty->line_len == 0)
		return;

	size_t start = tty->line_len - 1;
	while (start > 0 && is_continuation(tty, tty->line[start]))
		start--;

	const tcflag_t lflag = tty->termios.c_lflag;
	if ((lflag & ECHO) && (lflag & ECHOE)) {
		/* The width of a tab depends on where it starts, so walk the line to find out */
		unsigned int column = tty->line_column;
		for (size_t i = 0; i < start; i++)
			column += tty_echo_width(tty, tty->line[i], column);
		unsigned int width = 0;
		for (size_t i = start; i < tty->line_len; i++)
			width += tty_echo_width(tty, tty->line[i], column + width);

		while (width--)
			tty_output(tty, "\b \b", 3);
	} else if (lflag & ECHO) {
		tty_echo(tty, tty->termios.c_cc[VERASE]);
	}

	tty->line_len = start;
}

static void tty_erase_word(struct tty* tty) {
	while (tty->line_len && is_blank(tty->line[tty->line_len - 1]))
		tty_erase_char(tty);
	while (tty->line_len && !is_blank(tty->line[tty->line_len - 1]))
		tty_erase_char(tty);
}

static void tty_kill_line(struct tty* tty) {
	const tcflag_t lflag = tty->termios.c_lflag;
	if ((lflag & ECHO) && (lflag & ECHOK) && (lflag & ECHOKE) && (lflag & ECHOE)) {
		while (tty->line_len)
			tty_erase_char(tty);
		return;
	}

	tty->line_len = 0;
	if (lflag & ECHO) {
		tty_echo(tty, tty->termios.c_cc[VKILL]);
		if (lflag & ECHOK)
			tty_output(tty, "\n", 1);
	}
}

static void tty_reprint_line(struct tty* tty) {
	tty_echo(tty, tty->termios.c_cc[VREPRINT]);
	tty_output(tty, "\n", 1);
	tty->line_column = tty->column;
	for (size_t i = 0; i < tty->line_len; i++)
		tty_echo(tty, tty->line[i]);
}

static void tty_flush_input(struct tty* tty) {
	ringbuffer_clear(&tty->input);
	element_ringbuffer_clear(&tty->lines);
	tty->line_started = false;
	tty->line_left = 0;
	tty->line_len = 0;
	tty->lnext = false;
}

static bool tty_finish_line(struct tty* tty, unsigned char c, bool append) {
	const size_t len = tty->line_len + (append ? 1 : 0);
	if (ringbuffer_freespace(&tty->input) < len || element_ringbuffer_freespace(&tty->lines) == 0) {
		tty_bell(tty);
		return false;
	}

	/* The line always has room for the character that ends it, see tty_receive_literal() */
	if (append)
		tty->line[tty->line_len] = c;
	ringbuffer_write(&tty->input, tty->line, len);
	const u16 len16 = len;
	element_ringbuffer_write(&tty->lines, &len16, 1);

	tty->line_len = 0;
	return true;
}

static bool tty_receive_literal(struct tty* tty, unsigned char c) {
	const tcflag_t lflag = tty->termios.c_lflag;
	if (!(lflag & ICANON)) {
		if (ringbuffer_write(&tty->input, &c, 1) == 0) {
			tty_bell(tty);
			return false;
		}
		if (lflag & ECHO)
			tty_echo(tty, c);
		return true;
	}

	/* Leave room for the character that ends the line, both in the line and the input buffer */
	if (tty->line_len >= sizeof(tty->line) - 1 || ringbuffer_freespace(&tty->input) < tty->line_len + 2 || element_ringbuffer_freespace(&tty->lines) == 0) {
		tty_bell(tty);
		return false;
	}

	if (tty->line_len == 0)
		tty->line_column = tty->column;
	tty->line[tty->line_len++] = c;
	if (lflag & ECHO)
		tty_echo(tty, c);

	return false;
}

static void tty_receive_signal(struct tty* tty, unsigned char c) {
	/* TODO: Send SIGINT/SIGQUIT/SIGTSTP to the foreground process group when job control exists */
	const tcflag_t lflag = tty->termios.c_lflag;
	if (!(lflag & NOFLSH))
		tty_flush_input(tty);
	if (lflag & ECHO)
		tty_echo(tty, c);
}

static bool tty_receive(struct tty* tty, unsigned char c) {
	const tcflag_t iflag = tty->termios.c_iflag;
	const tcflag_t lflag = tty->termios.c_lflag;

	if (iflag & ISTRIP)
		c &= 0x7f;
	if ((iflag & IUCLC) && (lflag & IEXTEN) && c >= 'A' && c <= 'Z')
		c += 'a' - 'A';

	if (tty->lnext) {
		tty->lnext = false;
		return tty_receive_literal(tty, c);
	}

	if (c == '\r') {
		if (iflag & IGNCR)
			return false;
		if (iflag & ICRNL)
			c = '\n';
	} else if (c == '\n' && (iflag & INLCR)) {
		c = '\r';
	}

	if ((lflag & ISIG) && (is_cc(tty, c, VINTR) || is_cc(tty, c, VQUIT) || is_cc(tty, c, VSUSP))) {
		tty_receive_signal(tty, c);
		return false;
	}

	if (!(lflag & ICANON))
		return tty_receive_literal(tty, c);

	if (is_cc(tty, c, VERASE)) {
		tty_erase_char(tty);
		return false;
	}
	if (is_cc(tty, c, VKILL)) {
		tty_kill_line(tty);
		return false;
	}
	if (lflag & IEXTEN) {
		if (is_cc(tty, c, VWERASE)) {
			tty_erase_word(tty);
			return false;
		}
		if (is_cc(tty, c, VLNEXT)) {
			tty->lnext = true;
			if ((lflag & ECHO) && (lflag & ECHOCTL))
				tty_output(tty, "^\b", 2);
			return false;
		}
		if (is_cc(tty, c, VREPRINT) && (lflag & ECHO)) {
			tty_reprint_line(tty);
			return false;
		}
	}

	if (c == '\n') {
		if (lflag & (ECHO | ECHONL))
			tty_output(tty, "\n", 1);
		return tty_finish_line(tty, c, true);
	}
	if (is_cc(tty, c, VEOF)) /* The EOF character itself isn't a part of the line, an empty line is how read() sees the end of file */
		return tty_finish_line(tty, c, false);
	if (is_cc(tty, c, VEOL) || ((lflag & IEXTEN) && is_cc(tty, c, VEOL2))) {
		if (lflag & ECHO)
			tty_echo(tty, c);
		return tty_finish_line(tty, c, true);
	}

	return tty_receive_literal(tty, c);
}

void tty_input(struct tty* tty, const char* buf, size_t count) {
	bool readable = false;

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	if (!tty->hungup) {
		for (size_t i = 0; i < count; i++)
			readable |= tty_receive(tty, buf[i]);
	}
	spinlock_release_irq_restore(&tty->lock, &irq_flags);

	/* Readers check tty_can_read() with read_wq locked, so notifying with tty->lock held would be a lock order inversion */
	if (readable)
		poll_notify(&tty->read_wq, POLLIN | POLLRDNORM);
}

void tty_hangup(struct tty* tty) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	tty->hungup = true;
	spinlock_release_irq_restore(&tty->lock, &irq_flags);
	poll_notify(&tty->read_wq, POLLHUP);
}

static bool tty_can_read(struct tty* tty) {
	if (tty->hungup)
		return true;
	if (tty->termios.c_lflag & ICANON)
		return tty->line_started || element_ringbuffer_datacount(&tty->lines) != 0;
	return ringbuffer_datacount(&tty->input) != 0;
}

static bool tty_can_read_unlocked(struct tty* tty) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	const bool ret = tty_can_read(tty);
	spinlock_release_irq_restore(&tty->lock, &irq_flags);
	return ret;
}

static int tty_wait_until_readable(struct tty* tty, time_t us) {
	if (us < 0)
		return waitq_wait_event(&tty->read_wq, tty_can_read_unlocked(tty), NULL, NULL, THREAD_STATE_FLAG_INTERRUPTIBLE);
	return waitq_wait_event_timed(&tty->read_wq, tty_can_read_unlocked(tty), NULL, NULL, us, THREAD_STATE_FLAG_INTERRUPTIBLE);
}

/* Take input out of the buffer. In canonical mode this stops at the end of a line, and line_end is set when it's reached */
static size_t tty_take_input(struct tty* tty, char* buf, size_t count, bool* line_end) {
	*line_end = false;
	if (!(tty->termios.c_lflag & ICANON))
		return ringbuffer_read(&tty->input, buf, count);

	if (!tty->line_started) {
		u16 len;
		if (element_ringbuffer_read(&tty->lines, &len, 1) == 0)
			return 0;
		tty->line_started = true;
		tty->line_left = len;
	}

	count = ringbuffer_read(&tty->input, buf, MIN(count, tty->line_left));
	tty->line_left -= count;
	if (tty->line_left == 0) {
		tty->line_started = false;
		*line_end = true;
	}

	return count;
}

static int tty_read(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)cred;
	struct tty* tty = container_of(chrdev, struct tty, chrdev);

	const size_t wanted = uio->resid;
	size_t total = 0;
	while (uio->resid) {
		char buf[TTY_CHUNK_SIZE];
		bool line_end;

		unsigned long irq_flags;
		spinlock_acquire_irq_save(&tty->lock, &irq_flags);
		const size_t count = tty_take_input(tty, buf, MIN(sizeof(buf), uio->resid), &line_end);
		const bool hungup = tty->hungup;
		const bool canonical = tty->termios.c_lflag & ICANON;
		const cc_t vmin = tty->termios.c_cc[VMIN];
		const cc_t vtime = tty->termios.c_cc[VTIME];
		spinlock_release_irq_restore(&tty->lock, &irq_flags);

		if (count) {
			int err = uio_move(buf, count, uio);
			if (err)
				return err;
			total += count;
		}

		/* In canonical mode a read never returns more than one line, and an empty line (VEOF) is the end of file */
		if (line_end)
			break;
		if (count)
			continue;
		if (hungup)
			break;

		/*
		 * Nothing left to take. In canonical mode that can only mean that there is no line yet, so wait for one.
		 * Otherwise VMIN and VTIME decide: VMIN is how many bytes the read wants before it returns, and VTIME is
		 * a timeout in tenths of a second, either for the first byte (VMIN == 0) or between two bytes (VMIN > 0).
		 */
		time_t timeout = -1;
		if (!canonical) {
			if (vmin == 0) {
				if (total || vtime == 0)
					break;
				timeout = (time_t)vtime * 100000;
			} else {
				if (total >= MIN((size_t)vmin, wanted))
					break;
				if (vtime && total)
					timeout = (time_t)vtime * 100000;
			}
		}

		if (ioflags & VFS_FLAG_NONBLOCKING)
			return total ? 0 : -EAGAIN;

		int err = tty_wait_until_readable(tty, timeout);
		if (err == -ETIME)
			break;
		if (err)
			return err;
	}

	return 0;
}

static int tty_write(struct chrdev* chrdev, struct uio* uio, int ioflags, const struct cred* cred) {
	(void)ioflags;
	(void)cred;

	struct tty* tty = container_of(chrdev, struct tty, chrdev);
	if (unlikely(in_panic()))
		spinlock_release(&tty->lock);

	while (uio->resid) {
		unsigned long irq_flags;
		spinlock_acquire_irq_save(&tty->lock, &irq_flags);
		const bool hungup = tty->hungup;
		spinlock_release_irq_restore(&tty->lock, &irq_flags);
		if (hungup)
			return -EIO;

		/* Small chunks, so the lock isn't held (and interrupts aren't disabled) for the whole write */
		char buf[TTY_CHUNK_SIZE];
		const size_t count = MIN(sizeof(buf), uio->resid);
		int err = uio_move(buf, count, uio);
		if (err)
			return err;

		/* If the tty hung up in the meantime, the output just goes nowhere */
		spinlock_acquire_irq_save(&tty->lock, &irq_flags);
		if (!tty->hungup)
			tty_output(tty, buf, count);
		spinlock_release_irq_restore(&tty->lock, &irq_flags);
	}

	return 0;
}

static short tty_poll(struct chrdev* chrdev, struct poll_table* pt) {
	struct tty* tty = container_of(chrdev, struct tty, chrdev);
	poll_table_add(pt, &tty->read_wq);

	short events = 0;

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);

	/* Output is never buffered, so the tty is always writable until it hangs up */
	if (tty->hungup)
		events |= POLLHUP;
	else
		events |= POLLOUT | POLLWRNORM;

	if (tty->termios.c_lflag & ICANON) {
		if (tty->line_started || element_ringbuffer_datacount(&tty->lines) != 0)
			events |= POLLIN | POLLRDNORM;
	} else {
		/* A read() with VMIN > 1 and no timeout would still block with less than VMIN bytes */
		const cc_t vmin = tty->termios.c_cc[VMIN];
		const size_t needed = (tty->termios.c_cc[VTIME] == 0 && vmin > 1 && !tty->hungup) ? vmin : 1;
		if (ringbuffer_datacount(&tty->input) >= needed)
			events |= POLLIN | POLLRDNORM;
	}

	spinlock_release_irq_restore(&tty->lock, &irq_flags);
	return events;
}

static int tty_isatty(struct chrdev* chrdev) {
	(void)chrdev;
	return 0;
}

static int tty_gettty(struct chrdev* chrdev, struct tty** out) {
	struct tty* tty = container_of(chrdev, struct tty, chrdev);
	tty_hold(tty);
	*out = tty;
	return 0;
}

void tty_get_termios(struct tty* tty, struct termios* termios) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	*termios = tty->termios;
	spinlock_release_irq_restore(&tty->lock, &irq_flags);
}

void tty_set_termios(struct tty* tty, const struct termios* termios, bool flush_input) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);

	if (flush_input)
		tty_flush_input(tty);

	const bool was_canonical = tty->termios.c_lflag & ICANON;
	const bool canonical = termios->c_lflag & ICANON;
	tty->termios = *termios;

	if (was_canonical && !canonical) {
		/* Everything typed so far is just data now, and that includes the line that wasn't finished yet */
		ringbuffer_write(&tty->input, tty->line, tty->line_len);
		element_ringbuffer_clear(&tty->lines);
		tty->line_started = false;
		tty->line_left = 0;
		tty->line_len = 0;
		tty->lnext = false;
	} else if (!was_canonical && canonical) {
		/* Whatever wasn't read yet becomes a single line, there are no other lines at this point */
		const u16 len = ringbuffer_datacount(&tty->input);
		if (len)
			element_ringbuffer_write(&tty->lines, &len, 1);
	}

	spinlock_release_irq_restore(&tty->lock, &irq_flags);
	poll_notify(&tty->read_wq, POLLIN | POLLRDNORM);
}

void tty_get_winsize(struct tty* tty, struct winsize* winsize) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	*winsize = tty->winsize;
	spinlock_release_irq_restore(&tty->lock, &irq_flags);
}

void tty_set_winsize(struct tty* tty, const struct winsize* winsize) {
	/* TODO: Send SIGWINCH to the foreground process group when job control exists */
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&tty->lock, &irq_flags);
	tty->winsize = *winsize;
	spinlock_release_irq_restore(&tty->lock, &irq_flags);
}

static int tty_ioctl(struct chrdev* chrdev, unsigned long req, void __user* arg, const struct cred* cred) {
	(void)cred;
	struct tty* tty = container_of(chrdev, struct tty, chrdev);

	switch (req) {
	case TCGETS: {
		struct termios termios;
		tty_get_termios(tty, &termios);
		return usercopy_to_user(arg, &termios, sizeof(termios));
	}
	case TCSETS:
	case TCSETSW: /* Output is never buffered, so there is nothing to wait for */
	case TCSETSF: {
		struct termios termios;
		int err = usercopy_from_user(&termios, arg, sizeof(termios));
		if (err)
			return err;
		tty_set_termios(tty, &termios, req == TCSETSF);
		return 0;
	}
	case TCFLSH: {
		const unsigned long queue = (unsigned long)arg;
		if (queue != TCIFLUSH && queue != TCOFLUSH && queue != TCIOFLUSH)
			return -EINVAL;
		if (queue != TCOFLUSH) {
			unsigned long irq_flags;
			spinlock_acquire_irq_save(&tty->lock, &irq_flags);
			tty_flush_input(tty);
			spinlock_release_irq_restore(&tty->lock, &irq_flags);
		}
		return 0;
	}
	case TIOCGWINSZ: {
		struct winsize winsize;
		tty_get_winsize(tty, &winsize);
		return usercopy_to_user(arg, &winsize, sizeof(winsize));
	}
	case TIOCSWINSZ: {
		struct winsize winsize;
		int err = usercopy_from_user(&winsize, arg, sizeof(winsize));
		if (err)
			return err;
		tty_set_winsize(tty, &winsize);
		return 0;
	}
	case FIONREAD: {
		/* In canonical mode the line being edited isn't in the input buffer, so it's not counted */
		unsigned long irq_flags;
		spinlock_acquire_irq_save(&tty->lock, &irq_flags);
		const int count = ringbuffer_datacount(&tty->input);
		spinlock_release_irq_restore(&tty->lock, &irq_flags);
		return usercopy_to_user(arg, &count, sizeof(count));
	}
	}

	return -ENOTTY;
}

static void tty_inactive(struct chrdev* chrdev) {
	struct tty* tty = container_of(chrdev, struct tty, chrdev);
	if (tty->ops->destroy)
		tty->ops->destroy(tty);
	element_ringbuffer_destroy(&tty->lines);
	ringbuffer_destroy(&tty->input);
	kfree(tty);
}

static const struct chrdev_ops tty_chrdev_ops = {
	.open = NULL,
	.close = NULL,
	.read = tty_read,
	.write = tty_write,
	.ioctl = tty_ioctl,
	.poll = tty_poll,
	.isatty = tty_isatty,
	.gettty = tty_gettty,
	.inactive = tty_inactive
};

struct tty* tty_create(const struct tty_ops* ops, void* private) {
	if (!ops || !ops->write)
		return NULL;

	struct tty* tty = kzalloc(sizeof(*tty), MM_ZONE_NORMAL);
	if (!tty)
		return NULL;
	if (ringbuffer_init(&tty->input, TTY_INPUT_SIZE) != 0)
		goto err_input;
	if (element_ringbuffer_init(&tty->lines, TTY_LINES_MAX, sizeof(u16)) != 0)
		goto err_lines;

	tty->chrdev.ops = &tty_chrdev_ops;
	tty->chrdev.private = tty;
	atomic_store(&tty->chrdev.dead, false);
	atomic_store(&tty->chrdev.refcnt, 1);
	list_node_init(&tty->chrdev.link);

	tty->major = -1;
	tty->minor = -1;
	tty->ops = ops;
	tty->private = private;
	spinlock_init(&tty->lock);
	tty->termios = default_termios;
	waitq_init(&tty->read_wq);

	return tty;
err_lines:
	ringbuffer_destroy(&tty->input);
err_input:
	kfree(tty);
	return NULL;
}

int tty_get(int major, int minor, struct tty** out) {
	struct chrdev* tty_chrdev;
	int err = chrdev_get(major, minor, &tty_chrdev);
	if (err)
		return err;

	/* gettty() returns the TTY with a reference */
	struct tty* tty;
	err = CHRDEV_GETTTY(tty_chrdev, &tty);
	if (err == 0)
		*out = tty;

	chrdev_release(tty_chrdev);
	return err;
}

void tty_hold(struct tty* tty) {
	chrdev_hold(&tty->chrdev);
}

void tty_release(struct tty* tty) {
	chrdev_release(&tty->chrdev);
}

int tty_register(struct tty* tty, int major, int minor, const char* path, mode_t mode) {
	tty->major = major;
	tty->minor = minor;

	atomic_store(&tty->chrdev.unregister_allowed, false);
	int err = chrdev_register(&tty->chrdev, major, minor);
	if (err)
		goto err;

	const struct devfs_device_info i = { .vtype = VTYPE_CHDEV, .major = major, .minor = minor, .device.chrdev = &tty->chrdev };
	err = devfs_register(&i, path, mode);
	if (err) {
		atomic_store(&tty->chrdev.unregister_allowed, true);
		int err2 = chrdev_unregister(major, minor);
		bug(err2 != 0 && err2 != -ENXIO && err2 != -EPERM);
		goto err;
	}

	return 0;
err:
	tty->major = -1;
	tty->minor = -1;
	return err;
}

void tty_unregister(struct tty* tty) {
	tty_hangup(tty);

	const struct devfs_device_info i = { .vtype = VTYPE_CHDEV, .major = tty->major, .minor = tty->minor, .device.chrdev = &tty->chrdev };
	tty->major = -1;
	tty->minor = -1;
	atomic_store(&tty->chrdev.unregister_allowed, true);

	int err = chrdev_unregister(i.major, i.minor);
	bug(err != 0 && err != -ENXIO && err != -EPERM);
	err = devfs_unregister(&i);
	bug(err != 0 && err != -ENOENT && err != -ESTALE);
}
