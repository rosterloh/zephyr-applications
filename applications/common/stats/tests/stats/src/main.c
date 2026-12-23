/*
 * Copyright (c) 2026 Richard Osterloh
 * SPDX-License-Identifier: Apache-2.0
 *
 * common/stats as an SMP client sees it: groups in `stat list`, named values in
 * `stat <group>`, the largest group APP_STATS_DEFINE() allows in one response,
 * and a name that is already taken.
 */

#include <errno.h>
#include <string.h>

#include <mgmt/mcumgr/transport/smp_internal.h>
#include <zcbor_decode.h>
#include <zcbor_encode.h>
#include <zephyr/kernel.h>
#include <zephyr/mgmt/mcumgr/grp/stat_mgmt/stat_mgmt.h>
#include <zephyr/mgmt/mcumgr/mgmt/mgmt.h>
#include <zephyr/mgmt/mcumgr/smp/smp.h>
#include <zephyr/mgmt/mcumgr/transport/smp.h>
#include <zephyr/mgmt/mcumgr/transport/smp_raw_dummy.h>
#include <zephyr/net_buf.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

#include "app_stats.h"

/* Odd, so a 64-bit target pads the struct: no padding may show as a counter. */
STATS_SECT_START(link_stats)
STATS_SECT_ENTRY(sent)
STATS_SECT_ENTRY(retries)
STATS_SECT_ENTRY(in_use)
APP_STATS_SECT_END;

STATS_NAME_START(link_stats)
STATS_NAME(link_stats, sent)
STATS_NAME(link_stats, retries)
STATS_NAME(link_stats, in_use)
STATS_NAME_END(link_stats);

APP_STATS_DEFINE(link_stats, "link");

/* As many counters as APP_STATS_DEFINE() accepts, each as large on the wire as
 * one can be: a name of CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN and, in the test,
 * UINT32_MAX.
 */
BUILD_ASSERT(APP_STATS_MAX_ENTRIES == 8 && CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN == 32,
	     "resize full_stats");

STATS_SECT_START(full_stats)
STATS_SECT_ENTRY(counter_with_a_32_character_nam0)
STATS_SECT_ENTRY(counter_with_a_32_character_nam1)
STATS_SECT_ENTRY(counter_with_a_32_character_nam2)
STATS_SECT_ENTRY(counter_with_a_32_character_nam3)
STATS_SECT_ENTRY(counter_with_a_32_character_nam4)
STATS_SECT_ENTRY(counter_with_a_32_character_nam5)
STATS_SECT_ENTRY(counter_with_a_32_character_nam6)
STATS_SECT_ENTRY(counter_with_a_32_character_nam7)
APP_STATS_SECT_END;

STATS_NAME_START(full_stats)
STATS_NAME(full_stats, counter_with_a_32_character_nam0)
STATS_NAME(full_stats, counter_with_a_32_character_nam1)
STATS_NAME(full_stats, counter_with_a_32_character_nam2)
STATS_NAME(full_stats, counter_with_a_32_character_nam3)
STATS_NAME(full_stats, counter_with_a_32_character_nam4)
STATS_NAME(full_stats, counter_with_a_32_character_nam5)
STATS_NAME(full_stats, counter_with_a_32_character_nam6)
STATS_NAME(full_stats, counter_with_a_32_character_nam7)
STATS_NAME_END(full_stats);

#define FULL_GROUP_NAME "group_with_a_31_character_name_"
BUILD_ASSERT(sizeof(FULL_GROUP_NAME) == CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN);

APP_STATS_DEFINE(full_stats, FULL_GROUP_NAME);

struct field {
	char name[CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN + 1];
	uint32_t value;
};

static struct field fields[APP_STATS_MAX_ENTRIES + 1];

/* Send one read request to the stat group; the response is the caller's to free. */
static struct net_buf *request(uint8_t id, const char *name)
{
	uint8_t req[sizeof(struct smp_hdr) + 64];
	struct smp_hdr *hdr = (struct smp_hdr *)req;
	uint8_t *body = req + sizeof(*hdr);
	struct net_buf *rsp;
	size_t len;

	ZCBOR_STATE_E(zse, 1, body, sizeof(req) - sizeof(*hdr), 0);
	zassert_true(zcbor_map_start_encode(zse, 1));
	if (name != NULL) {
		zassert_true(zcbor_tstr_put_lit(zse, "name") && zcbor_tstr_put_term(zse, name, 48));
	}
	zassert_true(zcbor_map_end_encode(zse, 1));
	len = zse->payload - body;

	*hdr = (struct smp_hdr){
		.nh_op = MGMT_OP_READ,
		.nh_len = sys_cpu_to_be16(len),
		.nh_group = sys_cpu_to_be16(MGMT_GROUP_ID_STAT),
		.nh_id = id,
	};

	smp_raw_dummy_clear_state();
	(void)smp_raw_dummy_tx_pkt(req, sizeof(*hdr) + len);
	smp_raw_dummy_add_data();
	zassert_true(smp_raw_dummy_wait_for_data(3), "no response");

