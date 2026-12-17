/*
 * Copyright (c) 2026 Google LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <zephyr/irq_offload.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/ztest.h>

#define WORKER_STACK_SIZE 4096
#define COOP_TEST_PRIO K_PRIO_COOP(CONFIG_NUM_COOP_PRIORITIES - 1)

K_THREAD_STACK_DEFINE(worker_stack, WORKER_STACK_SIZE);
K_THREAD_STACK_DEFINE(worker_stack_2, WORKER_STACK_SIZE);
static struct k_thread worker_thread;
static struct k_thread worker_thread_2;

K_MUTEX_DEFINE(test_mutex);
K_SEM_DEFINE(test_sem, 0, 1);
K_SEM_DEFINE(test_sem_done, 0, 1);
K_MSGQ_DEFINE(test_msgq, sizeof(uint32_t), 4, 4);
K_PIPE_DEFINE(test_pipe, 32, 4);
K_PIPE_DEFINE(test_pipe_rev, 32, 4);
K_STACK_DEFINE(test_stack, 4);
K_STACK_DEFINE(test_stack_rev, 4);
K_HEAP_DEFINE(test_heap, 128);
K_MEM_SLAB_DEFINE(test_slab, 32, 1, 4);
K_FIFO_DEFINE(test_fifo);
K_THREAD_STACK_DEFINE(drain_workq_stack, WORKER_STACK_SIZE);

struct fifo_peek_item {
	void *fifo_reserved;
	uint32_t value;
};

static struct k_spinlock test_spinlock;
static struct k_work test_work;
static struct k_work work_poll_blocker_work;
static struct k_work_delayable test_dwork;
static struct k_work_poll test_work_poll;
static struct k_work_q drain_workq;
static struct k_timer test_timer;
static struct k_poll_signal test_poll_signal;
static struct k_poll_signal test_poll_check_sig;
static struct k_poll_signal test_poll_fast_sig;
static struct k_poll_signal test_work_poll_sig;
static struct k_poll_signal test_work_poll_sig2;
static struct k_poll_signal test_work_poll_fast_sig;
static struct fifo_peek_item fifo_item_head;
static struct fifo_peek_item fifo_item_tail;

static int shared_value;
static int spinlock_value;
static int work_value;
static int work_fast_value;
static int work_drain_value;
static int timer_value;
static int timer_shared_value;
static int timer_cleanup_value;
static int timer_stop_value;
static int isr_value;
static int coop_shared_value;
static int pipe_shared_value;
static int stack_shared_value;
static int msgq_peek_shared;
static int poll_shared_value;
static int poll_check_shared;
static int poll_fast_shared;
static int work_poll_submitter_value;
static int work_poll_signaler_value;
static int work_poll_result_value;
static int work_poll_timeout_value;
static int work_poll_timeout_done;
static int work_poll_fast_value;
static int work_poll_fast_done;
static int work_poll_multi_val1;
static int work_poll_multi_val2;
static int work_poll_multi_done;

static inline int same_prio(void)
{
	return k_thread_priority_get(k_current_get());
}

static void mutex_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (int i = 0; i < 100; ++i) {
		k_mutex_lock(&test_mutex, K_FOREVER);
		shared_value += 1;
		k_mutex_unlock(&test_mutex);
		k_yield();
	}
}

ZTEST(tsan_suite, test_mutex_sync)
{
	shared_value = 0;
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      mutex_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	for (int i = 0; i < 100; ++i) {
		k_mutex_lock(&test_mutex, K_FOREVER);
		shared_value += 1;
		k_mutex_unlock(&test_mutex);
		k_yield();
	}

	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_equal(shared_value, 200);
}

static void sem_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	shared_value = 42;
	k_sem_give(&test_sem);
}

ZTEST(tsan_suite, test_sem_handoff)
{
	shared_value = 0;
	k_sem_reset(&test_sem);

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      sem_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	zassert_equal(shared_value, 42);
	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void spinlock_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (int i = 0; i < 100; ++i) {
		k_spinlock_key_t key = k_spin_lock(&test_spinlock);

		spinlock_value += 1;
		k_spin_unlock(&test_spinlock, key);
		k_yield();
	}
}

ZTEST(tsan_suite, test_spinlock_sync)
{
	spinlock_value = 0;
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      spinlock_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	for (int i = 0; i < 100; ++i) {
		k_spinlock_key_t key = k_spin_lock(&test_spinlock);

		spinlock_value += 1;
		k_spin_unlock(&test_spinlock, key);
		k_yield();
	}

	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_equal(spinlock_value, 200);
}

static void work_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	work_value += 10;
	k_sem_give(&test_sem);
}

ZTEST(tsan_suite, test_workqueue_handoff)
{
	work_value = 5;
	k_sem_reset(&test_sem);
	k_work_init(&test_work, work_handler);

	zassert_true(k_work_submit(&test_work) >= 0);
	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	zassert_equal(work_value, 15);
}

static void timer_handler(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	timer_value += 1;
	k_sem_give(&test_sem);
}

ZTEST(tsan_suite, test_timer_handoff)
{
	timer_value = 0;
	k_sem_reset(&test_sem);
	k_timer_init(&test_timer, timer_handler, NULL);

	k_timer_start(&test_timer, K_MSEC(1), K_NO_WAIT);
	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	zassert_equal(timer_value, 1);
}

static void isr_noop_handler(const void *param)
{
	ARG_UNUSED(param);
}

static void isr_offload_handler(const void *param)
{
	ARG_UNUSED(param);

	k_spinlock_key_t key = k_spin_lock(&test_spinlock);

	isr_value += 7;
	k_spin_unlock(&test_spinlock, key);
}

ZTEST(tsan_suite, test_isr_spinlock_sync)
{
	/* Prime the offload ISR fiber first so the subsequent reset tests the
	 * irq_offload TSan edge rather than lazy fiber-creation clock copy.
	 */
	irq_offload(isr_noop_handler, NULL);

	isr_value = 0;
	for (int i = 0; i < 10; ++i) {
		irq_offload(isr_offload_handler, NULL);
		k_spinlock_key_t key = k_spin_lock(&test_spinlock);

		isr_value += 1;
		k_spin_unlock(&test_spinlock, key);
	}
	zassert_equal(isr_value, 80);
}

