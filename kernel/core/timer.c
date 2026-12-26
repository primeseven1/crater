#include <crater/timer.h>
#include <crater/init.h>
#include <crater/panic.h>
#include <crater/percpu.h>
#include <crater/time.h>
#include <crater/timekeeper.h>
#include <crater/printk.h>
#include <crater/irq.h>

static LIST_HEAD_DEFINE(driver_list);
static SPINLOCK_DEFINE(driver_list_lock);

static struct timer_desc* get_timer(int flags) {
	static const struct {
		int feat;
		int opt;
	} flag_pairs[] = {
		{ .feat = TIMER_FLAG_PERCPU, .opt = 1u << __TIMER_FLAG_PERCPU_BIT_OPTIONAL },
		{ .feat = TIMER_FLAG_HIGH_PRECISION, .opt = 1u << __TIMER_FLAG_HIGH_PRECISION_BIT_OPTIONAL }
	};

	struct timer_desc* ret = NULL;
	int best_score = -1;
	int required = 0;
	for (size_t i = 0; i < ARRAY_SIZE(flag_pairs); i++) {
		if ((flags & flag_pairs[i].feat) && !(flags & flag_pairs[i].opt))
			required |= flag_pairs[i].feat;
	}

	spinlock_acquire(&driver_list_lock);

	struct timer_desc* d;
	list_for_each_entry(d, &driver_list, link) {
		if ((d->flags & required) != required)
			continue;

		int score = 0;
		for (size_t i = 0; i < ARRAY_SIZE(flag_pairs); i++) {
			int feat = flag_pairs[i].feat;
			int opt = flag_pairs[i].opt;
			if ((flags & opt) && (d->flags & feat))
				score++;
		}

		if (score > best_score) {
			best_score = score;
			ret = d;
		}
	}

	spinlock_release(&driver_list_lock);
	return ret;
}

static struct timer_device* pick_device(int flags) {
	struct timer_desc* desc = get_timer(flags);
	if (!desc)
		return NULL;
	if (!(desc->flags & TIMER_FLAG_PERCPU))
		return atomic_load(&desc->global_device);

	struct timer_device* device;
	list_for_each_entry(device, &current_cpu()->timer.devices, link) {
		if (device->desc == desc)
			return device;
	}
	return NULL;
}

/* Program a timer device to trigger for the soonest event */
static void program(struct timer_device* device) {
	if (list_empty(&device->events)) {
		device->desc->ops->stop(device);
		return;
	}

	struct timer_event* first = list_first_entry(&device->events, struct timer_event, link);
	struct timespec delta = timespec_sub(first->expiration, time_fromboot());

	i64 delta_ns;
	if (ckd_timespec_ns(delta, &delta_ns))
		delta_ns = I64_MAX;

	device->desc->ops->program(device, (delta_ns > 0) ? delta_ns : 0);
}

/* Enqueue an event, returns true if the event is now the earliest. Device is expected to be locked */
static bool enqueue(struct timer_device* device, struct timer_event* event) {
	struct timer_event* pos;
	list_for_each_entry(pos, &device->events, link) {
		if (timespec_cmp(pos->expiration, event->expiration) > 0) {
			list_add_before(&pos->link, &event->link);
			break;
		}
	}
	if (!list_node_linked(&event->link))
		list_add_tail(&device->events, &event->link);

	atomic_store(&event->device, device);
	atomic_store(&event->state, TIMER_EVENT_STATE_PENDING);

	return list_is_first(&device->events, &event->link);
}

static bool detach(struct timer_event* event) {
	while (1) {
		const int state = atomic_load(&event->state);
		if (state == TIMER_EVENT_STATE_PENDING) {
			struct timer_device* device = atomic_load(&event->device);
			spinlock_acquire(&device->lock);
			if (atomic_load(&event->state) == TIMER_EVENT_STATE_PENDING && atomic_load(&event->device) == device) {
				list_remove(&event->link);
				atomic_store(&event->state, TIMER_EVENT_STATE_IDLE);
				spinlock_release(&device->lock);
				return true;
			}
			spinlock_release(&device->lock);
		} else if (state == TIMER_EVENT_STATE_QUEUED) {
			struct cpu* cpu = atomic_load(&event->cpu);
			spinlock_acquire(&cpu->timer.lock);
			if (atomic_load(&event->state) == TIMER_EVENT_STATE_QUEUED && atomic_load(&event->cpu) == cpu) {
				list_remove(&event->link);
				atomic_store(&event->state, TIMER_EVENT_STATE_IDLE);
				spinlock_release(&cpu->timer.lock);
				return true;
			}
			spinlock_release(&cpu->timer.lock);
		} else {
			return false;
		}

		/* The event moved while the lock was being acquired, try again */
		arch_cpu_relax();
	}
}

