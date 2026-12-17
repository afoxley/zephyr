# SPDX-License-Identifier: Apache-2.0

add_subdirectory(modules)
add_subdirectory(backends)

if(CONFIG_SHELL_REMOTE_CLI)
  zephyr_sources_ifdef(
    CONFIG_SHELL
    shell_remote_cli.c
    shell_utils.c)
else()
  zephyr_sources_ifdef(
    CONFIG_SHELL
    shell.c
    shell_fprintf.c
    shell_utils.c
    shell_ops.c
    )
endif()

zephyr_sources_ifdef(CONFIG_SHELL_REMOTE shell_remote.c)

if(NOT CONFIG_SHELL_LOG_BACKEND_CUSTOM)
  zephyr_sources_ifdef(
    CONFIG_SHELL_LOG_BACKEND
    shell_log_backend.c
  )
endif()

zephyr_sources_ifdef(
  CONFIG_SHELL_HELP
  shell_help.c
  )

zephyr_sources_ifdef(
  CONFIG_SHELL_CMDS
  shell_cmds.c
  )

zephyr_sources_ifdef(
  CONFIG_SHELL_HISTORY
  shell_history.c
  )

zephyr_sources_ifdef(
  CONFIG_SHELL_WILDCARD
  shell_wildcard.c
  )

if(CONFIG_TSAN)
  # shell_start()/shell_execute_cmd() access sh->ctx->state without atomics and
  # shell_log_backend.c shares backend filter state directly with log_core.
  set_property(
    SOURCE
      shell.c
      shell_fprintf.c
      shell_utils.c
      shell_ops.c
      shell_log_backend.c
      shell_help.c
      shell_cmds.c
      shell_history.c
      shell_wildcard.c
    TARGET_DIRECTORY zephyr
    APPEND PROPERTY COMPILE_OPTIONS -fno-sanitize=thread
  )
endif()
