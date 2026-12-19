/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/toolchain.h>

#include "telemetry_batch.h"

#define ARENA_SIZE   CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE
#define MAX_READINGS CONFIG_APP_TELEMETRY_BATCH_MAX_READINGS

/* take() hands over the whole arena, so it is the largest batch. */
BUILD_ASSERT(ARENA_SIZE <= CONFIG_APP_TELEMETRY_BATCH_MAX_BATCH_BYTES,
	     "telemetry batch arena exceeds CONFIG_APP_TELEMETRY_BATCH_MAX_BATCH_BYTES");

/* Bytes held by the oldest n readings: the arena is flat, so reading n starts
 * right after them.
 */
static size_t bytes_before(const struct telemetry_batch *tb, size_t n)
{
	return (n == tb->count) ? tb->used : tb->readings[n].offset;
}

static void remove_oldest(struct telemetry_batch *tb, size_t n)
{
	size_t bytes = bytes_before(tb, n);

	(void)memmove(tb->arena, &tb->arena[bytes], tb->used - bytes);
	(void)memmove(tb->readings, &tb->readings[n], (tb->count - n) * sizeof(tb->readings[0]));
	tb->count -= n;
	tb->used -= bytes;
	for (size_t i = 0; i < tb->count; i++) {
		tb->readings[i].offset -= bytes;
	}
	tb->in_flight = (tb->in_flight > n) ? (tb->in_flight - n) : 0U;
}

void telemetry_batch_init(struct telemetry_batch *tb)
{
	tb->count = 0U;
	tb->used = 0U;
	tb->in_flight = 0U;
	tb->dropped = 0U;
}

int telemetry_batch_record(struct telemetry_batch *tb, int64_t timestamp, const void *data,
			   size_t len)
{
	size_t drop = 0U;

	if ((data == NULL) || (len == 0U)) {
		return -EINVAL;
	}
	if (len > ARENA_SIZE) {
		return -EMSGSIZE;
	}

	/* Ends by drop == count at the latest: then nothing is held and len fits. */
	while (((tb->count - drop) == MAX_READINGS) ||
	       ((tb->used - bytes_before(tb, drop) + len) > ARENA_SIZE)) {
		drop++;
	}
	if (drop > 0U) {
		remove_oldest(tb, drop);
		tb->dropped += drop;
	}

	tb->readings[tb->count] = (struct telemetry_batch_reading){
		.timestamp = timestamp,
		.offset = tb->used,
		.len = len,
	};
	(void)memcpy(&tb->arena[tb->used], data, len);
	tb->count++;
	tb->used += len;

	return 0;
}

bool telemetry_batch_flush_due(const struct telemetry_batch *tb, int64_t now)
{
	if (tb->count == 0U) {
		return false;
	}
	if (((tb->used * 4U) >= (ARENA_SIZE * 3U)) || ((tb->count * 4U) >= (MAX_READINGS * 3U))) {
		return true;
	}

	return (now - tb->readings[0].timestamp) >= CONFIG_APP_TELEMETRY_BATCH_FLUSH_INTERVAL_MS;
}

size_t telemetry_batch_take(struct telemetry_batch *tb, struct telemetry_batch_view *batch)
{
	batch->data = tb->arena;
	batch->len = tb->used;
	batch->readings = tb->readings;
	batch->count = tb->count;
	tb->in_flight = tb->count;

	return tb->count;
}

void telemetry_batch_ack(struct telemetry_batch *tb)
{
	remove_oldest(tb, tb->in_flight);
}

uint32_t telemetry_batch_dropped(const struct telemetry_batch *tb)
{
	return tb->dropped;
}
