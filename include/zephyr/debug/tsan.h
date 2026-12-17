/*
 * Copyright (c) 2026 Google LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * ThreadSanitizer (TSan) synchronization annotations for native_sim.
 *
 * Guidance for Zephyr kernel, subsystem, and driver developers:
 * - Application, driver, and subsystem code does NOT need manual z_tsan_*
 *   calls when it synchronizes through Zephyr primitives (k_spin_lock,
 *   k_mutex, k_sem, k_condvar, k_event, k_queue, k_msgq, k_pipe, k_stack,
 *   k_poll, k_poll_signal, k_work, k_work_poll, k_timer, k_heap, k_mem_slab,
 *   k_sched_lock, cooperative thread priorities, or atomic_*). On uniprocessor
 *   native_sim, cooperative threads (prio < 0, excluding MetaIRQs) and
 *   k_sched_lock() sections automatically synchronize with each other in TSan
 *   while still detecting races against unlocked preemptible threads,
 *   MetaIRQs, and ISRs. Even in libraries built with -fno-sanitize=thread,
 *   k_spin_lock/k_spin_unlock automatically emit TSan mutex annotations
 *   unless Z_TSAN_KERNEL_INTERNAL is defined.
 * - Add manual z_tsan_release()/z_tsan_acquire() pairs ONLY when implementing:
 *   1. A new low-level kernel synchronization or allocator primitive inside
 *      kernel/ (which compiles with -DZ_TSAN_KERNEL_INTERNAL=1 and blocks via
 *      z_pend_curr()/arch_swap() instead of a higher-level lock),
 *   2. Code outside Z_TSAN_KERNEL_INTERNAL that hands a k_spinlock to a kernel
 *      helper (such as z_pend_curr()/z_sched_wait()) which unlocks it inside
 *      the kernel: call z_tsan_mutex_pre_unlock()/z_tsan_mutex_post_unlock()
 *      before the handoff (see lib/os/p4wq.c), or
 *   3. A host-OS boundary (Linux file descriptor, shared memory, or exit hook)
 *      that transfers ownership outside Zephyr's scheduler and atomics.
 */

#ifndef ZEPHYR_INCLUDE_DEBUG_TSAN_H_
#define ZEPHYR_INCLUDE_DEBUG_TSAN_H_

#if defined(__SANITIZE_THREAD__)
#define Z_TSAN_INSTRUMENTED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define Z_TSAN_INSTRUMENTED 1
#endif
#endif

#if defined(ZEPHYR_TSAN_ENABLED) || defined(CONFIG_TSAN) || defined(Z_TSAN_INSTRUMENTED)
#define Z_TSAN_ACTIVE 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
	z_tsan_mutex_linker_init = 1U << 0,
	z_tsan_mutex_write_reentrant = 1U << 1,
	z_tsan_mutex_try_lock = 1U << 4,
	z_tsan_switch_to_fiber_no_sync = 1U << 0,
};

#ifdef Z_TSAN_ACTIVE

void __tsan_acquire(void *addr);
void __tsan_release(void *addr);

void __tsan_mutex_create(void *addr, unsigned int flags);
void __tsan_mutex_pre_lock(void *addr, unsigned int flags);
void __tsan_mutex_post_lock(void *addr, unsigned int flags, int recursion);
int __tsan_mutex_pre_unlock(void *addr, unsigned int flags);
void __tsan_mutex_post_unlock(void *addr, unsigned int flags);

void *__tsan_get_current_fiber(void);
void *__tsan_create_fiber(unsigned int flags);
void __tsan_switch_to_fiber(void *fiber, unsigned int flags);

#define z_tsan_acquire(addr) __tsan_acquire((void *)(addr))
#define z_tsan_release(addr) __tsan_release((void *)(addr))
#define z_tsan_mutex_create(addr, flags) __tsan_mutex_create((void *)(addr), (flags))
#define z_tsan_mutex_pre_lock(addr, flags) __tsan_mutex_pre_lock((void *)(addr), (flags))
#define z_tsan_mutex_post_lock(addr, flags, rec) \
	__tsan_mutex_post_lock((void *)(addr), (flags), (rec))
#define z_tsan_mutex_pre_unlock(addr, flags) __tsan_mutex_pre_unlock((void *)(addr), (flags))
#define z_tsan_mutex_post_unlock(addr, flags) __tsan_mutex_post_unlock((void *)(addr), (flags))

#else /* !Z_TSAN_ACTIVE */

#define z_tsan_acquire(addr) ((void)(addr))
#define z_tsan_release(addr) ((void)(addr))
#define z_tsan_mutex_create(addr, flags) do { (void)(addr); (void)(flags); } while (0)
#define z_tsan_mutex_pre_lock(addr, flags) do { (void)(addr); (void)(flags); } while (0)
#define z_tsan_mutex_post_lock(addr, flags, rec) \
	do { (void)(addr); (void)(flags); (void)(rec); } while (0)
#define z_tsan_mutex_pre_unlock(addr, flags) do { (void)(addr); (void)(flags); } while (0)
#define z_tsan_mutex_post_unlock(addr, flags) do { (void)(addr); (void)(flags); } while (0)

#endif /* Z_TSAN_ACTIVE */

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DEBUG_TSAN_H_ */
