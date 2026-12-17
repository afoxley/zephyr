/*
 * Copyright (c) 2023 Nordic Semiconductor ASA
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "nsi_tasks.h"

#if defined(ZEPHYR_TSAN_ENABLED) || defined(CONFIG_TSAN)
extern void AnnotateIgnoreReadsBegin(const char *f, int l);
extern void AnnotateIgnoreReadsEnd(const char *f, int l);
extern void AnnotateIgnoreWritesBegin(const char *f, int l);
extern void AnnotateIgnoreWritesEnd(const char *f, int l);
#define NSI_TSAN_IGNORE_BEGIN() do { \
	AnnotateIgnoreReadsBegin(__FILE__, __LINE__); \
	AnnotateIgnoreWritesBegin(__FILE__, __LINE__); \
} while (0)
#define NSI_TSAN_IGNORE_END() do { \
	AnnotateIgnoreWritesEnd(__FILE__, __LINE__); \
	AnnotateIgnoreReadsEnd(__FILE__, __LINE__); \
} while (0)
#else
#define NSI_TSAN_IGNORE_BEGIN() do { } while (0)
#define NSI_TSAN_IGNORE_END() do { } while (0)
#endif

/**
 * @brief Run the set of special NSI tasks corresponding to the given level
 *
 * @param level One of NSITASK_*_LEVEL as defined in nsi_tasks.h
 */
void nsi_run_tasks(int level)
{
	extern void (*__nsi_PRE_BOOT_1_tasks_start[])(void);
	extern void (*__nsi_PRE_BOOT_2_tasks_start[])(void);
	extern void (*__nsi_HW_INIT_tasks_start[])(void);
	extern void (*__nsi_PRE_BOOT_3_tasks_start[])(void);
	extern void (*__nsi_FIRST_SLEEP_tasks_start[])(void);
	extern void (*__nsi_ON_EXIT_PRE_tasks_start[])(void);
	extern void (*__nsi_ON_EXIT_POST_tasks_start[])(void);
	extern void (*__nsi_tasks_end[])(void);

	static void (**nsi_pre_tasks[])(void) = {
		__nsi_PRE_BOOT_1_tasks_start,
		__nsi_PRE_BOOT_2_tasks_start,
		__nsi_HW_INIT_tasks_start,
		__nsi_PRE_BOOT_3_tasks_start,
		__nsi_FIRST_SLEEP_tasks_start,
		__nsi_ON_EXIT_PRE_tasks_start,
		__nsi_ON_EXIT_POST_tasks_start,
		__nsi_tasks_end
	};

	void (**fptr)(void);

	/* ON_EXIT_PRE and ON_EXIT_POST run on the host thread after
	 * the simulated CPU is halted; suppress TSan teardown races on host
	 * resources (e.g. PTY file descriptors) previously used by ISR fibers.
	 */
	if (level >= NSITASK_ON_EXIT_PRE_LEVEL) {
		NSI_TSAN_IGNORE_BEGIN();
	}

	for (fptr = nsi_pre_tasks[level]; fptr < nsi_pre_tasks[level+1];
		fptr++) {
		if (*fptr) { /* LCOV_EXCL_BR_LINE */
			(*fptr)();
		}
	}

	if (level >= NSITASK_ON_EXIT_PRE_LEVEL) {
		NSI_TSAN_IGNORE_END();
	}
}
