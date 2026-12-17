/*
 * Copyright (c) 2026 Google LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Default TSan suppressions for upstream Zephyr Bluetooth host getters that
 * read connection fields without a lock while the cooperative BT RX workqueue
 * updates them (tracked upstream in zephyr#116316 and #118268).
 *
 * This symbol must be strong (non-weak) because clang links libclang_rt.tsan.a
 * ahead of user objects with --whole-archive, and the runtime already defines
 * a weak empty stub; ELF linkers select the first weak definition. Applications
 * that provide their own __tsan_default_suppressions() hook can disable this
 * file via CONFIG_TSAN_DEFAULT_BT_SUPPRESSIONS=n.
 */
__attribute__((visibility("default")))
const char *__tsan_default_suppressions(void)
{
	return
		"race:^bt_conn_get_info$\n"
		"race:^bt_conn_enc_key_size$\n"
		"race:^bt_conn_get_security$\n";
}