static void msgq_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	/* Put more messages than max_msgs (4) to exercise ring-buffer wraparound. */
	for (uint32_t i = 0; i < 12U; ++i) {
		uint32_t msg = 0xCAFE0000U + i;

		zassert_ok(k_msgq_put(&test_msgq, &msg, K_FOREVER));
		k_yield();
	}
}

ZTEST(tsan_suite, test_msgq_wraparound)
{
	k_msgq_purge(&test_msgq);

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      msgq_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	for (uint32_t i = 0; i < 12U; ++i) {
		uint32_t received = 0;

		zassert_ok(k_msgq_get(&test_msgq, &received, K_FOREVER));
		zassert_equal(received, 0xCAFE0000U + i);
		k_yield();
	}
	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void alloc_reuse_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	/* Allocate the sole slab block, write to it, let the test thread block
	 * waiting on the slab, then free it so the test thread reuses the exact
	 * same block synchronized only via the k_mem_slab hook.
	 */
	void *slab_mem = NULL;

	zassert_ok(k_mem_slab_alloc(&test_slab, &slab_mem, K_FOREVER));
	*(uint32_t *)slab_mem = 0x11111111U;
	k_sem_give(&test_sem);
	k_msleep(2);
	*(uint32_t *)slab_mem = 0x22222222U;
	k_mem_slab_free(&test_slab, slab_mem);

	/* Repeat for k_heap: hold a large block so the 128-byte heap cannot
	 * satisfy the test thread until we write and free it.
	 */
	void *heap_mem = k_heap_alloc(&test_heap, 64, K_FOREVER);

	zassert_not_null(heap_mem);
	*(uint32_t *)heap_mem = 0x33333333U;
	k_sem_give(&test_sem);
	k_msleep(2);
	*(uint32_t *)heap_mem = 0x44444444U;
	k_heap_free(&test_heap, heap_mem);
}

ZTEST(tsan_suite, test_alloc_cross_thread_reuse)
{
	k_sem_reset(&test_sem);

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      alloc_reuse_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	/* Wait until worker holds the sole slab block, then block on slab alloc. */
	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	void *slab_mem = NULL;

	zassert_ok(k_mem_slab_alloc(&test_slab, &slab_mem, K_FOREVER));
	*(uint32_t *)slab_mem = 0xAAAAAAAAU;
	k_mem_slab_free(&test_slab, slab_mem);

	/* Wait until worker holds the heap block, then block on heap alloc. */
	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	void *heap_mem = k_heap_alloc(&test_heap, 64, K_FOREVER);

	zassert_not_null(heap_mem);
	*(uint32_t *)heap_mem = 0xBBBBBBBBU;
	k_heap_free(&test_heap, heap_mem);

	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void coop_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (int i = 0; i < 100; ++i) {
		coop_shared_value += 1;
		k_yield();
	}
}

ZTEST(tsan_suite, test_coop_threads_implicit_sync)
{
	coop_shared_value = 0;

	k_tid_t tid1 = k_thread_create(&worker_thread, worker_stack,
				       K_THREAD_STACK_SIZEOF(worker_stack),
				       coop_worker, NULL, NULL, NULL,
				       COOP_TEST_PRIO, 0, K_NO_WAIT);
	k_tid_t tid2 = k_thread_create(&worker_thread_2, worker_stack_2,
				       K_THREAD_STACK_SIZEOF(worker_stack_2),
				       coop_worker, NULL, NULL, NULL,
				       COOP_TEST_PRIO, 0, K_NO_WAIT);

	zassert_ok(k_thread_join(tid1, K_FOREVER));
	zassert_ok(k_thread_join(tid2, K_FOREVER));
	zassert_equal(coop_shared_value, 200);
}