void timer_device_interrupt(struct timer_device* device) {
	struct cpu* cpu = current_cpu();
	bool raise = false;

	const struct timespec now = time_fromboot();

	spinlock_acquire(&device->lock);
	while (!list_empty(&device->events)) {
		struct timer_event* event = list_first_entry(&device->events, struct timer_event, link);
		if (timespec_cmp(event->expiration, now) > 0)
			break;

		list_remove(&event->link);
		if (event->flags & TIMER_EVENT_FLAG_HARDIRQ) {
			atomic_store(&event->cpu, cpu);
			atomic_store(&cpu->timer.hardirq_event, event);
			atomic_store(&event->state, TIMER_EVENT_STATE_IDLE);
			spinlock_release(&device->lock);

			event->handler(event);
			atomic_store(&cpu->timer.hardirq_event, NULL);

			spinlock_acquire(&device->lock);
		} else {
			spinlock_acquire(&cpu->timer.lock);
			atomic_store(&event->cpu, cpu);
			list_add_tail(&cpu->timer.softirq_queue, &event->link);
			atomic_store(&event->state, TIMER_EVENT_STATE_QUEUED);
			spinlock_release(&cpu->timer.lock);
			raise = true;
		}
	}

	program(device);
	spinlock_release(&device->lock);

	if (raise)
		softirq_raise(SOFTIRQ_TIMER);
}

void timer_event_init(struct timer_event* event, timer_event_handler_t handler, int flags) {
	atomic_store(&event->device, NULL);
	atomic_store(&event->cpu, NULL);
	event->expiration = (struct timespec){ .tv_sec = 0, .tv_nsec = 0 };
	event->handler = handler;
	event->flags = flags & (TIMER_FLAG_MASK | TIMER_FLAG_OPTIONAL_MASK);
	atomic_store(&event->state, TIMER_EVENT_STATE_IDLE);
	list_node_init(&event->link);
}

int timer_event_arm_abs(struct timer_event* event, struct timespec expiration) {
	if (!event || !event->handler || expiration.tv_sec < 0 || !timespec_valid(expiration))
		return -EINVAL;

	int err = 0;
	const unsigned long irq_flags = local_irq_save();

	struct timer_device* device = pick_device(event->flags);
	if (!device) {
		err = -ENODEV;
		goto out;
	}

	int expected = TIMER_EVENT_STATE_IDLE;
	if (!atomic_compare_exchange_strong(&event->state, &expected, TIMER_EVENT_STATE_ARMING)) {
		err = -EBUSY;
		goto out;
	}

	detach(event);
	spinlock_acquire(&device->lock);
	event->expiration = expiration;
	if (enqueue(device, event))
		program(device);
	spinlock_release(&device->lock);

out:
	local_irq_restore(irq_flags);
	return err;
}

int timer_event_arm(struct timer_event* event, struct timespec delay) {
	if (!event || !event->handler || delay.tv_sec < 0 || !timespec_valid(delay))
		return -EINVAL;

	struct timespec now = time_fromboot();
	if (ckd_timespec_add(now, delay, &delay))
		return -ERANGE;

	return timer_event_arm_abs(event, delay);
}

bool timer_event_cancel(struct timer_event* event) {
	const unsigned long irq_flags = local_irq_save();
	const bool ret = detach(event);
	local_irq_restore(irq_flags);
	return ret;
}

bool timer_event_cancel_sync(struct timer_event* event) {
	const bool ret = timer_event_cancel(event);

	struct cpu* cpu = atomic_load(&event->cpu);
	if (cpu) {
		while (atomic_load(&cpu->timer.hardirq_event) == event || atomic_load(&cpu->timer.softirq_event) == event)
			arch_cpu_relax();
	}

	return ret;
}

static void timer_softirq(void) {
	struct cpu* cpu = current_cpu();

	for (int i = 0; i < 8; i++) {
		unsigned long irq_flags;
		spinlock_acquire_irq_save(&cpu->timer.lock, &irq_flags);
		if (list_empty(&cpu->timer.softirq_queue)) {
			spinlock_release_irq_restore(&cpu->timer.lock, &irq_flags);
			return;
		}

		struct timer_event* event = list_first_entry(&cpu->timer.softirq_queue, struct timer_event, link);
		list_remove(&event->link);
		atomic_store(&cpu->timer.softirq_event, event);
		atomic_store(&event->state, TIMER_EVENT_STATE_IDLE);
		spinlock_release_irq_restore(&cpu->timer.lock, &irq_flags);

		event->handler(event);
		atomic_store(&cpu->timer.softirq_event, NULL);
	}

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&cpu->timer.lock, &irq_flags);
	const bool more = !list_empty(&cpu->timer.softirq_queue);
	spinlock_release_irq_restore(&cpu->timer.lock, &irq_flags);
	if (more)
		softirq_raise(SOFTIRQ_TIMER);
}

