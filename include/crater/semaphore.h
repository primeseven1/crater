#pragma once

#include <crater/spinlock.h>
#include <crater/list.h>
#include <crater/time.h>

struct semaphore {
	long count;
	struct list_head wait_queue;
	spinlock_t lock;
};

#define SEMAPHORE_DEFINE(n, c) struct semaphore n = { .count = c, \
	.wait_queue = LIST_HEAD_INITIALIZER(n.wait_queue), \
	.lock = SPINLOCK_INITIALIZER \
}
#define SEMAPHORE_INITIALIZER(n, c) \
	{ .count = c, .wait_queue = LIST_HEAD_INITIALIZER(n.wait_queue), .lock = SPINLOCK_INITIALIZER }

/**
 * @brief Initialize a semaphore
 *
 * @param sem The semaphore
 * @param count The number the counter starts at
 */
static inline void semaphore_init(struct semaphore* sem, long count) {
	sem->count = count;
	list_head_init(&sem->wait_queue);
	spinlock_init(&sem->lock);
}

/**
 * @brief Wait on a semaphore
 *
 * @param sem The semaphore
 * @param timeout The maximum amount of time to wait, this argument is ignored if SLEEP_TIMEOUT is not set
 * @param flags SLEEP_* flags, in crater/sched_types.h
 *
 * @retval -EINVAL Invalid deadline
 * @retval -EINTR Interrupted by a signal
 * @retval -ETIME Timed out
 * @retval -ERANGE time_fromboot() + timeout cannot be represented
 * @retval 0 Successful
 */
int semaphore_wait(struct semaphore* sem, const struct timespec* timeout, int flags);

/**
 * @brief Signal a semaphore
 * @param sem The event to signal
 */
void semaphore_signal(struct semaphore* sem);

/**
 * @brief Reset a semaphore back to zero
 * @param sem The semaphore to reset
 * @retval -EBUSY Semaphore has waiters
 * @retval 0 Successful
 */
int semaphore_reset(struct semaphore* sem);

/**
 * @brief Try to decrease the semaphore counter by one without sleeping
 * @param sem The semaphore
 * @retval 0 Successful
 * @retval -EAGAIN Failed to decrease the counter
 */
int semaphore_try(struct semaphore* sem);