ZTEST(tsan_suite, test_sched_lock_and_prio_change_coop_sync)
{
	int orig_prio = same_prio();

	coop_shared_value = 0;
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      coop_worker, NULL, NULL, NULL,
				      COOP_TEST_PRIO, 0, K_NO_WAIT);

	/* Preemptible thread synchronized with a cooperative worker via k_sched_lock(),
	 * including yielding while scheduler-locked.
	 */
	for (int i = 0; i < 50; ++i) {
		k_sched_lock();
		coop_shared_value += 1;
		k_yield();
		coop_shared_value += 1;
		k_sched_unlock();
	}

	/* Dynamically promote this thread to cooperative priority and back. */
	k_thread_priority_set(k_current_get(), COOP_TEST_PRIO);
	for (int i = 0; i < 50; ++i) {
		coop_shared_value += 1;
		k_yield();
	}
	k_thread_priority_set(k_current_get(), orig_prio);

	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_equal(coop_shared_value, 250);
}

static void pipe_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	static const uint8_t tx_buf[4] = {'b', 'u', 'f', '1'};
	uint8_t rx_buf[4] = {0};

	/* Phase 1: buffered k_pipe_write while main thread sleeps. */
	pipe_shared_value = 10;
	zassert_equal(k_pipe_write(&test_pipe, tx_buf, sizeof(tx_buf), K_FOREVER),
		      (int)sizeof(tx_buf));

	/* Phase 2: block as a pending reader for direct copy from main thread. */
	zassert_equal(k_pipe_read(&test_pipe_rev, rx_buf, sizeof(rx_buf), K_FOREVER),
		      (int)sizeof(rx_buf));
	zassert_equal(memcmp(rx_buf, "dir2", sizeof(rx_buf)), 0);
	pipe_shared_value += 3;
}

ZTEST(tsan_suite, test_pipe_sync)
{
	static const uint8_t tx_dir[4] = {'d', 'i', 'r', '2'};
	uint8_t rx_buf[4] = {0};

	k_pipe_reset(&test_pipe);
	k_pipe_reset(&test_pipe_rev);
	pipe_shared_value = 0;

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      pipe_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	/* Let worker write into test_pipe and block in k_pipe_read(&test_pipe_rev). */
	k_msleep(5);
	zassert_equal(k_pipe_read(&test_pipe, rx_buf, sizeof(rx_buf), K_NO_WAIT),
		      (int)sizeof(rx_buf));
	zassert_equal(memcmp(rx_buf, "buf1", sizeof(rx_buf)), 0);
	pipe_shared_value += 20;
	zassert_equal(pipe_shared_value, 30);

	pipe_shared_value = 77;
	zassert_equal(k_pipe_write(&test_pipe_rev, tx_dir, sizeof(tx_dir), K_FOREVER),
		      (int)sizeof(tx_dir));

	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_equal(pipe_shared_value, 80);
}

static void stack_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	stack_data_t popped = 0;

	/* Phase 1: push into stack buffer while main thread sleeps. */
	stack_shared_value = 11;
	zassert_ok(k_stack_push(&test_stack, (stack_data_t)0x1234U));

	/* Phase 2: block in k_stack_pop for direct handoff from main thread. */
	zassert_ok(k_stack_pop(&test_stack_rev, &popped, K_FOREVER));
	zassert_equal(popped, (stack_data_t)0x5678U);
	stack_shared_value += 7;
}

ZTEST(tsan_suite, test_stack_sync)
{
	stack_data_t popped = 0;

	while (k_stack_pop(&test_stack, &popped, K_NO_WAIT) == 0) {
	}
	while (k_stack_pop(&test_stack_rev, &popped, K_NO_WAIT) == 0) {
	}
	stack_shared_value = 0;

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      stack_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	/* Let worker push into test_stack and block in k_stack_pop(&test_stack_rev). */
	k_msleep(5);
	zassert_ok(k_stack_pop(&test_stack, &popped, K_NO_WAIT));
	zassert_equal(popped, (stack_data_t)0x1234U);
	stack_shared_value += 22;
	zassert_equal(stack_shared_value, 33);

	zassert_ok(k_stack_push(&test_stack_rev, (stack_data_t)0x5678U));

	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_equal(stack_shared_value, 40);
}

