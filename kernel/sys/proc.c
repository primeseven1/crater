#include <crater/hashtable.h>
#include <crater/proc.h>
#include <crater/panic.h>
#include <crater/init.h>
#include <crater/slab.h>

static struct slab_cache* process_cache;
static struct hashtable* process_table;
static MUTEX_DEFINE(process_table_mtx);

static pid_t __atomic pid_counter = atomic_init(1);
static struct proc kernel_proc = {
	.pid = 0,
	.cred = { .uid = 0, .euid = 0, .suid = 0, .gid = 0, .egid = 0, .sgid = 0 },
	.parent = NULL, .sibling = NULL, .child = NULL,
	.mm_struct = NULL,
	.thread_list = LIST_HEAD_INITIALIZER(kernel_proc.thread_list),
	.thread_count = 0,
	.no_more_threads = false,
	.one_thread = WAITQ_INITIALIZER(kernel_proc.one_thread),
	.thread_list_lock = SPINLOCK_INITIALIZER,
	.cwd = NULL, .root = NULL,
	.cwd_root_mtx = MUTEX_INITIALIZER(kernel_proc.cwd_root_mtx),
	.fd_table = NULL,
	.fd_mtx = MUTEX_INITIALIZER(kernel_proc.fd_mtx),
	.exit_code = 0,
	.refcnt = atomic_init(1)
};

struct proc* current_proc(void) {
	return atomic_load(&current_thread()->proc);
}

int proc_get(pid_t pid, struct proc** out) {
	int err = 0;
	mutex_acquire(&process_table_mtx);

	struct proc* tmp;
	if (hashtable_search(process_table, &pid, sizeof(pid), &tmp) == 0) {
		PROC_HOLD(tmp);
		*out = tmp;
	} else {
		err = -ESRCH;
	}

	mutex_release(&process_table_mtx);
	return err;
}

struct proc* proc_create(void) {
	struct proc* proc = slab_cache_alloc(process_cache);
	if (!proc)
		return NULL;

	proc->mm_struct = mm_create();
	if (!proc->mm_struct) {
		slab_cache_free(process_cache, proc);
		return NULL;
	}
	proc->fd_table = fd_create_table();
	if (!proc->fd_table) {
		mm_destroy(proc->mm_struct);
		slab_cache_free(process_cache, proc);
		return NULL;
	}

	proc->pid = atomic_fetch_add(&pid_counter, 1);
	proc->cred = *current_cred();
	proc->parent = NULL;
	proc->sibling = NULL;
	proc->child = NULL;
	list_head_init(&proc->thread_list);
	proc->thread_count = 0;
	proc->no_more_threads = false;
	waitq_init(&proc->one_thread);
	spinlock_init(&proc->thread_list_lock);
	mutex_init(&proc->cwd_root_mtx);
	mutex_init(&proc->fd_mtx);
	proc->exit_code = 0;
	atomic_store(&proc->refcnt, 1);

	struct proc* current = current_proc();
	mutex_acquire(&current->cwd_root_mtx);

	proc->cwd = current->cwd;
	proc->root = current->root;
	if (proc->cwd)
		VOP_HOLD(proc->cwd);
	if (proc->root)
		VOP_HOLD(proc->root);

	mutex_release(&current->cwd_root_mtx);

	mutex_acquire(&process_table_mtx);
	int err = hashtable_insert(process_table, &proc->pid, sizeof(proc->pid), &proc);
	mutex_release(&process_table_mtx);
	if (unlikely(err)) {
		mm_destroy(proc->mm_struct);
		fd_destroy_table(proc->fd_table);
		if (proc->cwd)
			VOP_RELEASE(proc->cwd);
		if (proc->root)
			VOP_RELEASE(proc->root);

		slab_cache_free(process_cache, proc);
		proc = NULL;
	}

	return proc;
}

