#include <crater/sched.h>
#include <crater/usercopy.h>
#include <crater/page.h>

#include <arch/posix.h>
#include <arch/context.h>
#include <arch/asm/linkage.h>
#include <x86_64/asm/msr.h>

static int set_base(u32 msr, void __user* base) {
	if ((uintptr_t)base >= USER_SPACE_END)
		return -EPERM;

	preempt_disable();
	struct arch_context_extended* ext = &current_thread()->context.arch_extended_context;
	arch_x86_64_wrmsr(msr, (uintptr_t)base);
	if (msr == ARCH_X86_64_MSR_FS_BASE)
		ext->user_fsbase = base;
	else
		ext->user_gsbase = base;
	preempt_enable();

	return 0;
}

static int get_base(u32 msr, u64 __user* out) {
	unsigned long irq_flags = local_irq_save();
	const u64 base = arch_x86_64_rdmsr(msr);
	local_irq_restore(irq_flags);
	return usercopy_to_user(out, &base, sizeof(base));
}
 
__diag_ignore("-Wmissing-prototypes");
 
__asmlinkage long arch_syscall_prctl(const struct arch_context* ctx, int op, void __user* arg) {
	(void)ctx;

	switch (op) {
	case ARCH_SET_FS:
		return set_base(ARCH_X86_64_MSR_FS_BASE, arg);
	case ARCH_SET_GS:
		return set_base(ARCH_X86_64_MSR_KERNEL_GS_BASE, arg);
	case ARCH_GET_FS:
		return get_base(ARCH_X86_64_MSR_FS_BASE, (u64 __user*)arg);
	case ARCH_GET_GS:
		return get_base(ARCH_X86_64_MSR_KERNEL_GS_BASE, (u64 __user*)arg);
	}

	return -EINVAL;
}