int timer_device_register(struct timer_desc* desc, struct timer_device* device) {
	if (!desc || !device)
		return -EINVAL;

	device->desc = desc;
	spinlock_init(&device->lock);
	list_head_init(&device->events);
	list_node_init(&device->link);

	if (desc->flags & TIMER_FLAG_PERCPU) {
		unsigned long irq_flags = local_irq_save();
		struct cpu* cpu = current_cpu();

		struct timer_device* it;
		list_for_each_entry(it, &cpu->timer.devices, link) {
			if (it->desc == desc) {
				local_irq_restore(irq_flags);
				return -EEXIST;
			}
		}

		device->cpu = cpu;
		list_add_tail(&cpu->timer.devices, &device->link);
		local_irq_restore(irq_flags);
	} else {
		device->cpu = NULL;
		struct timer_device* expected = NULL;
		if (!atomic_compare_exchange_strong(&desc->global_device, &expected, device))
			return -EEXIST;
	}

	return 0;
}

static void add_driver(struct timer_desc* driver) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&driver_list_lock, &irq_flags);
	list_add(&driver_list, &driver->link);
	spinlock_release_irq_restore(&driver_list_lock, &irq_flags);
}

static bool driver_list_empty(void) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&driver_list_lock, &irq_flags);
	const bool ret = list_empty(&driver_list);
	spinlock_release_irq_restore(&driver_list_lock, &irq_flags);
	return ret;
}

static int init_driver(struct timer_desc* desc) {
	if (desc->probe_dependencies)
		init_task_run_array(desc->probe_dependencies);
	if (!desc->ops->probe())
		return -ENODEV;

	if (likely(desc->init_dependencies))
		init_task_run_array(desc->init_dependencies);
	else
		printk(PRINTK_WARN "timer: %s has no init dependencies\n", desc->name);

	return desc->ops->init(desc);
}

extern struct timer_desc _ld_kernel_timers_start[];
extern struct timer_desc _ld_kernel_timers_end[];

static u32 __atomic cpus_done = atomic_init(0);

static void timer_cpu_init(void) {
	struct cpu* cpu = current_cpu();
	list_head_init(&cpu->timer.devices);
	list_head_init(&cpu->timer.softirq_queue);
	atomic_store(&cpu->timer.hardirq_event, NULL);
	atomic_store(&cpu->timer.softirq_event, NULL);
	spinlock_init(&cpu->timer.lock);
}

static void timers_percpu_init(void) {
	for (struct timer_desc* d = _ld_kernel_timers_start; d < _ld_kernel_timers_end; d++) {
		if (!(d->flags & TIMER_FLAG_PERCPU))
			continue;

		/* Only make the driver available once every CPU has a device */
		if (init_driver(d) == 0) {
			if (atomic_add_fetch(&d->cpus_initialized, 1) == arch_get_cpu_count())
				add_driver(d);
		}
	}

	if (unlikely(atomic_add_fetch(&cpus_done, 1) == arch_get_cpu_count() && driver_list_empty()))
		panic("No timers\n");
}

static void timers_ap_init(void) {
	timer_cpu_init();
	timers_percpu_init();
}

static void timers_init(void) {
	timer_cpu_init();
	softirq_register(SOFTIRQ_TIMER, timer_softirq);

	for (struct timer_desc* d = _ld_kernel_timers_start; d < _ld_kernel_timers_end; d++) {
		list_node_init(&d->link);
		if (d->flags & TIMER_FLAG_PERCPU)
			continue;

		if (init_driver(d) == 0) {
			if (atomic_load(&d->global_device))
				add_driver(d);
			else
				printk(PRINTK_WARN "timer: %s initialized without registering a device\n", d->name);
		}
	}

	timers_percpu_init();
}

INIT_TASK_DECLARE(heap_init_task);
INIT_TASK_DEFINE(timers_init_task, INIT_TASK_SCOPE_BSP, timers_init, &heap_init_task);
INIT_TASK_DEFINE(timers_ap_init_task, INIT_TASK_SCOPE_AP, timers_ap_init, &timers_init_task);
