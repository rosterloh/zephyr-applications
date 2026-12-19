/*
 * Copyright (c) 2026 Richard Osterloh
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "app_trace_event.h"

#define RING_SIZE CONFIG_APP_TRACE_EVENT_RING_SIZE

static struct app_trace_event ring[RING_SIZE];
static size_t head; /* oldest */
static size_t count;
static uint32_t dropped;
static struct k_spinlock lock;

static size_t ring_index(size_t i)
{
	return (i >= RING_SIZE) ? (i - RING_SIZE) : i;
}

__noinline void app_trace_event_record(uint16_t reason, uintptr_t lr, int32_t value, bool has_value)
{
	/* Not inlined, so this is the return address into the call site. */
	uintptr_t pc = (uintptr_t)__builtin_return_address(0);
	k_spinlock_key_t key = k_spin_lock(&lock);
	struct app_trace_event *e;

	if (count == RING_SIZE) {
		e = &ring[head];
		head = ring_index(head + 1);
		dropped++;
	} else {
		e = &ring[ring_index(head + count)];
		count++;
	}

	*e = (struct app_trace_event){
		.pc = pc,
		.lr = lr,
		.uptime_ms = k_uptime_get_32(),
		.value = value,
		.reason = reason,
		.has_value = has_value,
	};

	k_spin_unlock(&lock, key);
}

size_t app_trace_event_drain(struct app_trace_event *out, size_t max)
{
	k_spinlock_key_t key = k_spin_lock(&lock);
	size_t n = MIN(max, count);

	for (size_t i = 0; i < n; i++) {
		out[i] = ring[head];
		head = ring_index(head + 1);
	}
	count -= n;

	k_spin_unlock(&lock, key);
	return n;
}

uint32_t app_trace_event_dropped(void)
{
	k_spinlock_key_t key = k_spin_lock(&lock);
	uint32_t n = dropped;

	k_spin_unlock(&lock, key);
	return n;
}

#ifdef CONFIG_APP_TRACE_EVENT_SHELL

static const char *const reason_names[] = {
	[APP_TRACE_I2C_RETRY] = "I2C_RETRY",         [APP_TRACE_NET_RECONNECT] = "NET_RECONNECT",
	[APP_TRACE_FRAME_DROPPED] = "FRAME_DROPPED", [APP_TRACE_TIMEOUT] = "TIMEOUT",
	[APP_TRACE_ALLOC_FAIL] = "ALLOC_FAIL",
};

/* One event per line, addresses ready for `addr2line -e zephyr.elf`. */
static int cmd_drain(const struct shell *sh, size_t argc, char **argv)
{
	struct app_trace_event e;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	/* One at a time, so the lock is never held while printing. */
	while (app_trace_event_drain(&e, 1) == 1) {
		const char *name =
			(e.reason < ARRAY_SIZE(reason_names)) ? reason_names[e.reason] : NULL;
		char num[8];

		if (name == NULL) {
			(void)snprintk(num, sizeof(num), "%u", e.reason);
			name = num;
		}

		if (e.has_value) {
			shell_print(sh, "%u %s pc=%p lr=%p value=%d", e.uptime_ms, name,
				    (void *)e.pc, (void *)e.lr, e.value);
		} else {
			shell_print(sh, "%u %s pc=%p lr=%p", e.uptime_ms, name, (void *)e.pc,
				    (void *)e.lr);
		}
	}

	shell_print(sh, "dropped %u", app_trace_event_dropped());
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(sub_trace_event,
			       SHELL_CMD(drain, NULL,
					 "Print and remove every trace event, oldest first",
					 cmd_drain),
			       SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(trace_event, &sub_trace_event, "Trace events for recoverable errors", NULL);

#endif /* CONFIG_APP_TRACE_EVENT_SHELL */
