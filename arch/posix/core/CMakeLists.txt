# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_library_sources(
  cpuhalt.c
  fatal.c
  irq.c
  swap.c
  thread.c
)

if(CONFIG_ARCH_POSIX_TRAP_ON_FATAL)
  target_sources(native_simulator INTERFACE fatal_trap.c)
endif()

zephyr_library_sources(
  posix_core_nsi.c
)

zephyr_library_compile_options_ifdef(CONFIG_TSAN -fno-sanitize=thread -DZ_TSAN_KERNEL_INTERNAL=1)
zephyr_library_compile_options_ifdef(CONFIG_NATIVE_SIM_SCHED_PERTURB -fno-sanitize-coverage=trace-pc)
