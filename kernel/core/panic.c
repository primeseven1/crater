#include <crater/panic.h>
#include <crater/printk.h>
#include <crater/spinlock.h>
#include <crater/trace.h>
#include <crater/format.h>
#include <crater/smp.h>
#include <crater/irq.h>
#include <arch/processor.h>

static __atomic bool _in_panic = atomic_init(false);

bool in_panic(void) {
	return atomic_load(&_in_panic);
}

__attribute__((format(printf, 1, 2)))
_Noreturn void panic(const char* fmt, ...) {
	static SPINLOCK_DEFINE(panic_lock);

	/* The spinlock is used so the CPU's can end up in an idle state instead of just spinning forever in smp_send_stop() */
	local_irq_disable();
	if (!spinlock_try_acquire(&panic_lock))
		goto end;

	smp_send_stop();

	atomic_store(&_in_panic, true);
	printk_in_panic();

	va_list va;
	va_start(va, fmt);

	static char panic_msg[257];
	vsnprintf(panic_msg, sizeof(panic_msg), fmt, va);
	dump_stack();
	printk(PRINTK_EMERG "Kernel panic - %s\n", panic_msg);

	va_end(va);
end:
	while (1)
		arch_cpu_idle();
}
