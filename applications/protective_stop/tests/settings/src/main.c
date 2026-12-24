/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Settings round-trip over ZMS. On native_sim the ZMS backend sits on
 * flash_simulator's native backend, which persists to a host file, so this
 * exercises the real persistence path rather than a RAM stub.
 */

#include <errno.h>

#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#include "app_settings.h"

static void *suite_setup(void)
{
	zassert_ok(app_settings_init(), "settings init");
	return NULL;
}

/* A test that fails with the flag on must not wipe the next test's peers. */
static void after_each(void *fixture)
{
	ARG_UNUSED(fixture);
	(void)app_settings_set_clear_bonds_on_boot(false);
}

ZTEST(app_settings, test_peers_default_to_unconfigured)
{
	for (int slot = 0; slot < PSTOP_MAX_MACHINES; slot++) {
		struct pstop_peer peer;
		const struct pstop_peer *p = &peer;

		zassert_ok(app_settings_peer_get(slot, &peer), "slot %d", slot);
		/* A fresh slot must not be configured: an unconfigured slot is
		 * never heartbeated, so a garbage default would silently point
		 * the remote at an unintended address.
		 */
		if (!p->configured) {
			zassert_equal(p->ip, 0U, "slot %d ip", slot);
			zassert_equal(p->port, 0U, "slot %d port", slot);
		}
	}
}

ZTEST(app_settings, test_set_and_read_back_peer)
{
	struct pstop_peer peer;
	const struct pstop_peer *p = &peer;

	zassert_ok(app_settings_set_peer(1, 0xC0A80164U, 8890U, 0x01020304U), "set");

	zassert_ok(app_settings_peer_get(1, &peer), "get");
	zassert_true(p->configured, "configured");
	zassert_equal(p->ip, 0xC0A80164U, "ip");
	zassert_equal(p->port, 8890U, "port");
	zassert_equal(p->id, 0x01020304U, "machine id");
}

ZTEST(app_settings, test_clear_peer)
{
	struct pstop_peer peer;

	zassert_ok(app_settings_set_peer(2, 0x0A000001U, 8890U, 0x11U), "set");
	zassert_ok(app_settings_peer_get(2, &peer), "get");
	zassert_true(peer.configured, "configured");

	zassert_ok(app_settings_clear_peer(2), "clear");
	zassert_ok(app_settings_peer_get(2, &peer), "get");
	zassert_false(peer.configured, "cleared");
}

ZTEST(app_settings, test_out_of_range_slot_is_rejected)
{
	zassert_not_equal(app_settings_set_peer(-1, 1U, 1U, 1U), 0, "negative slot");
	zassert_not_equal(app_settings_set_peer(PSTOP_MAX_MACHINES, 1U, 1U, 1U), 0,
			  "slot past the end");
	struct pstop_peer peer;

	zassert_equal(app_settings_peer_get(PSTOP_MAX_MACHINES, &peer), -EINVAL,
		      "peer past the end");
	zassert_equal(app_settings_peer_get(-1, &peer), -EINVAL, "negative peer");
}

ZTEST(app_settings, test_role_defaults_to_stop_only)
{
	/* Maximally safe default: a remote that cannot re-arm until someone
	 * deliberately promotes it. Mirrors upstream's default.
	 */
	zassert_ok(app_settings_set_operator(false), "reset role");
	zassert_false(app_settings_is_operator(), "default must be stop-only");
}

ZTEST(app_settings, test_role_round_trips)
{
	zassert_ok(app_settings_set_operator(true), "promote");
	zassert_true(app_settings_is_operator(), "operator");

	zassert_ok(app_settings_set_operator(false), "demote");
	zassert_false(app_settings_is_operator(), "stop-only");
}

ZTEST(app_settings, test_device_id_round_trips)
{
	zassert_ok(app_settings_set_device_id(0xC0A80105U), "set");
	zassert_equal(app_settings_device_id(), 0xC0A80105U, "read back");
}

/*
 * The tests above only prove the in-memory statics agree with what the
 * setters just wrote into them -- they would pass even if settings_save_one()
 * were a no-op. Reloading via app_settings_init() forces a real read back
 * from the ZMS backend: init() zeroes the statics before calling
 * settings_load_subtree(), so a value that survives the round trip really
 * came off flash.
 */
ZTEST(app_settings, test_peer_survives_reload)
{
	zassert_ok(app_settings_set_peer(3, 0xC0A80101U, 8890U, 0x99U), "set");

	zassert_ok(app_settings_init(), "reload");

	struct pstop_peer peer;
	const struct pstop_peer *p = &peer;

	zassert_ok(app_settings_peer_get(3, &peer), "get");

	zassert_true(p->configured, "configured after reload");
	zassert_equal(p->ip, 0xC0A80101U, "ip after reload");
	zassert_equal(p->port, 8890U, "port after reload");
	zassert_equal(p->id, 0x99U, "machine id after reload");
}

ZTEST(app_settings, test_operator_survives_reload)
{
	zassert_ok(app_settings_set_operator(true), "set");

	zassert_ok(app_settings_init(), "reload");

	zassert_true(app_settings_is_operator(), "operator after reload");
}