static void msgq_peek_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	/* Write shared state before pushing two items for k_msgq_peek_at(). */
	msgq_peek_shared = 123;
	for (uint32_t i = 0; i < 8U; ++i) {
		uint32_t msg = 0xBEEF0000U + i;

		zassert_ok(k_msgq_put(&test_msgq, &msg, K_FOREVER));
		k_yield();
	}
}

ZTEST(tsan_suite, test_msgq_peek_sync)
{
	uint32_t peeked = 0;
	uint32_t peeked_at = 0;

	k_msgq_purge(&test_msgq);
	msgq_peek_shared = 0;

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      msgq_peek_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	/* Poll until two items are queued so peek_at(idx=1) synchronizes. */
	while (k_msgq_peek_at(&test_msgq, &peeked_at, 1) != 0) {
		k_yield();
	}
	zassert_equal(peeked_at, 0xBEEF0001U);
	zassert_equal(msgq_peek_shared, 123);

	/* Peek head and indexed slot before each get across wraparound. */
	for (uint32_t i = 0; i < 8U; ++i) {
		uint32_t got = 0;

		while (k_msgq_peek(&test_msgq, &peeked) != 0) {
			k_yield();
		}
		zassert_equal(peeked, 0xBEEF0000U + i);
		zassert_ok(k_msgq_peek_at(&test_msgq, &peeked_at, 0));
		zassert_equal(peeked_at, 0xBEEF0000U + i);
		zassert_ok(k_msgq_get(&test_msgq, &got, K_FOREVER));
		zassert_equal(got, 0xBEEF0000U + i);
		k_yield();
	}

	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void timer_sync_expiry_handler(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	timer_shared_value += 42;
}

static void timer_stop_fn_handler(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	timer_stop_value = 77;
}

static void timer_stop_sync_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	zassert_equal(k_timer_status_sync(&test_timer), 0U);
	zassert_equal(timer_stop_value, 77);
}

ZTEST(tsan_suite, test_timer_sync_get_stop)
{
	/* 1. k_timer_status_sync() acquires expiry_fn writes without k_sem. */
	timer_shared_value = 0;
	k_timer_init(&test_timer, timer_sync_expiry_handler, NULL);
	k_timer_start(&test_timer, K_MSEC(1), K_NO_WAIT);
	zassert_equal(k_timer_status_sync(&test_timer), 1U);
	zassert_equal(timer_shared_value, 42);

	/* 2. k_timer_status_get() > 0 acquires expiry_fn writes. */
	k_timer_start(&test_timer, K_MSEC(1), K_NO_WAIT);
	while (k_timer_status_get(&test_timer) == 0U) {
		k_msleep(1);
	}
	zassert_equal(timer_shared_value, 84);

	/* 3. Inactive k_timer_stop() after expiry acquires expiry_fn writes. */
	k_timer_start(&test_timer, K_MSEC(1), K_NO_WAIT);
	k_msleep(5);
	k_timer_stop(&test_timer);
	zassert_equal(timer_shared_value, 126);

	/* 4. Active k_timer_stop() synchronizes stop_fn with caller and waiter. */
	timer_stop_value = 0;
	k_timer_init(&test_timer, timer_sync_expiry_handler, timer_stop_fn_handler);
	k_timer_start(&test_timer, K_MSEC(50), K_NO_WAIT);
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      timer_stop_sync_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	k_msleep(2);
	k_timer_stop(&test_timer);
	zassert_equal(timer_stop_value, 77);
	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void work_fast_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	work_fast_value += 11;
}

static void dwork_fast_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	work_fast_value += 22;
}

ZTEST(tsan_suite, test_work_fast_path_sync)
{
	struct k_work_sync sync;

	work_fast_value = 0;
	k_work_init(&test_work, work_fast_handler);
	k_work_init_delayable(&test_dwork, dwork_fast_handler);

	/* Non-waiting k_work_flush() fast path after handler completes. */
	zassert_true(k_work_submit(&test_work) >= 0);
	k_msleep(5);
	zassert_false(k_work_flush(&test_work, &sync));
	zassert_equal(work_fast_value, 11);

	/* Non-waiting k_work_cancel_sync() fast path after handler completes. */
	zassert_true(k_work_submit(&test_work) >= 0);
	k_msleep(5);
	zassert_false(k_work_cancel_sync(&test_work, &sync));
	zassert_equal(work_fast_value, 22);

	/* Non-waiting k_work_flush_delayable() fast path after handler completes. */
	zassert_true(k_work_schedule(&test_dwork, K_MSEC(1)) >= 0);
	k_msleep(5);
	zassert_false(k_work_flush_delayable(&test_dwork, &sync));
	zassert_equal(work_fast_value, 44);

	/* Non-waiting k_work_cancel_delayable_sync() fast path after completion. */
	zassert_true(k_work_schedule(&test_dwork, K_MSEC(1)) >= 0);
	k_msleep(5);
	zassert_false(k_work_cancel_delayable_sync(&test_dwork, &sync));
	zassert_equal(work_fast_value, 66);
}

