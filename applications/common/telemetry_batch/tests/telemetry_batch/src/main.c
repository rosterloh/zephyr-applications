/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * The outage behaviour of common/telemetry_batch against a 64-byte arena and
 * 8 descriptors (prj.conf): in-order delivery with original timestamps after
 * a short outage, oldest-first drops and their count after a long one,
 * retry without re-encoding, and when a flush is due.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/ztest.h>

#include "telemetry_batch.h"

BUILD_ASSERT(CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE == 64);
BUILD_ASSERT(CONFIG_APP_TELEMETRY_BATCH_MAX_READINGS == 8);
BUILD_ASSERT(CONFIG_APP_TELEMETRY_BATCH_FLUSH_INTERVAL_MS == 1000);

#define T0 1000000LL

static struct telemetry_batch tb;

/* Reading `seq`: len bytes of (uint8_t)seq, stamped T0 + 100 ms per seq. */
static int64_t stamp(uint32_t seq)
{
	return T0 + (100LL * seq);
}

static void record(uint32_t seq, size_t len)
{
	uint8_t buf[CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE];

	(void)memset(buf, (int)seq, len);
	zassert_ok(telemetry_batch_record(&tb, stamp(seq), buf, len), "seq %u", seq);
}

/* Take, and check it holds seq first..first+count-1 of `len` bytes each, in
 * order, with their original timestamps and a contiguous arena.
 */
static void expect_batch(struct telemetry_batch_view *b, uint32_t first, size_t count, size_t len)
{
	zassert_equal(telemetry_batch_take(&tb, b), count);
	zassert_equal(b->count, count);
	zassert_equal(b->len, count * len);
	for (size_t i = 0; i < count; i++) {
		const struct telemetry_batch_reading *r = &b->readings[i];
		uint32_t seq = first + i;

		zassert_equal(r->timestamp, stamp(seq), "reading %zu", i);
		zassert_equal(r->offset, i * len, "reading %zu", i);
		zassert_equal(r->len, len, "reading %zu", i);
		for (size_t j = 0; j < len; j++) {
			zassert_equal(b->data[r->offset + j], (uint8_t)seq, "reading %zu", i);
		}
	}
}

static void before(void *f)
{
	ARG_UNUSED(f);
	(void)memset(&tb, 0xAA, sizeof(tb));
	telemetry_batch_init(&tb);
}

ZTEST(telemetry_batch, test_short_outage_delivers_in_order)
{
	struct telemetry_batch_view b;

	/* Link down: six readings, within both the slots and the bytes. */
	for (uint32_t seq = 0; seq < 6; seq++) {
		record(seq, 8);
	}

	/* Reconnect. */
	expect_batch(&b, 0, 6, 8);
	telemetry_batch_ack(&tb);

	zassert_equal(telemetry_batch_take(&tb, &b), 0);
	zassert_equal(b.len, 0);
	zassert_equal(telemetry_batch_dropped(&tb), 0);
}

ZTEST(telemetry_batch, test_long_outage_drops_oldest_by_slots)
{
	struct telemetry_batch_view b;

	/* 11 readings, 44 bytes: the 8 descriptors run out first. */
	for (uint32_t seq = 0; seq < 11; seq++) {
		record(seq, 4);
	}

	zassert_equal(telemetry_batch_dropped(&tb), 3);
	expect_batch(&b, 3, 8, 4);
}

ZTEST(telemetry_batch, test_long_outage_drops_oldest_by_bytes)
{
	struct telemetry_batch_view b;

	/* Four 16-byte readings fill the 64-byte arena. */
	for (uint32_t seq = 0; seq < 6; seq++) {
		record(seq, 16);
	}

	zassert_equal(telemetry_batch_dropped(&tb), 2);
	expect_batch(&b, 2, 4, 16);
}

ZTEST(telemetry_batch, test_one_record_drops_several)
{
	struct telemetry_batch_view b;

	record(0, 20);
	record(1, 40);
	/* 90 bytes: dropping seq 0 still leaves 70, so seq 1 goes too. */
	record(2, 30);

	zassert_equal(telemetry_batch_dropped(&tb), 2);
	expect_batch(&b, 2, 1, 30);
}

