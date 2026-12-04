#include <crater/common.h>
#include <crater/limine.h>
#include <crater/tty.h>
#include <crater/slab.h>
#include <crater/vmm.h>

#include "flanterm/src/flanterm_backends/fb.h"
#include "term.h"

static void* flanterm_alloc(size_t size) {
	if (size < PAGE_SIZE)
		return kzalloc(size, MM_ZONE_NORMAL);
	return vmalloc(size);
}

static void flanterm_free(void* ptr, size_t size) {
	if (size < PAGE_SIZE)
		kfree(ptr);
	else
		vfree(ptr);
}

static struct flanterm_context** contexts;
static u64 context_count = 0;
static SPINLOCK_DEFINE(vt_lock);

void vt_term_write(const char* buf, size_t count) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&vt_lock, &irq_flags);

	for (u64 i = 0; i < context_count; i++)
		flanterm_write(contexts[i], buf, count);

	spinlock_release_irq_restore(&vt_lock, &irq_flags);
}

static volatile struct limine_framebuffer_request __limine_request fb_request = {
	.request.id = LIMINE_FRAMEBUFFER_REQUEST,
	.request.revision = 0,
	.response = NULL
};

static void vt_init(void) {
	struct limine_framebuffer_response* fb_response = fb_request.response;
	if (!fb_response || fb_response->framebuffer_count == 0)
		return;

	context_count = fb_response->framebuffer_count;
	contexts = kzalloc(sizeof(*contexts) * context_count, MM_ZONE_NORMAL);
	if (!contexts)
		return;
	for (u64 i = 0; i < context_count; i++) {
		struct limine_framebuffer* fb = fb_response->framebuffers[i];
		contexts[i] = flanterm_fb_init(flanterm_alloc, flanterm_free, (u32 __force*)fb->address, fb->width, fb->height, fb->pitch,
				fb->red_mask_size, fb->red_mask_shift, fb->green_mask_size, fb->green_mask_shift, fb->blue_mask_size, fb->blue_mask_shift,
				NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 0, 0, 1, 0, 0, 0, FLANTERM_FB_ROTATE_0, true);
		if (!contexts[i]) {
			for (i = 0; i < context_count; i++) {
				if (!contexts[i])
					break;
				flanterm_deinit(contexts[i], flanterm_free);
			}
			kfree(contexts);
			return;
		}
	}

	vt_tty_init();
}

INIT_TASK_DECLARE(heap_init_task, device_init_task);
INIT_TASK_DEFINE(vt_init_task, INIT_TASK_SCOPE_BSP, vt_init, &heap_init_task, &device_init_task);