static void fifo_peek_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	fifo_item_head.value = 0x11112222U;
	k_fifo_put(&test_fifo, &fifo_item_head);

	fifo_item_tail.value = 0x33334444U;
	k_fifo_put(&test_fifo, &fifo_item_tail);
}

ZTEST(tsan_suite, test_fifo_peek_sync)
{
	struct fifo_peek_item *head;
	struct fifo_peek_item *tail;

	while (k_fifo_get(&test_fifo, K_NO_WAIT) != NULL) {
	}
	fifo_item_head.value = 0U;
	fifo_item_tail.value = 0U;

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      fifo_peek_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	while ((head = k_fifo_peek_head(&test_fifo)) == NULL) {
		k_yield();
	}
	zassert_equal_ptr(head, &fifo_item_head);
	zassert_equal(head->value, 0x11112222U);

	while ((tail = k_fifo_peek_tail(&test_fifo)) == NULL || tail == head) {
		k_yield();
	}
	zassert_equal_ptr(tail, &fifo_item_tail);
	zassert_equal(tail->value, 0x33334444U);

	zassert_equal_ptr(k_fifo_get(&test_fifo, K_NO_WAIT), &fifo_item_head);
	zassert_equal_ptr(k_fifo_get(&test_fifo, K_NO_WAIT), &fifo_item_tail);
	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void timer_cleanup_expiry_handler(struct k_timer *timer)
{
	ARG_UNUSED(timer);

	timer_cleanup_value = 99;
}

ZTEST(tsan_suite, test_timer_cleanup_sync)
{
	timer_cleanup_value = 0;
	k_timer_init(&test_timer, timer_cleanup_expiry_handler, NULL);
	k_timer_start(&test_timer, K_MSEC(1), K_NO_WAIT);
	k_msleep(5);

	zassert_ok(k_timer_cleanup(&test_timer));
	zassert_equal(timer_cleanup_value, 99);
}

static void work_drain_slow_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	k_msleep(2);
	work_drain_value = 55;
}

static void work_drain_fast_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	work_drain_value = 77;
}

ZTEST(tsan_suite, test_work_queue_drain_sync)
{
	work_drain_value = 0;
	k_work_queue_init(&drain_workq);
	k_work_queue_start(&drain_workq, drain_workq_stack,
			   K_THREAD_STACK_SIZEOF(drain_workq_stack),
			   same_prio(), NULL);

	/* Blocking drain path waits for handler completion and acquires state. */
	k_work_init(&test_work, work_drain_slow_handler);
	zassert_equal(k_work_submit_to_queue(&drain_workq, &test_work), 1);
	zassert_true(k_work_queue_drain(&drain_workq, false) > 0);
	zassert_equal(work_drain_value, 55);

	/* Already-idle fast path after handler completes without prior drain. */
	k_work_init(&test_work, work_drain_fast_handler);
	zassert_equal(k_work_submit_to_queue(&drain_workq, &test_work), 1);
	k_msleep(5);
	zassert_equal(k_work_queue_drain(&drain_workq, false), 0);
	zassert_equal(work_drain_value, 77);

	zassert_true(k_work_queue_drain(&drain_workq, true) >= 0);
	zassert_ok(k_work_queue_stop(&drain_workq, K_FOREVER));
}

static void poll_blocking_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	k_msleep(2);
	poll_shared_value = 42;
	zassert_ok(k_poll_signal_raise(&test_poll_signal, 0xCAFE));
}

static void poll_fast_and_check_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	poll_fast_shared = 88;
	zassert_ok(k_poll_signal_raise(&test_poll_fast_sig, 0x5678));

	poll_check_shared = 77;
	zassert_ok(k_poll_signal_raise(&test_poll_check_sig, 0x1234));
}