void proc_release(struct proc* proc) {
	mutex_acquire(&process_table_mtx);

	const bool inactive = (atomic_sub_fetch(&proc->refcnt, 1) == 0);
	if (inactive) {
		bug(proc == &kernel_proc);
		bug(hashtable_remove(process_table, &proc->pid, sizeof(proc->pid)) != 0);
	}

	mutex_release(&process_table_mtx);

	if (inactive) {
		mm_destroy(proc->mm_struct);
		fd_destroy_table(proc->fd_table);
		if (proc->cwd)
			VOP_RELEASE(proc->cwd);
		if (proc->root)
			VOP_RELEASE(proc->root);

		slab_cache_free(process_cache, proc);
	}
}

static inline bool one_thread(struct proc* proc) {
	unsigned long irq_flags;
	spinlock_acquire_irq_save(&proc->thread_list_lock, &irq_flags);
	const bool ret = (proc->thread_count == 1);
	spinlock_release_irq_restore(&proc->thread_list_lock, &irq_flags);
	return ret;
}

_Noreturn void proc_terminate(int exit_code) {
	struct proc* proc = current_proc();
	if (proc == &kernel_proc)
		panic("Attempted to kill the current process in a kernel thread");
	if (proc->pid == 1)
		panic("Attempted to kill init (exit_code: %#.8x)", exit_code);

	struct thread* current = current_thread();
	bool thread_exit_now = false;

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&proc->thread_list_lock, &irq_flags);

	if (!proc->no_more_threads) {
		proc->no_more_threads = true;
		struct thread* thread;
		list_for_each_entry(thread, &proc->thread_list, proc_link) {
			if (thread != current) {
				atomic_store(&thread->should_exit, true);
				sched_wakeup(thread, -EINTR);
			}
		}
	} else {
		thread_exit_now = true;
	}

	spinlock_release_irq_restore(&proc->thread_list_lock, &irq_flags);

	if (thread_exit_now)
		sched_thread_exit();

	bug(waitq_wait_event(&proc->one_thread, one_thread(proc), waitq_default_cb, NULL, 0) != 0);
	proc->exit_code = exit_code;
	sched_thread_exit();
}

int proc_thread_attach(struct proc* proc, struct thread* thread) {
	int err = -ESRCH;

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&proc->thread_list_lock, &irq_flags);

	if (likely(!proc->no_more_threads)) {
		THREAD_HOLD(thread);
		PROC_HOLD(proc);

		bug(atomic_exchange(&thread->proc, proc) != NULL);
		list_add(&proc->thread_list, &thread->proc_link);
		proc->thread_count++;
		if (!thread->mm_struct)
			thread->mm_struct = proc->mm_struct;

		err = 0;
	}

	spinlock_release_irq_restore(&proc->thread_list_lock, &irq_flags);
	return err;
}

void proc_thread_detach(struct thread* thread) {
	struct proc* proc = atomic_exchange(&thread->proc, NULL);

	unsigned long irq_flags;
	spinlock_acquire_irq_save(&proc->thread_list_lock, &irq_flags);

	list_remove(&thread->proc_link);
	proc->thread_count--;
	const bool wake = (proc->no_more_threads && proc->thread_count == 1);

	spinlock_release_irq_restore(&proc->thread_list_lock, &irq_flags);

	if (wake)
		waitq_wake(&proc->one_thread, 0, 0);

	PROC_RELEASE(proc);
	THREAD_RELEASE(thread);
}

static void proc_init(void) {
	process_cache = slab_cache_create(sizeof(struct proc), alignof(struct proc), MM_ZONE_NORMAL, NULL, NULL);
	if (!process_cache)
		out_of_memory();
	process_table = hashtable_create(32, sizeof(struct proc*));
	if (!process_table)
		out_of_memory();
	kernel_proc.mm_struct = current_cpu()->mm_struct;

	struct proc* kproc = &kernel_proc;
	int err = hashtable_insert(process_table, &kproc->pid, sizeof(kproc->pid), &kproc);
	if (err) {
		if (likely(err == -ENOMEM))
			out_of_memory();
		else
			bug("Unhandled hashtable_insert() error");
	}
}

INIT_TASK_DECLARE(heap_init_task, vmm_init_task);
INIT_TASK_DEFINE(proc_init_task, INIT_TASK_SCOPE_BSP, proc_init, &heap_init_task, &vmm_init_task);