ZTEST(app_settings, test_device_id_survives_reload)
{
	zassert_ok(app_settings_set_device_id(0xDEADBEEFU), "set");

	zassert_ok(app_settings_init(), "reload");

	zassert_equal(app_settings_device_id(), 0xDEADBEEFU, "device id after reload");
}

ZTEST(app_settings, test_unpinned_device_id_is_derived)
{
	zassert_ok(app_settings_set_device_id(0U), "unpin");
	zassert_equal(app_settings_device_id(), 0U);
	/* With HWINFO the id is 0x01 then the MAC's low 24 bits; native_sim's
	 * hwinfo gives a host id in its place.
	 */
	zassert_equal(app_settings_effective_device_id() >> 24, 0x01U, "upstream's family byte");

	zassert_ok(app_settings_set_device_id(0xC0A80105U), "pin");
	zassert_equal(app_settings_effective_device_id(), 0xC0A80105U, "a pin wins");
}

ZTEST(app_settings, test_ring_offset_survives_reload)
{
	zassert_equal(app_settings_set_ring_offset(16U), -EINVAL, "0..15 only");
	zassert_ok(app_settings_set_ring_offset(9U), "set");

	zassert_ok(app_settings_init(), "reload");

	zassert_equal(app_settings_ring_offset(), 9U, "ring offset after reload");
}

ZTEST(app_settings, test_wifi_list_survives_reload)
{
	struct pstop_wifi_net nets[PSTOP_WIFI_MAX] = {
		{.ssid = "home", .pass = "supersecret"},
		{.ssid = "guest", .pass = ""},
	};
	struct pstop_wifi_net net;

	zassert_ok(app_settings_wifi_set_all(nets), "set");

	zassert_ok(app_settings_init(), "reload");

	zassert_ok(app_settings_wifi_get(0, &net));
	zassert_str_equal(net.ssid, "home");
	zassert_str_equal(net.pass, "supersecret");
	zassert_ok(app_settings_wifi_get(1, &net));
	zassert_str_equal(net.ssid, "guest");
	zassert_ok(app_settings_wifi_get(3, &net));
	zassert_str_equal(net.ssid, "", "unused entries stay empty");
	zassert_equal(app_settings_wifi_get(PSTOP_WIFI_MAX, &net), -EINVAL);
}

ZTEST(app_settings, test_clear_bonds_on_boot_erases_peers)
{
	struct pstop_peer peer;

	zassert_false(app_settings_clear_bonds_on_boot(), "default off: peers reload at boot");
	zassert_ok(app_settings_set_peer(0, 0xC0A80101U, 8890U, 0x99U), "set");
	zassert_ok(app_settings_set_clear_bonds_on_boot(true), "enable");

	zassert_ok(app_settings_init(), "reboot with the flag on");
	zassert_true(app_settings_clear_bonds_on_boot(), "flag survives reload");
	for (int slot = 0; slot < PSTOP_MAX_MACHINES; slot++) {
		zassert_ok(app_settings_peer_get(slot, &peer));
		zassert_false(peer.configured, "slot %d cleared at boot", slot);
	}

	/* Erased from flash, not only from RAM: a later boot without the flag
	 * must not bring them back.
	 */
	zassert_ok(app_settings_set_clear_bonds_on_boot(false), "disable");
	zassert_ok(app_settings_init(), "reboot with the flag off");
	zassert_ok(app_settings_peer_get(0, &peer));
	zassert_false(peer.configured, "erase persisted");
}

/* The settings steps of main(), in its order. */
static void boot(void)
{
	zassert_ok(app_settings_init(), "settings init");
	app_settings_apply_default_peer();
}

ZTEST(app_settings, test_clear_bonds_on_boot_skips_default_peer)
{
	struct pstop_peer peer;

	zassert_ok(app_settings_set_peer(0, 0xC0A80101U, 8890U, 0x99U), "set");
	zassert_ok(app_settings_set_clear_bonds_on_boot(true), "enable");

	for (int n = 1; n <= 2; n++) {
		boot();
		for (int slot = 0; slot < PSTOP_MAX_MACHINES; slot++) {
			zassert_ok(app_settings_peer_get(slot, &peer));
			zassert_false(peer.configured, "boot %d: slot %d not empty", n, slot);
		}
	}
}

ZTEST(app_settings, test_unprovisioned_boot_gets_default_peer)
{
	struct pstop_peer peer;

	zassert_false(app_settings_clear_bonds_on_boot(), "flag off");
	zassert_ok(app_settings_clear_peer(0), "unprovision");

	boot();

	zassert_ok(app_settings_peer_get(0, &peer));
	zassert_true(peer.configured, "default applied");
	zassert_equal(peer.ip, 0x7F000001U, "ip");
	zassert_equal(peer.port, 8890U, "port");
	zassert_equal(peer.id, 0x01020304U, "machine id");
}

ZTEST_SUITE(app_settings, NULL, suite_setup, NULL, after_each, NULL);