ZTEST(tsan_suite, test_poll_signal_sync)
{
	struct k_poll_event events[1];
	unsigned int signaled = 0U;
	int result = 0;

	/* 1. Blocking k_poll() acquires raised signal. */
	poll_shared_value = 0;
	k_poll_signal_init(&test_poll_signal);
	k_poll_event_init(&events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_poll_signal);

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      poll_blocking_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	zassert_ok(k_poll(events, 1, K_FOREVER));
	zassert_equal(events[0].state, K_POLL_STATE_SIGNALED);
	zassert_equal(poll_shared_value, 42);
	k_poll_signal_check(&test_poll_signal, &signaled, &result);
	zassert_equal(signaled, 1U);
	zassert_equal(result, 0xCAFE);
	zassert_ok(k_thread_join(tid, K_FOREVER));

	/* 2. Already-ready k_poll(K_NO_WAIT) and k_poll_signal_check()
	 * acquire without joining the worker thread first.
	 */
	poll_fast_shared = 0;
	poll_check_shared = 0;
	k_poll_signal_init(&test_poll_fast_sig);
	k_poll_signal_init(&test_poll_check_sig);
	k_poll_event_init(&events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_poll_fast_sig);

	tid = k_thread_create(&worker_thread, worker_stack,
			      K_THREAD_STACK_SIZEOF(worker_stack),
			      poll_fast_and_check_worker, NULL, NULL, NULL,
			      same_prio(), 0, K_NO_WAIT);

	while (k_poll(events, 1, K_NO_WAIT) != 0) {
		k_yield();
	}
	zassert_equal(events[0].state, K_POLL_STATE_SIGNALED);
	zassert_equal(poll_fast_shared, 88);

	signaled = 0U;
	do {
		k_yield();
		k_poll_signal_check(&test_poll_check_sig, &signaled, &result);
	} while (signaled == 0U);
	zassert_equal(result, 0x1234);
	zassert_equal(poll_check_shared, 77);

	zassert_ok(k_thread_join(tid, K_FOREVER));
}

static void work_poll_async_signaler(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	k_msleep(2);
	work_poll_signaler_value = 456;
	zassert_ok(k_poll_signal_raise(&test_work_poll_sig, 0));
}

static void work_poll_async_handler(struct k_work *work)
{
	struct k_work_poll *twork =
		CONTAINER_OF(work, struct k_work_poll, work);

	zassert_ok(twork->poll_result);
	work_poll_result_value =
		work_poll_submitter_value + work_poll_signaler_value;
	k_sem_give(&test_sem_done);
}

static void work_poll_timeout_handler(struct k_work *work)
{
	struct k_work_poll *twork =
		CONTAINER_OF(work, struct k_work_poll, work);

	zassert_equal(twork->poll_result, -EAGAIN);
	zassert_equal(work_poll_timeout_value, 321);
	work_poll_timeout_done = 1;
	k_sem_give(&test_sem_done);
}

static void work_poll_fast_signaler(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	work_poll_fast_value = 789;
	zassert_ok(k_poll_signal_raise(&test_work_poll_fast_sig, 0));
}

static void work_poll_fast_handler(struct k_work *work)
{
	struct k_work_poll *twork =
		CONTAINER_OF(work, struct k_work_poll, work);

	zassert_ok(twork->poll_result);
	zassert_equal(work_poll_fast_value, 789);
	work_poll_fast_done = 1;
	k_sem_give(&test_sem_done);
}

static void work_poll_blocker_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	k_msleep(10);
}

static void work_poll_multi_signaler1(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	work_poll_multi_val1 = 111;
	zassert_ok(k_poll_signal_raise(&test_work_poll_sig, 0));
	k_sem_give(&test_sem);
}

static void work_poll_multi_signaler2(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	zassert_ok(k_sem_take(&test_sem, K_FOREVER));
	work_poll_multi_val2 = 222;
	zassert_ok(k_poll_signal_raise(&test_work_poll_sig2, 0));
}

static void work_poll_multi_handler(struct k_work *work)
{
	struct k_work_poll *twork =
		CONTAINER_OF(work, struct k_work_poll, work);

	zassert_ok(twork->poll_result);
	zassert_equal(work_poll_multi_val1, 111);
	zassert_equal(work_poll_multi_val2, 222);
	work_poll_multi_done = 1;
	k_sem_give(&test_sem_done);
}

