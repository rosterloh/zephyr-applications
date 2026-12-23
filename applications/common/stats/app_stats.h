/*
 * Copyright (c) 2026 Richard Osterloh
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Runtime counters on Zephyr's stats subsystem, read with MCUmgr's stat group.
 * Declare a group with Zephyr's macros, ending it with APP_STATS_SECT_END
 * rather than STATS_SECT_END, then define it:
 *
 *   STATS_SECT_START(link_stats)
 *   STATS_SECT_ENTRY(sent)
 *   STATS_SECT_ENTRY(retries)
 *   APP_STATS_SECT_END;
 *
 *   STATS_NAME_START(link_stats)
 *   STATS_NAME(link_stats, sent)
 *   STATS_NAME(link_stats, retries)
 *   STATS_NAME_END(link_stats);
 *
 *   APP_STATS_DEFINE(link_stats, "link");
 *
 *   STATS_INC(link_stats, sent);
 *
 * APP_STATS_DEFINE() registers the group at boot. It fails the build if a
 * counter has no STATS_NAME() or is not 32-bit, if the group name is too long
 * to be requested, or if the group could outgrow one MCUmgr response: split it
 * into several groups rather than raising the buffer.
 *
 * STATS_INC() is a plain read-modify-write. Give each counter one writing
 * thread, or update it under a lock, and prefer the thread that handles an
 * event to the ISR that raises it.
 */

#ifndef APP_STATS_H
#define APP_STATS_H

#include <zephyr/init.h>
#include <zephyr/stats/stats.h>
#include <zephyr/sys/util.h>
#include <zephyr/toolchain.h>

#ifdef CONFIG_APP_STATS

/* Marks where the counters end, which sizeof() cannot: on a 64-bit target the
 * struct's tail padding is the size of one counter.
 */
#define APP_STATS_SECT_END                                                                         \
	uint32_t app_stats_end[];                                                                  \
	STATS_SECT_END

#ifdef CONFIG_MCUMGR_GRP_STAT

/* Largest SMP response: the UDP datagram if there is one, else the buffer it is
 * encoded into. The MTU is never above the buffer size.
 */
#ifdef CONFIG_MCUMGR_TRANSPORT_UDP_MTU
#define APP_STATS_RSP_MAX CONFIG_MCUMGR_TRANSPORT_UDP_MTU
#else
#define APP_STATS_RSP_MAX CONFIG_MCUMGR_TRANSPORT_NETBUF_SIZE
#endif

/* SMP header, CBOR maps and the "rc", "name" and "fields" keys, then the group
 * name.
 */
#define APP_STATS_RSP_OVERHEAD (32 + CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN)
/* A counter at worst: string header, the longest name sent, a 32-bit value. */
#define APP_STATS_RSP_ENTRY    (2 + CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN + 5)

/* Counters that fit one response whatever their names and values. */
#define APP_STATS_MAX_ENTRIES ((APP_STATS_RSP_MAX - APP_STATS_RSP_OVERHEAD) / APP_STATS_RSP_ENTRY)

#define APP_STATS_CHECK_RSP(group, group_name)                                                     \
	BUILD_ASSERT(ARRAY_SIZE(STATS_NAME_MAP_NAME(group)) <= APP_STATS_MAX_ENTRIES,              \
		     "stats group may not fit one MCUmgr response: split it");                     \
	BUILD_ASSERT(sizeof(group_name) <= CONFIG_MCUMGR_GRP_STAT_MAX_NAME_LEN,                    \
		     "stats group name too long for MCUmgr")

#else /* No MCUmgr, so nothing limits a group. */

#define APP_STATS_CHECK_RSP(group, group_name) BUILD_ASSERT(true)

#endif /* CONFIG_MCUMGR_GRP_STAT */

/* Counts entries from the name map: STATS_INIT_AND_REG() divides the struct
 * size instead, which on a 64-bit target makes tail padding a counter.
 */
#define APP_STATS_DEFINE(group, group_name)                                                        \
	static STATS_SECT_DECL(group) group;                                                       \
	BUILD_ASSERT(offsetof(STATS_SECT_DECL(group), app_stats_end) ==                            \
			     sizeof(struct stats_hdr) +                                            \
				     ARRAY_SIZE(STATS_NAME_MAP_NAME(group)) * STATS_SIZE_32,       \
		     "every counter needs a STATS_NAME() and must be 32-bit, and the group "       \
		     "must end with APP_STATS_SECT_END");                                          \
	APP_STATS_CHECK_RSP(group, group_name);                                                    \
	static int app_stats_init_##group(void)                                                    \
	{                                                                                          \
		return app_stats_register(&(group).s_hdr, STATS_NAME_INIT_PARMS(group),            \
					  group_name);                                             \
	}                                                                                          \
	SYS_INIT(app_stats_init_##group, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT)

/* Use APP_STATS_DEFINE(). Returns -EALREADY, and logs, for a name in use. */
int app_stats_register(struct stats_hdr *hdr, const struct stats_name_map *map, uint16_t count,
		       const char *name);

#else /* Not built: the group is never registered. */

#define APP_STATS_SECT_END STATS_SECT_END

#define APP_STATS_DEFINE(group, group_name) static STATS_SECT_DECL(group) group __maybe_unused

#endif /* CONFIG_APP_STATS */

#endif /* APP_STATS_H */
