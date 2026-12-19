/*
 * Copyright (c) 2026 Richard Osterloh
 * SPDX-License-Identifier: Apache-2.0
 *
 * common/trace_event against a 4-entry ring (prj.conf): order, drop-oldest
 * and its count, value capture, PC/LR capture, a record from an ISR, and
 * draining through the shell command.
 */

#include <string.h>

#include <zephyr/irq_offload.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_dummy.h>
#include <zephyr/ztest.h>

#include "app_trace_event.h"

BUILD_ASSERT(CONFIG_APP_TRACE_EVENT_RING_SIZE == 4);

#define RING_SIZE CONFIG_APP_TRACE_EVENT_RING_SIZE

enum {
	TEST_REASON_APP = APP_TRACE_REASON_APP_FIRST,
};

static struct app_trace_event ev[RING_SIZE + 1];

static size_t drain_all(void)
{
	return app_trace_event_drain(ev, ARRAY_SIZE(ev));
}

static void before(void *f)
{
	ARG_UNUSED(f);
	(void)drain_all();
}

ZTEST(trace_event, test_drains_in_order)
{
	APP_TRACE(APP_TRACE_I2C_RETRY);
	APP_TRACE(APP_TRACE_NET_RECONNECT);
	APP_TRACE(TEST_REASON_APP);

	zassert_equal(drain_all(), 3);
	zassert_equal(ev[0].reason, APP_TRACE_I2C_RETRY);
	zassert_equal(ev[1].reason, APP_TRACE_NET_RECONNECT);
	zassert_equal(ev[2].reason, TEST_REASON_APP);
	zassert_true(ev[0].uptime_ms <= ev[1].uptime_ms && ev[1].uptime_ms <= ev[2].uptime_ms);

	zassert_equal(drain_all(), 0, "drain removes what it returns");
}

ZTEST(trace_event, test_full_ring_drops_oldest_and_counts)
{
	uint32_t dropped = app_trace_event_dropped();

	for (int32_t seq = 0; seq < RING_SIZE + 3; seq++) {
		APP_TRACE_VAL(APP_TRACE_FRAME_DROPPED, seq);
	}

	zassert_equal(app_trace_event_dropped() - dropped, 3);
	zassert_equal(drain_all(), RING_SIZE);
	for (int32_t i = 0; i < RING_SIZE; i++) {
		zassert_equal(ev[i].value, i + 3, "event %d", i);
	}

	/* Space again after the drain: nothing more is dropped. */
	APP_TRACE(APP_TRACE_TIMEOUT);
	zassert_equal(app_trace_event_dropped() - dropped, 3);
}

ZTEST(trace_event, test_value_capture)
{
	APP_TRACE_VAL(APP_TRACE_ALLOC_FAIL, -42);
	APP_TRACE_VAL(APP_TRACE_ALLOC_FAIL, INT32_MAX);
	APP_TRACE(APP_TRACE_ALLOC_FAIL);

	zassert_equal(drain_all(), 3);
	zassert_true(ev[0].has_value);
	zassert_equal(ev[0].value, -42);
	zassert_true(ev[1].has_value);
	zassert_equal(ev[1].value, INT32_MAX);
	zassert_false(ev[2].has_value);
	zassert_equal(ev[2].value, 0);
}

/* Returns its own return address, which the event's LR must match. */
static __noinline uintptr_t trace_here(void)
{
	APP_TRACE(APP_TRACE_I2C_RETRY);
	return (uintptr_t)__builtin_return_address(0);
}

ZTEST(trace_event, test_pc_and_lr)
{
	uintptr_t lr = trace_here();

	zassert_equal(drain_all(), 1);
	zassert_equal(ev[0].lr, lr);
	/* The PC is the return address into trace_here(), a few bytes in. */
	zassert_true(ev[0].pc > (uintptr_t)trace_here && ev[0].pc < (uintptr_t)trace_here + 64,
		     "pc %p not in trace_here() at %p", (void *)ev[0].pc, (void *)trace_here);
}

/* APP_TRACE() last: without the barrier the call becomes a tail jump and the
 * PC lands in the caller instead.
 */
static __noinline void trace_last(void)
{
	APP_TRACE(APP_TRACE_I2C_RETRY);
}

ZTEST(trace_event, test_pc_in_tail_position)
{
	trace_last();

	zassert_equal(drain_all(), 1);
	zassert_true(ev[0].pc > (uintptr_t)trace_last && ev[0].pc < (uintptr_t)trace_last + 64,
		     "pc %p not in trace_last() at %p", (void *)ev[0].pc, (void *)trace_last);
}

static void record_from_isr(const void *arg)
{
	*(bool *)arg = k_is_in_isr();
	APP_TRACE_VAL(APP_TRACE_TIMEOUT, 7);
}

ZTEST(trace_event, test_record_from_isr)
{
	bool in_isr = false;

	APP_TRACE(APP_TRACE_I2C_RETRY);
	irq_offload(record_from_isr, &in_isr);
	APP_TRACE(APP_TRACE_NET_RECONNECT);

	zassert_true(in_isr, "irq_offload did not run in ISR context");
	zassert_equal(drain_all(), 3);
	zassert_equal(ev[1].reason, APP_TRACE_TIMEOUT);
	zassert_equal(ev[1].value, 7);
	zassert_equal(ev[2].reason, APP_TRACE_NET_RECONNECT);
}

ZTEST(trace_event, test_shell_drain)
{
	const struct shell *sh = shell_backend_dummy_get_ptr();
	const char *out;
	size_t len;

	APP_TRACE(APP_TRACE_I2C_RETRY);
	APP_TRACE_VAL(TEST_REASON_APP, -5);

	shell_backend_dummy_clear_output(sh);
	zassert_ok(shell_execute_cmd(sh, "trace_event drain"));
	out = shell_backend_dummy_get_output(sh, &len);

	zassert_not_null(strstr(out, " I2C_RETRY pc=0x"), "%s", out);
	zassert_not_null(strstr(out, " 256 pc=0x"), "%s", out);
	zassert_not_null(strstr(out, " value=-5"), "%s", out);
	zassert_true(strstr(out, "I2C_RETRY") < strstr(out, " 256 "), "oldest first: %s", out);
	zassert_not_null(strstr(out, "dropped "), "%s", out);
	zassert_equal(drain_all(), 0, "the command empties the ring");
}

static void *setup(void)
{
	const struct shell *sh = shell_backend_dummy_get_ptr();

	zassert_true(WAIT_FOR(shell_ready(sh), 20000, k_msleep(1)), "shell not ready");
	return NULL;
}

ZTEST_SUITE(trace_event, NULL, setup, before, NULL, NULL);