ZTEST(tsan_suite, test_work_poll_sync)
{
	struct k_poll_event events[1];

	/* 1. Async signal-triggered k_work_poll_submit(): handler acquires both
	 * submitter state and unrelated signaler state.
	 */
	k_sem_reset(&test_sem);
	k_sem_reset(&test_sem_done);
	work_poll_submitter_value = 0;
	work_poll_signaler_value = 0;
	work_poll_result_value = 0;
	k_poll_signal_init(&test_work_poll_sig);
	k_poll_event_init(&events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_work_poll_sig);
	k_work_poll_init(&test_work_poll, work_poll_async_handler);

	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      work_poll_async_signaler, NULL, NULL,
				      NULL, same_prio(), 0, K_NO_WAIT);

	k_sem_give(&test_sem);
	work_poll_submitter_value = 123;
	zassert_ok(k_work_poll_submit(&test_work_poll, events, 1, K_FOREVER));
	zassert_ok(k_sem_take(&test_sem_done, K_MSEC(100)));
	zassert_equal(work_poll_result_value, 579);
	zassert_ok(k_thread_join(tid, K_FOREVER));

	/* 2. Async timeout-triggered k_work_poll_submit(): timeout ISR and
	 * work handler observe submitter state.
	 */
	work_poll_timeout_value = 321;
	work_poll_timeout_done = 0;
	k_poll_signal_init(&test_work_poll_sig);
	k_poll_event_init(&events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_work_poll_sig);
	k_work_poll_init(&test_work_poll, work_poll_timeout_handler);
	zassert_ok(k_work_poll_submit(&test_work_poll, events, 1, K_MSEC(2)));
	zassert_ok(k_sem_take(&test_sem_done, K_MSEC(100)));
	zassert_equal(work_poll_timeout_done, 1);

	/* 3. Already-ready fast path in k_work_poll_submit() acquires
	 * signaler state before submitting work to the queue.
	 */
	work_poll_fast_value = 0;
	work_poll_fast_done = 0;
	k_poll_signal_init(&test_work_poll_fast_sig);
	k_poll_event_init(&events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_work_poll_fast_sig);
	k_work_poll_init(&test_work_poll, work_poll_fast_handler);

	tid = k_thread_create(&worker_thread, worker_stack,
			      K_THREAD_STACK_SIZEOF(worker_stack),
			      work_poll_fast_signaler, NULL, NULL, NULL,
			      same_prio(), 0, K_NO_WAIT);

	k_msleep(5);
	zassert_ok(k_work_poll_submit(&test_work_poll, events, 1, K_FOREVER));
	zassert_ok(k_sem_take(&test_sem_done, K_MSEC(100)));
	zassert_equal(work_poll_fast_done, 1);
	zassert_ok(k_thread_join(tid, K_FOREVER));

	/* 4. Multi-event k_work_poll_submit_to_queue(): second signaler runs
	 * while poller->is_polling is already false and acquires via
	 * triggered_work_handler() without inheriting signaler1's clock.
	 */
	struct k_poll_event multi_events[2];

	k_sem_reset(&test_sem);
	k_sem_reset(&test_sem_done);
	work_poll_multi_val1 = 0;
	work_poll_multi_val2 = 0;
	work_poll_multi_done = 0;
	k_poll_signal_init(&test_work_poll_sig);
	k_poll_signal_init(&test_work_poll_sig2);
	k_poll_event_init(&multi_events[0], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_work_poll_sig);
	k_poll_event_init(&multi_events[1], K_POLL_TYPE_SIGNAL,
			  K_POLL_MODE_NOTIFY_ONLY, &test_work_poll_sig2);
	k_work_queue_init(&drain_workq);
	k_work_queue_start(&drain_workq, drain_workq_stack,
			   K_THREAD_STACK_SIZEOF(drain_workq_stack),
			   same_prio(), NULL);
	k_work_init(&work_poll_blocker_work, work_poll_blocker_handler);
	zassert_equal(k_work_submit_to_queue(&drain_workq,
					     &work_poll_blocker_work), 1);

	k_work_poll_init(&test_work_poll, work_poll_multi_handler);
	zassert_ok(k_work_poll_submit_to_queue(&drain_workq, &test_work_poll,
					       multi_events, 2, K_FOREVER));

	tid = k_thread_create(&worker_thread, worker_stack,
			      K_THREAD_STACK_SIZEOF(worker_stack),
			      work_poll_multi_signaler1, NULL, NULL, NULL,
			      same_prio(), 0, K_NO_WAIT);
	k_tid_t tid2 = k_thread_create(&worker_thread_2, worker_stack_2,
				       K_THREAD_STACK_SIZEOF(worker_stack_2),
				       work_poll_multi_signaler2, NULL, NULL,
				       NULL, same_prio(), 0, K_NO_WAIT);

	zassert_ok(k_sem_take(&test_sem_done, K_MSEC(100)));
	zassert_equal(work_poll_multi_done, 1);
	zassert_ok(k_thread_join(tid, K_FOREVER));
	zassert_ok(k_thread_join(tid2, K_FOREVER));
	zassert_true(k_work_queue_drain(&drain_workq, true) >= 0);
	zassert_ok(k_work_queue_stop(&drain_workq, K_FOREVER));
}

#if defined(CONFIG_ARCH_POSIX)
#define TEST_ASYNC_IRQ 14U

extern void hw_irq_ctrl_set_irq_async(unsigned int irq);
extern void posix_sw_set_pending_IRQ(unsigned int IRQn);

static int async_isr_value;
static volatile int spin_sink;

static void async_sync_isr(const void *param)
{
	ARG_UNUSED(param);

	k_spinlock_key_t key = k_spin_lock(&test_spinlock);

	async_isr_value += 5;
	k_spin_unlock(&test_spinlock, key);
	k_sem_give(&test_sem);
}

