# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2023 Nordic Semiconductor ASA

zephyr_library()

zephyr_library_sources(
  soc.c
  native_tasks.c
  native_remap.c
)

zephyr_library_include_directories(
  ${ZEPHYR_BASE}/kernel/include
  ${ZEPHYR_BASE}/arch/posix/include
)

set(SOC_LINKER_SCRIPT ${ZEPHYR_BASE}/include/zephyr/arch/posix/linker.ld CACHE INTERNAL "")

zephyr_library_sources_ifdef(CONFIG_CPU_FREQ_PSTATE_SET_SOC cpu_freq.c)

zephyr_library_compile_options_ifdef(CONFIG_TSAN -fno-sanitize=thread -DZ_TSAN_KERNEL_INTERNAL=1)
zephyr_library_compile_options_ifdef(CONFIG_NATIVE_SIM_SCHED_PERTURB -fno-sanitize-coverage=trace-pc)
