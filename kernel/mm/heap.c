#include <crater/common.h>
#include <crater/init.h>
#include <crater/printk.h>
#include <crater/panic.h>
#include <crater/string.h>
#include <crater/hashtable.h>
#include <crater/trace.h>
#include <crater/slab.h>
#include <crater/mm.h>
#include <crater/vmm.h>

#define HEAP_CANARY_XOR 0xdecafc0ffeeUL
#define HEAP_ALIGN BIGGEST_ALIGNMENT
#define HEAP_ZERO_SIZE_PTR ((void*)HEAP_ALIGN)

struct alloc_info {
	size_t size;
	struct slab_cache* cache;
	struct page* page;
	unsigned long checksum;
} __attribute__((aligned(HEAP_ALIGN)));
static_assert((sizeof(struct alloc_info) & (HEAP_ALIGN - 1)) == 0, "struct alloc_info is broken");

#define HEAP_MIN_OBJ_SIZE 32
#define HEAP_SLAB_CACHE_ARRAY_SIZE 10

static struct slab_cache* dma_caches[HEAP_SLAB_CACHE_ARRAY_SIZE], *dma32_caches[HEAP_SLAB_CACHE_ARRAY_SIZE], *normal_caches[HEAP_SLAB_CACHE_ARRAY_SIZE];
static struct slab_cache* atomic_dma_caches[HEAP_SLAB_CACHE_ARRAY_SIZE], *atomic_dma32_caches[HEAP_SLAB_CACHE_ARRAY_SIZE], *atomic_normal_caches[HEAP_SLAB_CACHE_ARRAY_SIZE];

static struct slab_cache* get_cache(size_t size, mm_t mm_flags) {
	/* If there are unrecognized/unhandled flags, fall back to the page allocator so it can handle them */
	if ((mm_flags & ~(MM_ZONE_NORMAL | MM_ZONE_DMA32 | MM_ZONE_DMA | MM_ATOMIC)) != 0)
		return NULL;

	struct slab_cache** caches;
	if (mm_flags & MM_ZONE_DMA)
		caches = (mm_flags & MM_ATOMIC) ? atomic_dma_caches : dma_caches;
	else if (mm_flags & MM_ZONE_DMA32)
		caches = (mm_flags & MM_ATOMIC) ? atomic_dma32_caches : dma32_caches;
	else
		caches = (mm_flags & MM_ATOMIC) ? atomic_normal_caches : normal_caches;

	for (int i = 0; i < HEAP_SLAB_CACHE_ARRAY_SIZE; i++) {
		if (caches[i]->obj_size >= size)
			return caches[i];
	}

	return NULL;
}

static inline unsigned long get_checksum(struct alloc_info* ai) {
	unsigned long ret = ai->size + offsetof(struct alloc_info, size);
	ret += (uintptr_t)ai->cache + offsetof(struct alloc_info, cache);
	ret += (uintptr_t)ai->page + offsetof(struct alloc_info, page);
	return ret;
}

static inline void set_checksum(struct alloc_info* ai) {
	ai->checksum = get_checksum(ai);
}

static inline void assert_checksum(struct alloc_info* ai) {
	const unsigned long expected = get_checksum(ai);
	bug(ai->checksum != expected);
}

void* kmalloc(size_t size, mm_t mm_flags) {
	if (size == 0)
		return HEAP_ZERO_SIZE_PTR;
	if (size >= SIZE_MAX - HEAP_ALIGN)
		return NULL;
	size = ROUND_UP(size, HEAP_ALIGN);

	size_t total_size;
	if (__builtin_add_overflow(size, sizeof(struct alloc_info) + sizeof(size_t), &total_size))
		return NULL;

	struct alloc_info* ai = NULL;
	struct slab_cache* cache = get_cache(total_size, mm_flags);
	struct page* page = NULL;
	if (cache)
		ai = slab_cache_alloc(cache);
	if (!ai) {
		page = alloc_pages(mm_flags, get_order(total_size));
		if (!page)
			return NULL;
		cache = NULL;
		ai = page_hhdm_virtual(page);
	}

	ai->size = size;
	if (cache) {
		ai->cache = cache;
		ai->page = NULL;
	} else {
		ai->page = page;
		ai->cache = NULL;
	}

	u8* ret = (u8*)(ai + 1);
	size_t* canary = (size_t*)(ret + size);
	*canary = (uintptr_t)ret ^ HEAP_CANARY_XOR;
	set_checksum(ai);

	return ret;
}

