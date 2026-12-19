/*
 * Copyright (c) 2026 Richard Osterloh
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Trace events for recoverable errors: a failed I2C read that a retry
 * fixed, a dropped frame, a reconnect. Each APP_TRACE() stores a reason, the
 * call-site PC, the caller's return address (LR), the uptime and an optional
 * integer in a fixed RAM ring. The device carries no strings; on the host,
 * `addr2line -e zephyr.elf <pc> <lr>` against the matching build gives the
 * file and line.
 *
 * Cheap enough for hot paths and safe from ISRs: one spinlock, a few stores,
 * no logging. When the ring is full the oldest event is overwritten and
 * counted in app_trace_event_dropped().
 *
 * An application numbers its own reasons from APP_TRACE_REASON_APP_FIRST:
 *
 *   enum { MY_CAPTURE_RETRY = APP_TRACE_REASON_APP_FIRST, MY_QUEUE_FULL };
 *   APP_TRACE_VAL(MY_CAPTURE_RETRY, err);
 */

#ifndef APP_TRACE_EVENT_H
#define APP_TRACE_EVENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/toolchain.h>

/* Shared reasons. 0 is never a reason, so zeroed memory reads as none. */
enum app_trace_reason {
	APP_TRACE_I2C_RETRY = 1,
	APP_TRACE_NET_RECONNECT,
	APP_TRACE_FRAME_DROPPED,
	APP_TRACE_TIMEOUT,
	APP_TRACE_ALLOC_FAIL,

	APP_TRACE_REASON_APP_FIRST = 0x100,
};

struct app_trace_event {
	/* Return address into the APP_TRACE() call site. */
	uintptr_t pc;
	/* Return address of the function containing the APP_TRACE(). */
	uintptr_t lr;
	uint32_t uptime_ms;
	int32_t value;
	uint16_t reason;
	bool has_value;
};

#ifdef CONFIG_APP_TRACE_EVENT

#define APP_TRACE(reason)            APP_TRACE_RECORD(reason, 0, false)
#define APP_TRACE_VAL(reason, value) APP_TRACE_RECORD(reason, value, true)

/* The barrier keeps the call out of tail position: a tail call (jump) would
 * make the recorded PC the caller's return address instead of this site.
 */
#define APP_TRACE_RECORD(reason, value, has_value)                                                 \
	do {                                                                                       \
		app_trace_event_record((reason), (uintptr_t)__builtin_return_address(0),           \
				       (int32_t)(value), (has_value));                             \
		compiler_barrier();                                                                \
	} while (0)

/* Use APP_TRACE()/APP_TRACE_VAL(); they supply `lr`. */
__noinline void app_trace_event_record(uint16_t reason, uintptr_t lr, int32_t value,
				       bool has_value);

/* Move up to `max` events, oldest first, into `out` and remove them from
 * the ring. Returns the number moved.
 */
size_t app_trace_event_drain(struct app_trace_event *out, size_t max);

/* Events overwritten since boot because the ring was full. */
uint32_t app_trace_event_dropped(void);

#else /* Not built: call sites compile to nothing. */

#define APP_TRACE(reason)                                                                          \
	do {                                                                                       \
		(void)(reason);                                                                    \
	} while (0)
#define APP_TRACE_VAL(reason, value)                                                               \
	do {                                                                                       \
		(void)(reason);                                                                    \
		(void)(value);                                                                     \
	} while (0)

#endif /* CONFIG_APP_TRACE_EVENT */

#endif /* APP_TRACE_EVENT_H */
