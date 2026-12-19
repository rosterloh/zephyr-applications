/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Bounded RAM buffer of already-encoded telemetry readings, for riding out a
 * link outage. Readings are encoded once by the application and stored in a
 * flat byte arena, oldest first, each with a (timestamp, offset, length)
 * descriptor. When the arena or the descriptors run out, the oldest readings
 * are dropped and counted.
 *
 * No clock, transport or locking: the caller passes timestamps in and
 * serialises every call on one instance.
 *
 * Usage, from the publisher:
 *
 *   if (telemetry_batch_flush_due(&tb, now)) {
 *           struct telemetry_batch_view b;
 *
 *           if (telemetry_batch_take(&tb, &b) > 0 && send(&b) == 0) {
 *                   telemetry_batch_ack(&tb);
 *           }
 *   }
 *
 * A failed send is simply not acked: the next take returns the same bytes
 * (plus anything recorded since), with no re-encoding.
 */

#ifndef APP_TELEMETRY_BATCH_H
#define APP_TELEMETRY_BATCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct telemetry_batch_reading {
	int64_t timestamp;
	uint32_t offset;
	uint32_t len;
};

struct telemetry_batch {
	uint8_t arena[CONFIG_APP_TELEMETRY_BATCH_ARENA_SIZE];
	struct telemetry_batch_reading readings[CONFIG_APP_TELEMETRY_BATCH_MAX_READINGS];
	size_t count;
	size_t used;
	size_t in_flight;
	uint32_t dropped;
};

/* The readings held at telemetry_batch_take(), oldest first. Reading i is
 * data[readings[i].offset] for readings[i].len bytes; all of them are the
 * contiguous data[0..len). Points into the instance: valid until the next
 * record() or ack().
 */
struct telemetry_batch_view {
	const uint8_t *data;
	size_t len;
	const struct telemetry_batch_reading *readings;
	size_t count;
};

void telemetry_batch_init(struct telemetry_batch *tb);

/* Append a copy of one encoded reading. Timestamps are milliseconds on any
 * clock the caller keeps monotonic (flush_due compares them with `now`).
 * Drops the oldest readings first if needed to make room.
 * Returns 0, -EINVAL for an empty reading, or -EMSGSIZE if it is larger than
 * the whole arena (nothing is dropped then).
 */
int telemetry_batch_record(struct telemetry_batch *tb, int64_t timestamp, const void *data,
			   size_t len);

/* True if anything is held and the arena or descriptors are at least 3/4
 * full, or the oldest reading is CONFIG_APP_TELEMETRY_BATCH_FLUSH_INTERVAL_MS
 * old at `now`.
 */
bool telemetry_batch_flush_due(const struct telemetry_batch *tb, int64_t now);

/* Fill `batch` with every reading held and mark them in flight. Returns the
 * number of readings (0 when empty). Calling it again before ack() re-takes
 * them, plus anything recorded since.
 */
size_t telemetry_batch_take(struct telemetry_batch *tb, struct telemetry_batch_view *batch);

/* Release the readings of the last take(), minus any dropped since. Readings
 * recorded after that take() stay.
 */
void telemetry_batch_ack(struct telemetry_batch *tb);

/* Readings dropped to make room since init. */
uint32_t telemetry_batch_dropped(const struct telemetry_batch *tb);

#endif /* APP_TELEMETRY_BATCH_H */
