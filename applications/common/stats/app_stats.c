/*
 * Copyright (c) 2026 Richard Osterloh
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/logging/log.h>

#include "app_stats.h"

LOG_MODULE_REGISTER(app_stats, LOG_LEVEL_INF);

int app_stats_register(struct stats_hdr *hdr, const struct stats_name_map *map, uint16_t count,
		       const char *name)
{
	int ret = stats_init_and_reg(hdr, STATS_SIZE_32, count, map, count, name);

	if (ret < 0) {
		LOG_ERR("Stats group '%s' not registered (%d)", name, ret);
	}
	return ret;
}
