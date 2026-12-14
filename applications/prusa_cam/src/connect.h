/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PRUSA_CAM_CONNECT_H_
#define PRUSA_CAM_CONNECT_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/toolchain.h>

struct connect_status {
	int64_t last_ms;  /* uptime of the last attempt, 0 = none */
	int last_result;  /* HTTP status, or -errno */
	uint32_t uploads; /* successful snapshot uploads */
	bool stopped;     /* refused by the service; waits for a config change */
	/* PrusaLink state, "unreachable", "key rejected", or "" for none */
	char printer[sizeof("key rejected")];
};

int connect_init(void);

/* The upload loop; never returns. main() ends here, so it runs on main's stack. */
FUNC_NORETURN void connect_run(void);

/* Upload a snapshot now (and resend camera info) instead of waiting, printing or not. */
void connect_kick(void);

/* Check the token and fingerprint with GET /v1/camera-info; see last_result. */
void connect_test(void);

void connect_get_status(struct connect_status *out);

#endif /* PRUSA_CAM_CONNECT_H_ */
