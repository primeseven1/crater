#include <crater/semaphore.h>
#include <crater/timekeeper.h>
#include <crater/sched.h>

int semaphore_wait(struct semaphore* sem, const struct timespec* timeout, int flags) {
	const bool timed = !!(flags & SLEEP_TIMEOUT);
	if (timed && (!timeout || timeout->tv_sec < 0 || !timespec_valid(*timeout)))
		return -EINVAL;

	int err = 0;

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&sem->lock, &irq_flags);

	if (--sem->count >= 0)
		goto out;

	struct timespec deadline;
	if (timed) {
		if (timeout->tv_sec == 0 && timeout->tv_nsec == 0)
			err = -ETIME; /* Acts like semaphore_try(), but not returning -EAGAIN */
		else if (ckd_timespec_add(time_fromboot(), *timeout, &deadline))
			err = -ERANGE;
		if (err) {
			sem->count++;
			goto out;
		}
	}

	struct thread* thread = current_thread();
	list_add_tail(&sem->wait_queue, &thread->sleep_link);
	err = sched_prepare_sleep(timed ? &deadline : NULL, flags);
	if (unlikely(err)) {
		list_remove(&thread->sleep_link);
		sem->count++;
		goto out;
	}

	spinlock_release_irq_restore(&sem->lock, &irq_flags);
	err = schedule();
	spinlock_acquire_irq_save(&sem->lock, &irq_flags);

	/* This handles a race where a signal or timeout has happened, but another thread has called semaphore_signal() at the same time */
	if (err) {
		if (list_node_linked(&thread->sleep_link)) {
			list_remove(&thread->sleep_link); /* Nothing else woke us up, remove ourselves from the queue */
			sem->count++;
		} else {
			err = 0; /* semaphore_signal() won the race */
		}
	}

out:
	spinlock_release_irq_restore(&sem->lock, &irq_flags);
	return err;
}

void semaphore_signal(struct semaphore* sem) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&sem->lock, &irq_flags);

	if (++sem->count <= 0) {
		bug(list_empty(&sem->wait_queue));
		struct thread* thread = list_first_entry(&sem->wait_queue, struct thread, sleep_link);
		list_remove(&thread->sleep_link);
		sched_wakeup(thread, 0);
	}

	spinlock_release_irq_restore(&sem->lock, &irq_flags);
}

int semaphore_reset(struct semaphore* sem) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&sem->lock, &irq_flags);

	int err = 0;
	if (list_empty(&sem->wait_queue))
		sem->count = 0;
	else
		err = -EBUSY;

	spinlock_release_irq_restore(&sem->lock, &irq_flags);
	return err;
}

int semaphore_try(struct semaphore* sem) {
	const struct timespec ts = { .tv_sec = 0, .tv_nsec = 0 };
	const int err = semaphore_wait(sem, &ts, SLEEP_TIMEOUT);
	if (err) {
		bug(err != -ETIME);
		return -EAGAIN;
	}
	return 0;
}