ZTEST(telemetry_batch, test_rejects_empty_and_oversized)
{
	uint8_t big[CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE + 1] = {0};
	struct telemetry_batch_view b;

	record(0, 8);

	zassert_equal(telemetry_batch_record(&tb, T0, big, 0), -EINVAL);
	zassert_equal(telemetry_batch_record(&tb, T0, NULL, 1), -EINVAL);
	zassert_equal(telemetry_batch_record(&tb, T0, big, sizeof(big)), -EMSGSIZE);
	zassert_equal(telemetry_batch_dropped(&tb), 0);
	expect_batch(&b, 0, 1, 8);

	/* Exactly the arena fits, displacing everything else. */
	record(1, CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE);
	zassert_equal(telemetry_batch_dropped(&tb), 1);
	expect_batch(&b, 1, 1, CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE);
}

ZTEST(telemetry_batch, test_retry_resends_same_bytes)
{
	struct telemetry_batch_view b;
	uint8_t sent[3 * 8];

	for (uint32_t seq = 0; seq < 3; seq++) {
		record(seq, 8);
	}
	expect_batch(&b, 0, 3, 8);
	(void)memcpy(sent, b.data, b.len);

	/* The send fails: no ack. A reading arrives before the retry. */
	record(3, 8);

	expect_batch(&b, 0, 4, 8);
	zassert_mem_equal(b.data, sent, sizeof(sent));

	telemetry_batch_ack(&tb);
	zassert_equal(telemetry_batch_take(&tb, &b), 0);
	zassert_equal(telemetry_batch_dropped(&tb), 0);
}

ZTEST(telemetry_batch, test_ack_keeps_readings_recorded_after_take)
{
	struct telemetry_batch_view b;

	for (uint32_t seq = 0; seq < 3; seq++) {
		record(seq, 8);
	}
	expect_batch(&b, 0, 3, 8);

	/* Recorded while the batch is in flight. */
	record(3, 8);
	record(4, 8);
	telemetry_batch_ack(&tb);

	expect_batch(&b, 3, 2, 8);
}

ZTEST(telemetry_batch, test_ack_after_drop_of_in_flight)
{
	struct telemetry_batch_view b;

	for (uint32_t seq = 0; seq < 8; seq++) {
		record(seq, 4);
	}
	expect_batch(&b, 0, 8, 4);

	/* Two more while all 8 are in flight: seq 0 and 1 are dropped. */
	record(8, 4);
	record(9, 4);
	zassert_equal(telemetry_batch_dropped(&tb), 2);

	/* Acks the 6 taken readings still held, not the 2 new ones. */
	telemetry_batch_ack(&tb);
	expect_batch(&b, 8, 2, 4);
}

ZTEST(telemetry_batch, test_ack_without_take_keeps_everything)
{
	struct telemetry_batch_view b;

	record(0, 8);
	telemetry_batch_ack(&tb);

	expect_batch(&b, 0, 1, 8);
}

ZTEST(telemetry_batch, test_flush_due_by_age)
{
	zassert_false(telemetry_batch_flush_due(&tb, T0 + 1000000));

	record(0, 8);
	zassert_false(telemetry_batch_flush_due(&tb, stamp(0)));
	zassert_false(telemetry_batch_flush_due(&tb, stamp(0) + 999));
	zassert_true(telemetry_batch_flush_due(&tb, stamp(0) + 1000));

	/* Age follows the oldest reading, not the newest. */
	record(5, 8);
	zassert_true(telemetry_batch_flush_due(&tb, stamp(0) + 1000));
}

ZTEST(telemetry_batch, test_flush_due_by_bytes)
{
	struct telemetry_batch_view b;

	/* 47 of 64 bytes in two readings: under 3/4. */
	record(0, 16);
	record(1, 31);
	zassert_false(telemetry_batch_flush_due(&tb, stamp(1)));

	/* 48 of 64. */
	telemetry_batch_init(&tb);
	record(0, 16);
	record(1, 32);
	zassert_true(telemetry_batch_flush_due(&tb, stamp(1)));

	zassert_equal(telemetry_batch_take(&tb, &b), 2);
	telemetry_batch_ack(&tb);
	zassert_false(telemetry_batch_flush_due(&tb, stamp(1)));
}

ZTEST(telemetry_batch, test_flush_due_by_slots)
{
	/* 5 of 8 descriptors, 5 bytes. */
	for (uint32_t seq = 0; seq < 5; seq++) {
		record(seq, 1);
	}
	zassert_false(telemetry_batch_flush_due(&tb, stamp(4)));

	/* 6 of 8. */
	record(5, 1);
	zassert_true(telemetry_batch_flush_due(&tb, stamp(5)));
}

ZTEST_SUITE(telemetry_batch, NULL, NULL, before, NULL, NULL);
