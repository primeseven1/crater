#include <crater/timer.h>
#include <crater/sched.h>
#include <crater/printk.h>

void preempt_disable(void) {
	current_thread()->preempt_count++;
	compiler_barrier();
}

void preempt_enable(void) {
	compiler_barrier();
	bug(current_thread()->preempt_count-- == 0);
}

void preempt_offset(long count) {
	struct thread* current = current_thread();
	compiler_barrier();
	current->preempt_count += count;
	bug(current->preempt_count < 0);
	compiler_barrier();
}

static void preempt_timer_event(struct timer_event* event) {
	struct cpu* cpu = current_cpu();
	struct runqueue* rq = &cpu->runqueue;
	struct thread* current = atomic_load(&rq->current);

	spinlock_acquire(&rq->lock);

	if (current != rq->idle)
		cpu->need_resched = rq->policy->ops->tick(rq, current);
	else
		cpu->need_resched = true;

	spinlock_release(&rq->lock);
	bug(timer_event_arm(event, timespec_from_ms(1)) != 0);
}

void preempt_init(void) {
	struct timer_event* event = &current_cpu()->sched_tick_event;
	timer_event_init(event, preempt_timer_event, TIMER_FLAG_PERCPU | TIMER_EVENT_FLAG_HARDIRQ);
	int err = timer_event_arm(event, timespec_from_ms(1));
	if (err)
		panic("Failed to arm preempt timer event: %d\n", err);
}
