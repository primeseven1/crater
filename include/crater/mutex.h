#pragma once

#include <crater/semaphore.h>

typedef struct {
	struct thread* __atomic owner;
	struct semaphore sem;
	spinlock_t spinlock;
} mutex_t;

#define MUTEX_INITIALIZER(n) { .owner = atomic_init(NULL), .sem = SEMAPHORE_INITIALIZER(n.sem, 1), .spinlock = SPINLOCK_INITIALIZER }
#define MUTEX_DEFINE(n) mutex_t n = MUTEX_INITIALIZER(n)

static inline void mutex_init(mutex_t* lock) {
	atomic_store_explicit(&lock->owner, NULL, memory_order_relaxed);
	semaphore_init(&lock->sem, 1);
	spinlock_init(&lock->spinlock);
}

/**
 * @brief Acquire a mutex
 * @param lock The lock to acquire
 */
void mutex_acquire(mutex_t* lock);

/**
 * @brief Acquire a mutex, but with a timeout
 *
 * @param lock The lock to acquire
 * @param timeout The amount of time before timing out
 *
 * @retval 0 Successful
 * @retval -EINVAL Invalid timeout
 * @retval -ETIME Timed out
 * @retval -ERANGE time_fromboot() + timeout cannot be represented
 */
int mutex_acquire_timed(mutex_t* lock, const struct timespec* timeout);

/**
 * @brief Try to acquire a mutex
 * @param lock The lock to acquire
 * @retval 0 Lock is acquired
 * @retval -EAGAIN Failed to acquire the lock
 */
int mutex_try_acquire(mutex_t* lock);

/**
 * @brief Release a mutex
 * @param lock The lock to release
 */
void mutex_release(mutex_t* lock);

/**
 * @brief Swap from spinlocks to actual mutexes
 *
 * Only called when no mutexes are held
 */
void mutex_disable_spinlock(void);