void kfree(void* ptr) {
	if (ptr == NULL || ptr == HEAP_ZERO_SIZE_PTR)
		return;

	struct alloc_info* ai = (struct alloc_info*)ptr - 1;
	assert_checksum(ai);
	size_t* canary = (size_t*)((u8*)ptr + ai->size);
	bug(*canary != ((uintptr_t)ptr ^ HEAP_CANARY_XOR));

	if (ai->cache) {
		bug(ai->page != NULL);
		struct slab_cache* tmp = ai->cache;
		ai->cache = NULL;
		slab_cache_free(tmp, ai);
	} else if (ai->page) {
		struct page* tmp = ai->page;
		ai->page = NULL;
		release_page(tmp);
	} else {
		bug("Double free"); /* assert_checksum() should fail first */
	}
}

void* krealloc(void* old, size_t new_size, mm_t mm_flags) {
	if (old == NULL || old == HEAP_ZERO_SIZE_PTR)
		return kmalloc(new_size, mm_flags);
	if (!new_size) {
		kfree(old);
		return NULL;
	}

	new_size = ROUND_UP(new_size, HEAP_ALIGN);

	struct alloc_info* old_alloc_info = (struct alloc_info*)old - 1;
	size_t old_size = old_alloc_info->size;

	void* new = kmalloc(new_size, mm_flags);
	if (!new)
		return NULL;

	size_t copy_size = old_size < new_size ? old_size : new_size;
	memcpy(new, old, copy_size);

	kfree(old);
	return new;
}

static void cache_array_init(struct slab_cache** arr, mm_t mm_flags) {
	size_t size = HEAP_MIN_OBJ_SIZE;
	for (int i = 0; i < HEAP_SLAB_CACHE_ARRAY_SIZE; i++) {
		arr[i] = slab_cache_create(size, HEAP_ALIGN, mm_flags, NULL, NULL);
		if (!arr[i])
			out_of_memory();
		size *= 2;
	}
}

static void heap_init(void) {
	cache_array_init(dma_caches, MM_ZONE_DMA);
	cache_array_init(dma32_caches, MM_ZONE_DMA32);
	cache_array_init(normal_caches, MM_ZONE_NORMAL);
	cache_array_init(atomic_dma_caches, MM_ZONE_DMA | MM_ATOMIC);
	cache_array_init(atomic_dma32_caches, MM_ZONE_DMA32 | MM_ATOMIC);
	cache_array_init(atomic_normal_caches, MM_ZONE_NORMAL | MM_ATOMIC);
}

INIT_TASK_DECLARE(zones_init_task, hhdm_init_task);
INIT_TASK_DEFINE(heap_init_task, INIT_TASK_SCOPE_BSP, heap_init, &zones_init_task, &hhdm_init_task);

#ifdef CONFIG_DEBUG

/* GDB can call these functions */

__diag_push();
__diag_ignore("-Wmissing-prototypes");

__visible void* malloc(size_t size) {
	return kmalloc(size, MM_ZONE_NORMAL);
}

__visible void* realloc(void* old, size_t new_size) {
	return krealloc(old, new_size, MM_ZONE_NORMAL);
}

__visible void* calloc(size_t count, size_t size) {
	return kcalloc(count, size, MM_ZONE_NORMAL);
}

__visible void free(void* ptr) {
	kfree(ptr);
}

__diag_pop();

#endif /* CONFIG_DEBUG */
