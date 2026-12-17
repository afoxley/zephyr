/*
 * Copyright (c) 2026 Google LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Seeded schedule interleaving perturbation for native_sim (requires the TSan
 * toolchain, which enables -fsanitize-coverage=trace-pc).
 *
 * Inactive unless enabled via --sched_perturb_seed=<N|random> or the
 * ZEPHYR_SCHED_PERTURB_SEED environment variable. When enabled, basic-block
 * coverage callbacks drive a private PRNG so runs are reproducible given the
 * printed seed. Preemptible threads are perturbed via k_yield() with zero
 * simulated-time inflation.
 */

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <zephyr/kernel.h>
#include <zephyr/kernel_structs.h>
#include "soc.h"

#include "cmdline.h"
#include "irq_ctrl.h"
#include "irq_handler.h"
#include "posix_core.h"

static bool perturb_enabled;
static uint64_t perturb_seed;
static uint64_t perturb_rng_state;
static uint32_t perturb_max_stride = 32U;
static int32_t perturb_countdown = 1;
static __thread int in_perturb;
static char *perturb_seed_arg;

static uint64_t perturb_next_u64(void)
{
	/* xorshift64* — self-contained PRNG that never touches Zephyr's sys_rand. */
	uint64_t x = perturb_rng_state;

	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	perturb_rng_state = x;
	return x * 0x2545F4914F6CDD1DULL;
}

static uint64_t perturb_make_random_seed(void)
{
	struct timespec ts = { 0 };
	uint64_t s;

	clock_gettime(CLOCK_REALTIME, &ts);
	s = ((uint64_t)ts.tv_sec << 32) ^ (uint64_t)ts.tv_nsec ^
	    ((uint64_t)getpid() * 0x9E3779B97F4A7C15ULL);
	return s != 0ULL ? s : 1ULL;
}

static void perturb_rearm(void)
{
	perturb_countdown = 1 + (int32_t)(perturb_next_u64() % perturb_max_stride);
}

static void sched_perturb_init(void)
{
	const char *spec = perturb_seed_arg;

	if (spec == NULL || spec[0] == '\0') {
		spec = getenv("ZEPHYR_SCHED_PERTURB_SEED");
	}
	if (spec == NULL || spec[0] == '\0' || strcmp(spec, "0") == 0) {
		perturb_enabled = false;
		return;
	}

	if (strcmp(spec, "random") == 0) {
		perturb_seed = perturb_make_random_seed();
	} else {
		perturb_seed = strtoull(spec, NULL, 0);
		if (perturb_seed == 0ULL) {
			perturb_enabled = false;
			return;
		}
	}

	const char *stride_env = getenv("ZEPHYR_SCHED_PERTURB_STRIDE");

	if (stride_env != NULL && stride_env[0] != '\0') {
		unsigned long val = strtoul(stride_env, NULL, 0);

		if (val >= 1UL && val <= 100000UL) {
			perturb_max_stride = (uint32_t)val;
		}
	}

	perturb_rng_state = perturb_seed;
	perturb_rearm();
	perturb_enabled = true;

	fprintf(stderr, "[sched_perturb] enabled seed=0x%llx max_stride=%u\n",
		(unsigned long long)perturb_seed, perturb_max_stride);
}

static void sched_perturb_add_options(void)
{
	static struct args_struct_t perturb_options[] = {
		{
			.option = "sched_perturb_seed",
			.name = "seed",
			.type = 's',
			.dest = (void *)&perturb_seed_arg,
			.descript = "Enable seeded schedule perturbation (0=off, <N>, or 'random')",
		},
		ARG_TABLE_ENDMARKER,
	};

	native_add_command_line_opts(perturb_options);
}

NATIVE_TASK(sched_perturb_add_options, PRE_BOOT_1, 12);
NATIVE_TASK(sched_perturb_init, PRE_BOOT_2, 12);

bool sched_perturb_defer_sw_irq(unsigned int irq)
{
	if (!perturb_enabled || !posix_is_zephyr_thread || in_perturb ||
	    posix_in_swap || !posix_is_cpu_running() ||
	    k_is_in_isr() || k_is_pre_kernel() ||
	    irq >= N_IRQS || !hw_irq_ctrl_is_irq_enabled(irq) ||
	    hw_irq_ctrl_get_current_lock() != 0U) {
		return false;
	}
	/* Defer ~50% of non-offload SW-raised IRQs by 1..max_stride basic blocks. */
	if ((perturb_next_u64() & 1U) == 0U) {
		return false;
	}
	hw_irq_ctrl_set_irq_async(irq);
	perturb_rearm();
	return true;
}

static bool perturb_thread_is_active(const struct k_thread *cur)
{
	return cur != NULL && cur != _kernel.cpus[0].idle_thread &&
	       cur->base.pended_on == NULL &&
	       (cur->base.thread_state & (_THREAD_DEAD | _THREAD_DUMMY)) == 0U;
}

static void sched_perturb_trigger(void)
{
	struct k_thread *cur;

	in_perturb = 1;
	if (!posix_is_cpu_running() || k_is_in_isr() || k_is_pre_kernel()) {
		perturb_rearm();
	} else if (hw_irq_ctrl_get_current_lock() != 0U) {
		/* Never preempt while interrupts are locked; retry soon after unlock. */
		perturb_countdown = 1;
	} else {
		cur = k_sched_current_thread_query();
		if (!perturb_thread_is_active(cur)) {
			perturb_rearm();
		} else if (hw_irq_ctrl_has_async_irqs()) {
			/*
			 * Deliver any pending async host-thread or deferred SW IRQs
			 * right here with zero simulated-time inflation. Real hardware
			 * interrupts preempt both preemptible and cooperative or
			 * scheduler-locked threads whenever IRQs are unlocked.
			 */
			perturb_rearm();
			(void)hw_irq_ctrl_drain_async_irqs();
		} else if (cur->base.prio < 0 || cur->base.sched_locked != 0) {
			/*
			 * Respect Zephyr concurrency legality: cooperative threads
			 * (prio < 0) and scheduler-locked threads cannot be preempted
			 * by thread-to-thread k_yield().
			 */
			perturb_rearm();
		} else {
			perturb_rearm();
			k_yield();
		}
	}
	in_perturb = 0;
}

void __sanitizer_cov_trace_pc(void)
{
	if (!perturb_enabled || !posix_is_zephyr_thread || in_perturb || posix_in_swap) {
		return;
	}
	if (--perturb_countdown > 0) {
		return;
	}
	sched_perturb_trigger();
}
