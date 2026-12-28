#include <crater/input.h>
#include <crater/kthread.h>
#include <crater/semaphore.h>
#include <crater/mutex.h>
#include <crater/timekeeper.h>
#include <crater/ringbuffer.h>
#include <crater/printk.h>
#include <crater/panic.h>

#define INPUT_QUEUE_SIZE 512

/* What a driver queues. The worker turns these into a struct input_event */
struct input_raw_event {
	struct input_device* dev;
	unsigned int keycode;
	bool pressed;
	struct timespec time;
};

/* Protects both lists. Handler callbacks run with it held. */
static MUTEX_DEFINE(input_mtx);
static LIST_HEAD_DEFINE(device_list);
static LIST_HEAD_DEFINE(handler_list); /* Sorted by priority */

static struct element_ringbuffer queue;
static SPINLOCK_DEFINE(queue_lock);

static struct semaphore pending_sem = SEMAPHORE_INITIALIZER(pending_sem, 0); /* Signaled for every queued event */
#define BITS_PER_ULONG (sizeof(unsigned long) * 8)

static inline bool test_key(const unsigned long* bitmap, unsigned int keycode) {
	return bitmap[keycode / BITS_PER_ULONG] & (1ul << (keycode % BITS_PER_ULONG));
}

static inline void set_key(unsigned long* bitmap, unsigned int keycode, bool down) {
	const unsigned long bit = 1ul << (keycode % BITS_PER_ULONG);
	if (down)
		bitmap[keycode / BITS_PER_ULONG] |= bit;
	else
		bitmap[keycode / BITS_PER_ULONG] &= ~bit;
}

void input_report_key(struct input_device* dev, unsigned int keycode, bool pressed) {
	if (keycode == KEYCODE_RESERVED || keycode >= KEYCODE_COUNT)
		return;

	const struct input_raw_event raw = { .dev = dev, .keycode = keycode, .pressed = pressed, .time = time_fromboot() };

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&queue_lock, &irq_flags);
	const bool queued = element_ringbuffer_write(&queue, &raw, 1) == 1;
	spinlock_release_irq_restore(&queue_lock, &irq_flags);

	if (queued)
		semaphore_signal(&pending_sem);
}

bool input_key_down(const struct input_device* dev, unsigned int keycode) {
	if (keycode >= KEYCODE_COUNT)
		return false;
	return test_key(dev->keys_down, keycode);
}

void input_set_leds(struct input_device* dev, enum input_led_flags leds) {
	if (dev->leds == leds)
		return;
	dev->leds = leds;
	if (dev->ops && dev->ops->set_leds)
		dev->ops->set_leds(dev, leds);
}

void input_set_leds_all(enum input_led_flags leds) {
	struct input_device* dev;
	list_for_each_entry(dev, &device_list, link)
		input_set_leds(dev, leds);
}

static void dispatch(struct input_device* dev, const struct input_event* ev) {
	struct input_handler* handler;
	list_for_each_entry(handler, &handler_list, link) {
		if (handler->event && handler->event(handler, dev, ev))
			break;
	}
}

/* Called with input_mtx held */
static void process_queue(void) {
	while (1) {
		struct input_raw_event raw;
		unsigned long irq_flags;
		spinlock_acquire_irq_save(&queue_lock, &irq_flags);
		const size_t count = element_ringbuffer_read(&queue, &raw, 1);
		spinlock_release_irq_restore(&queue_lock, &irq_flags);
		if (count == 0)
			break;

		/* Key state is only kept here, so handlers always see it match the event */
		struct input_device* dev = raw.dev;
		const bool was_down = test_key(dev->keys_down, raw.keycode);
		struct input_event ev = { .keycode = raw.keycode, .time = raw.time };
		if (raw.pressed) {
			ev.action = was_down ? INPUT_KEY_REPEATED : INPUT_KEY_PRESSED;
		} else {
			if (!was_down)
				continue; /* A release we never saw the press for */
			ev.action = INPUT_KEY_RELEASED;
		}
		set_key(dev->keys_down, raw.keycode, raw.pressed);

		dispatch(dev, &ev);
	}
}

static int input_worker(void* arg) {
	(void)arg;
	while (1) {
		semaphore_wait(&pending_sem, NULL, 0);
		mutex_acquire(&input_mtx);
		process_queue();
		mutex_release(&input_mtx);
	}

	return 0;
}

int input_device_register(struct input_device* dev) {
	for (size_t i = 0; i < ARRAY_SIZE(dev->keys_down); i++)
		dev->keys_down[i] = 0;
	dev->leds = 0;
	list_node_init(&dev->link);

	mutex_acquire(&input_mtx);

	list_add_tail(&device_list, &dev->link);
	struct input_handler* handler;
	list_for_each_entry(handler, &handler_list, link) {
		if (handler->connect)
			handler->connect(handler, dev);
	}

	mutex_release(&input_mtx);
	printk(PRINTK_INFO "input: Registered %s\n", dev->name);
	return 0;
}

void input_device_unregister(struct input_device* dev) {
	mutex_acquire(&input_mtx);

	/* Deliver what it already reported, so nothing left in the queue points to it */
	process_queue();

	struct input_handler* handler;
	list_for_each_entry(handler, &handler_list, link) {
		if (handler->disconnect)
			handler->disconnect(handler, dev);
	}
	list_remove(&dev->link);
	mutex_release(&input_mtx);
}

void input_handler_register(struct input_handler* handler) {
	list_node_init(&handler->link);

	mutex_acquire(&input_mtx);

	/* Insert before the first handler with a lower priority, so equal priorities keep their order */
	struct input_handler* pos;
	struct list_node* before = &handler_list.node;
	list_for_each_entry(pos, &handler_list, link) {
		if (pos->prio < handler->prio) {
			before = &pos->link;
			break;
		}
	}
	list_add_before(before, &handler->link);

	struct input_device* dev;
	list_for_each_entry(dev, &device_list, link) {
		if (handler->connect)
			handler->connect(handler, dev);
	}

	mutex_release(&input_mtx);
}

void input_handler_unregister(struct input_handler* handler) {
	mutex_acquire(&input_mtx);
	struct input_device* dev;
	list_for_each_entry(dev, &device_list, link) {
		if (handler->disconnect)
			handler->disconnect(handler, dev);
	}
	list_remove(&handler->link);
	mutex_release(&input_mtx);
}

static void input_init(void) {
	int err = element_ringbuffer_init(&queue, INPUT_QUEUE_SIZE, sizeof(struct input_raw_event));
	if (err) {
		if (err == -ENOMEM)
			out_of_memory();
		else
			panic("input_init() failed: %d\n", err);
	}

	struct thread* thread = kthread_create(0, input_worker, NULL, "input");
	if (!thread)
		out_of_memory();
	bug(kthread_run(thread, SCHED_PRIO_MAX) != 0);
}

INIT_TASK_DECLARE(kthread_init_task, heap_init_task);
INIT_TASK_DEFINE(input_init_task, INIT_TASK_SCOPE_BSP, input_init, &kthread_init_task, &heap_init_task);
