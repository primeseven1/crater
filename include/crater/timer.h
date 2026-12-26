#pragma once

#include <crater/init.h>
#include <crater/list.h>
#include <crater/spinlock.h>
#include <crater/time.h>

#define __TIMER_FLAG_PERCPU_BIT 0u
#define __TIMER_FLAG_PERCPU_BIT_OPTIONAL 1u
#define __TIMER_FLAG_HIGH_PRECISION_BIT 2u
#define __TIMER_FLAG_HIGH_PRECISION_BIT_OPTIONAL 3u
#define __TIMER_EVENT_FLAG_HARDIRQ 4u

#define TIMER_FLAG_PERCPU (1u << __TIMER_FLAG_PERCPU_BIT)
#define TIMER_FLAG_HIGH_PRECISION (1u << __TIMER_FLAG_HIGH_PRECISION_BIT)
#define TIMER_EVENT_FLAG_HARDIRQ (1u << __TIMER_EVENT_FLAG_HARDIRQ)
#define TIMER_FLAG_MASK (TIMER_FLAG_PERCPU | TIMER_FLAG_HIGH_PRECISION | TIMER_EVENT_FLAG_HARDIRQ)
#define TIMER_FLAG_OPTIONAL(f) (f | (1u << (__##f##_BIT_OPTIONAL))) /* usage: TIMER_FLAG_OPTIONAL(TIMER_FLAG_*) */
#define TIMER_FLAG_OPTIONAL_MASK ((1u << __TIMER_FLAG_PERCPU_BIT_OPTIONAL) | (1u << __TIMER_FLAG_HIGH_PRECISION_BIT_OPTIONAL))
#define TIMER_FLAG_IS_OPTIONAL(x, f) (!!(x & (1u << (__##f##_BIT_OPTIONAL)))) /* usage: TIMER_FLAG_IS_OPTIONAL(flags, TIMER_FLAG_*) */

#define TIMER_EVENT_STATE_IDLE 0
#define TIMER_EVENT_STATE_ARMING 1
#define TIMER_EVENT_STATE_PENDING 2
#define TIMER_EVENT_STATE_QUEUED 3

#define __timer __attribute__((section(".timers"), used, aligned(8)))

struct cpu;
struct timer_desc;
struct timer_event;

typedef void (*timer_event_handler_t)(struct timer_event*);

struct timer_device {
	const struct timer_desc* desc;
	struct cpu* cpu; /* Set by timer_device_register() for per-CPU drivers, otherwise NULL */
	void* private; /* For the driver */
	spinlock_t lock;
	struct list_head events;
	struct list_node link;
};

struct timer_ops {
	bool (*probe)(void); /* Check if a timer exists */
	int (*init)(struct timer_desc*); /* Initialize the timer. For percpu timers, this is called for every CPU */
	void (*program)(struct timer_device*, i64 ns); /* Make the timer trigger `ns` nanoseconds from now */
	void (*stop)(struct timer_device*); /* Stop the device from interrupting */
};

struct timer_desc {
	const char* name; /* Name of the timer */
	int flags; /* TIMER_FLAG_* flags */
	const struct timer_ops* ops; /* Operations for the driver */
	struct init_task** probe_dependencies, **init_dependencies; /* Dependencies needed to probe and initialize the driver */
	struct timer_device* __atomic global_device; /* NULL for per-cpu timers */
	unsigned long __atomic cpus_initialized; /* Number of CPU's that have initialized this timer, only relevant for per-cpu timers */
	struct list_node link;
};

struct timer_event {
	struct timer_device* __atomic device; /* Device that controls this event */
	struct cpu* __atomic cpu; /* CPU that last queued or ran this event */
	struct timespec expiration; /* Since boot */
	timer_event_handler_t handler; /* Callback function */
	int __atomic state; /* Idle, pending, or queued */
	int flags; /* TIMER_FLAG_* and TIMER_EVENT_FLAG_* flags */
	struct list_node link;
};

#define TIMER_EVENT_DEFINE(n, h, f) struct timer_event n = { \
	.device = atomic_init(NULL), .cpu = atomic_init(NULL), \
	.expiration = { .tv_sec = 0, .tv_nsec = 0 }, .handler = (h), .state = atomic_init(TIMER_EVENT_STATE_IDLE), \
	.flags = ((f) & (TIMER_FLAG_MASK | TIMER_FLAG_OPTIONAL_MASK)), .link = LIST_NODE_INITIALIZER \
}

/**
 * @brief Register a timer device
 *
 * @param desc The device descriptor
 * @param device The device to register
 *
 * @retval 0 Successful
 * @retval -EEXIST Device already exists for the descriptor
 * @retval -EINVAL desc or device is NULL
 */
int timer_device_register(struct timer_desc* desc, struct timer_device* device);

/**
 * @brief Called when a device triggers an interrupt
 *
 * This function runs all expired hardirq events registered with this device.
 * Otherwise it defers them to the timer softirq.
 *
 * @param device The device that caused the interrupt
 */
void timer_device_interrupt(struct timer_device* device);

/**
 * @brief Initialize a timer event
 *
 * @param event The event
 * @param handler The handler for the event
 * @param flags Timer flags
 */
void timer_event_init(struct timer_event* event, timer_event_handler_t handler, int flags);

/**
 * @brief Arm a timer event
 *
 * @param event The event
 * @param expiration When to trigger, as time since boot. Triggers as soon as possible if already passed
 *
 * @retval -EINVAL event is NULL, has no handler, or the expiration is less than zero (or invalid)
 * @retval -ENODEV No timer available to support the flags the event needs (eg. A high precision event, but there are no high precision timers)
 * @retval -EBUSY Event already armed
 * @retval 0 Successful
 */
int timer_event_arm_abs(struct timer_event* event, struct timespec expiration);

/**
 * @brief Arm a timer event
 *
 * @param event The event
 * @param delay The delay before the event is triggered
 *
 * @see timer_event_arm_abs()
 *
 * @retval -EINVAL event is NULL, has no handler, or the delay is not a valid timespec, or less than 0
 * @retval -ENODEV No timer available to support the flags the event needs (eg. A high precision event, but there are no high precision timers)
 * @retval -ERANGE The expiration is too big to represent time_fromboot() + delay
 * @retval -EBUSY Event already armed
 * @retval 0 Successful
 */
int timer_event_arm(struct timer_event* event, struct timespec delay);

/**
 * @brief Cancel a timer event
 * @param event The event to cancel
 * @retval true The event was pending or queued, and the callback will NOT run
 * @retval false The event was NOT pending or queued
 */
bool timer_event_cancel(struct timer_event* event);

/**
 * @brief Cancel a timer event and wait for its callback to finish
 *
 * Must not be called from the event's own handler, or while holding a lock that
 * the handler or hardirq might acquire.
 *
 * Do not use this function on events that get re-armed by their own handler, or that can be armed
 * by another CPU while the handler is running. The event may stay armed or the handler might still be
 * running on return.
 *
 * @param event The event to cancel
 *
 * @see timer_event_cancel()
 *
 * @return The same as timer_event_cancel()
 */
bool timer_event_cancel_sync(struct timer_event* event);