ZTEST(tsan_suite, test_async_and_deferred_irq_sync)
{
	async_isr_value = 0;
	k_sem_reset(&test_sem);
	IRQ_CONNECT(TEST_ASYNC_IRQ, 1, async_sync_isr, NULL, 0);
	irq_enable(TEST_ASYNC_IRQ);

	/* Prime the ISR fiber first. */
	hw_irq_ctrl_set_irq_async(TEST_ASYNC_IRQ);
	zassert_ok(k_sem_take(&test_sem, K_MSEC(50)));

	int64_t t0 = k_uptime_get();

	hw_irq_ctrl_set_irq_async(TEST_ASYNC_IRQ);
	for (int i = 0; i < 64; ++i) {
		k_spinlock_key_t key = k_spin_lock(&test_spinlock);

		async_isr_value += 1;
		k_spin_unlock(&test_spinlock, key);
		spin_sink = i;
	}
	int64_t t1 = k_uptime_get();

	/* Mid-function async delivery must not inflate simulated uptime. */
	zassert_equal(t1, t0);
#if defined(TSAN_TEST_PERTURBED)
	/* With schedule perturbation active, the async IRQ must have drained
	 * mid-loop before reaching k_sem_take() / idle.
	 */
	k_spinlock_key_t key = k_spin_lock(&test_spinlock);
	int mid_loop_val = async_isr_value;

	k_spin_unlock(&test_spinlock, key);
	zassert_equal(mid_loop_val, 74);
#endif
	zassert_ok(k_sem_take(&test_sem, K_MSEC(50)));

	/* Also verify deferred non-offload SW IRQ completes cleanly across
	 * multiple triggers (exercising both immediate and deferred paths).
	 */
	for (int j = 0; j < 4; ++j) {
		posix_sw_set_pending_IRQ(TEST_ASYNC_IRQ);
		for (int i = 0; i < 64; ++i) {
			spin_sink = i;
		}
		zassert_ok(k_sem_take(&test_sem, K_MSEC(50)));
	}

	irq_disable(TEST_ASYNC_IRQ);
	zassert_equal(async_isr_value, 94);
}

#if defined(TSAN_TEST_INTENTIONAL_ISR_RACE)
static atomic_t isr_window_open;
static int isr_racy_value;

static void racy_async_isr(const void *param)
{
	ARG_UNUSED(param);

	if (atomic_get(&isr_window_open) != 0) {
		isr_racy_value += 1;
	}
}

ZTEST(tsan_suite, test_intentional_isr_data_race)
{
	atomic_set(&isr_window_open, 0);
	isr_racy_value = 0;
	IRQ_CONNECT(TEST_ASYNC_IRQ, 1, racy_async_isr, NULL, 0);
	irq_enable(TEST_ASYNC_IRQ);

	/* Prime the ISR fiber before opening the unsynchronized window. */
	hw_irq_ctrl_set_irq_async(TEST_ASYNC_IRQ);
	k_msleep(1);

	int64_t t0 = k_uptime_get();

	/* Hold k_sched_lock() to verify that cooperative/scheduler-locked
	 * synchronization never masks real Thread-vs-ISR data races.
	 */
	k_sched_lock();
	atomic_set(&isr_window_open, 1);
	isr_racy_value += 1;
	hw_irq_ctrl_set_irq_async(TEST_ASYNC_IRQ);
	for (int i = 0; i < 128; ++i) {
		spin_sink = i;
	}
	atomic_set(&isr_window_open, 0);
	k_sched_unlock();

	zassert_equal(k_uptime_get(), t0);
	k_msleep(1);
	irq_disable(TEST_ASYNC_IRQ);
}
#endif
#endif /* CONFIG_ARCH_POSIX */

#if defined(TSAN_TEST_INTENTIONAL_RACE)
static int racy_counter;

static void racy_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	racy_counter += 1;
}

ZTEST(tsan_suite, test_intentional_data_race)
{
	racy_counter = 0;
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      racy_worker, NULL, NULL, NULL,
				      same_prio(), 0, K_NO_WAIT);

	k_yield();
	racy_counter += 1;
	zassert_ok(k_thread_join(tid, K_FOREVER));
}
#endif

#if defined(TSAN_TEST_INTENTIONAL_COOP_PREEMPT_RACE)
static int coop_preempt_racy_counter;

static void coop_racy_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	coop_preempt_racy_counter += 1;
}

ZTEST(tsan_suite, test_intentional_coop_preempt_data_race)
{
	coop_preempt_racy_counter = 0;
	k_tid_t tid = k_thread_create(&worker_thread, worker_stack,
				      K_THREAD_STACK_SIZEOF(worker_stack),
				      coop_racy_worker, NULL, NULL, NULL,
				      COOP_TEST_PRIO, 0, K_NO_WAIT);

	/* Unlocked preemptible thread races with the cooperative worker above. */
	coop_preempt_racy_counter += 1;
	zassert_ok(k_thread_join(tid, K_FOREVER));
}
#endif

ZTEST_SUITE(tsan_suite, NULL, NULL, NULL, NULL, NULL);
