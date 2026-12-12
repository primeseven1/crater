#include <crater/timekeeper.h>
#include <crater/usercopy.h>

#include <arch/context.h>
#include <arch/asm/linkage.h>

__diag_ignore("-Wmissing-prototypes");

__asmlinkage long syscall_clock_gettime(const struct arch_context* ctx, int clock, struct timespec __user* uts) {
	(void)ctx;

	struct timespec ts;
	switch (clock) {
	case CLOCK_REALTIME:
	case CLOCK_REALTIME_COARSE:
		ts = time_realtime();
		break;
	case CLOCK_MONOTONIC:
	case CLOCK_MONOTONIC_RAW:
	case CLOCK_MONOTONIC_COARSE:
	case CLOCK_BOOTTIME:
		ts = time_fromboot();
		break;
	default:
		return -EINVAL;
	}

	return usercopy_to_user(uts, &ts, sizeof(ts));
}

__asmlinkage long syscall_clock_settime(const struct arch_context* ctx, int clock, const struct timespec __user* uts) {
	(void)ctx;
	(void)clock;
	(void)uts;
	return -ENOSYS; /* TODO: This will be done whenever i feel like it */
}

__asmlinkage long syscall_clock_getres(const struct arch_context* ctx, int clock, struct timespec __user* uts) {
	(void)ctx;

	struct timespec ts;
	switch (clock) {
	case CLOCK_REALTIME:
	case CLOCK_REALTIME_COARSE:
		ts = time_realtime_resolution();
		break;
	case CLOCK_MONOTONIC:
	case CLOCK_MONOTONIC_RAW:
	case CLOCK_MONOTONIC_COARSE:
	case CLOCK_BOOTTIME:
		ts = time_fromboot_resolution();
		break;
	default:
		return -EINVAL;
	}

	/* POSIX allows a null argument */
	return uts ? usercopy_to_user(uts, &ts, sizeof(ts)) : 0;
}
