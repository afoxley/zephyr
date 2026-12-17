# SPDX-License-Identifier: Apache-2.0

zephyr_library()
zephyr_library_sources_ifdef(
  CONFIG_NET_BUF
  buf.c
  buf_simple.c
  )

zephyr_library_compile_options_ifdef(CONFIG_TSAN -fno-sanitize=thread)
