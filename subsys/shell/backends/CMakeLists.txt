# SPDX-License-Identifier: Apache-2.0

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_SERIAL
  shell_uart.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_DUMMY
  shell_dummy.c
)

if(CONFIG_TSAN)
  # shell_uart.c uses non-atomic SPSC ring_buf between timer ISR and read_uart(),
  # and shell_dummy.c uses unlocked test buffers.
  set_property(
    SOURCE
      shell_uart.c
      shell_dummy.c
    TARGET_DIRECTORY zephyr
    APPEND PROPERTY COMPILE_OPTIONS -fno-sanitize=thread
  )
endif()

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_RTT
  shell_rtt.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_SSH
  shell_ssh.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_TELNET
  shell_telnet.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_MQTT
  shell_mqtt.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_WEBSOCKET
  shell_websocket.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_RPMSG
  shell_rpmsg.c
)

zephyr_sources_ifdef(
  CONFIG_SHELL_BACKEND_ADSP_MEMORY_WINDOW
  shell_adsp_memory_window.c
)