	rsp = smp_raw_dummy_get_outgoing();
	zassert_not_null(rsp);
	return rsp;
}

static bool is_key(const struct zcbor_string *key, const char *str)
{
	return key->len == strlen(str) && memcmp(key->value, str, key->len) == 0;
}

/* Enter the value of `key` in the response map. */
static void find_key(zcbor_state_t *zsd, const char *key)
{
	struct zcbor_string str;

	zassert_true(zcbor_map_start_decode(zsd));
	while (zcbor_tstr_decode(zsd, &str)) {
		if (is_key(&str, key)) {
			return;
		}
		zassert_true(zcbor_any_skip(zsd, NULL));
	}
	zassert_unreachable("no \"%s\" in the response", key);
}

/* `stat <group>` into fields[]. Returns the number of counters. */
static size_t stat_show(const char *group, size_t *rsp_len)
{
	struct net_buf *rsp = request(STAT_MGMT_ID_SHOW, group);
	struct zcbor_string name;
	size_t n = 0;

	ZCBOR_STATE_D(zsd, 3, rsp->data + sizeof(struct smp_hdr), rsp->len - sizeof(struct smp_hdr),
		      1, 0);
	find_key(zsd, "fields");
	zassert_true(zcbor_map_start_decode(zsd));
	while (zcbor_tstr_decode(zsd, &name)) {
		zassert_true(n < ARRAY_SIZE(fields) && name.len < sizeof(fields[n].name));
		memcpy(fields[n].name, name.value, name.len);
		fields[n].name[name.len] = '\0';
		zassert_true(zcbor_uint32_decode(zsd, &fields[n].value));
		n++;
	}
	zassert_true(zcbor_map_end_decode(zsd));

	if (rsp_len != NULL) {
		*rsp_len = rsp->len;
	}
	smp_packet_free(rsp);
	return n;
}

ZTEST(stats, test_list_has_every_group)
{
	struct net_buf *rsp = request(STAT_MGMT_ID_LIST, NULL);
	struct zcbor_string name;
	bool link = false;
	bool full = false;

	ZCBOR_STATE_D(zsd, 3, rsp->data + sizeof(struct smp_hdr), rsp->len - sizeof(struct smp_hdr),
		      1, 0);
	find_key(zsd, "stat_list");
	zassert_true(zcbor_list_start_decode(zsd));
	while (zcbor_tstr_decode(zsd, &name)) {
		link |= is_key(&name, "link");
		full |= is_key(&name, FULL_GROUP_NAME);
	}
	smp_packet_free(rsp);

	zassert_true(link);
	zassert_true(full);
}

ZTEST(stats, test_show_returns_named_live_values)
{
	STATS_INC(link_stats, sent);
	STATS_INCN(link_stats, sent, 41);
	STATS_SET(link_stats, in_use, 3);
	STATS_INCN(link_stats, in_use, -1);

	/* What APP_STATS_DEFINE() registered, whatever the struct's padding. */
	zassert_equal(link_stats.s_hdr.s_cnt, 3);
	zassert_equal(link_stats.s_hdr.s_size, STATS_SIZE_32);
	zassert_equal(stat_show("link", NULL), 3, "padding reported as a counter");
	zassert_str_equal(fields[0].name, "sent");
	zassert_equal(fields[0].value, 42);
	zassert_str_equal(fields[1].name, "retries");
	zassert_equal(fields[1].value, 0);
	zassert_str_equal(fields[2].name, "in_use");
	zassert_equal(fields[2].value, 2);

	STATS_INC(link_stats, retries);
	zassert_equal(stat_show("link", NULL), 3);
	zassert_equal(fields[1].value, 1);
}

ZTEST(stats, test_largest_group_fits_one_response)
{
	size_t len;

	memset((uint8_t *)&full_stats + sizeof(struct stats_hdr), 0xff,
	       APP_STATS_MAX_ENTRIES * STATS_SIZE_32);

	zassert_equal(stat_show(FULL_GROUP_NAME, &len), APP_STATS_MAX_ENTRIES);
	zassert_equal(fields[APP_STATS_MAX_ENTRIES - 1].value, UINT32_MAX);
	zassert_str_equal(fields[0].name, "counter_with_a_32_character_nam0");
	TC_PRINT("largest response: %zu of %d bytes\n", len, APP_STATS_RSP_MAX);
	zassert_true(len <= APP_STATS_RSP_OVERHEAD + APP_STATS_MAX_ENTRIES * APP_STATS_RSP_ENTRY,
		     "%zu bytes: the size estimate is too low", len);
}

ZTEST(stats, test_duplicate_name_is_refused)
{
	static STATS_SECT_DECL(link_stats) other;

	zassert_equal(app_stats_register(&other.s_hdr, STATS_NAME_INIT_PARMS(link_stats), "link"),
		      -EALREADY);
	zassert_equal_ptr(stats_group_find("link"), &link_stats.s_hdr);
}

static void before(void *f)
{
	ARG_UNUSED(f);
	stats_reset(&link_stats.s_hdr);
	smp_raw_dummy_enable();
}

ZTEST_SUITE(stats, NULL, NULL, before, NULL, NULL);
