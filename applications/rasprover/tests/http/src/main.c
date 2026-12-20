/*
 * Copyright (c) 2026 Richard Osterloh
 * SPDX-License-Identifier: Apache-2.0
 *
 * rasprover's status page (src/app_http.c) on Zephyr's HTTP server, fetched
 * over loopback the way curl would: HTTP/1.1, Connection: close. The modules
 * the page reads from are stubbed below with values exact in binary, so the
 * milli-unit conversion can be checked to the digit.
 */

#include <stdlib.h>
#include <string.h>

#include <zephyr/app_version.h>
#include <zephyr/data/json.h>
#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#include "app_gimbal.h"
#include "app_http.h"
#include "app_motors.h"
#include "app_network.h"
#include "app_sensors.h"

/* Stubs for what app_http.c reads. */

static bool power_ok;
static bool joints_ok;

bool app_net_ipv4_ready(void)
{
	return true;
}

bool app_sensors_last_power(struct app_power *out)
{
	if (!power_ok) {
		return false;
	}
	*out = (struct app_power){
		.voltage_mv = 12340,
		.current_ma = 567,
		.power_mw = 7000,
		.uptime_ms = k_uptime_get(),
	};
	return true;
}

bool app_motors_read_joint_state(struct app_motors_joint_state joints[APP_MOTORS_JOINT_COUNT])
{
	joints[0] = (struct app_motors_joint_state){"left_wheel_joint", 1.5, -0.25};
	joints[1] = (struct app_motors_joint_state){"right_wheel_joint", -2.0, 0.125};
	return joints_ok;
}

bool app_gimbal_read_joint_state(struct app_gimbal_joint_state joints[APP_GIMBAL_JOINT_COUNT])
{
	joints[0] = (struct app_gimbal_joint_state){"pan_joint", 0.5, 0.0};
	joints[1] = (struct app_gimbal_joint_state){"tilt_joint", -0.75, 1.0};
	return joints_ok;
}

/* Client side. */

static char rsp[2048];

/* GET path; returns the response length, headers and (chunked) body. */
static size_t http_get(const char *path)
{
	struct net_sockaddr_in sa = {
		.sin_family = NET_AF_INET,
		.sin_port = net_htons(CONFIG_APP_HTTP_PORT),
	};
	struct timeval timeout = {.tv_sec = 5};
	char req[128];
	size_t len = 0;
	ssize_t n;
	int fd;

	zassert_equal(zsock_inet_pton(NET_AF_INET, "127.0.0.1", &sa.sin_addr), 1);
	fd = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);
	zassert_true(fd >= 0, "socket: %d", errno);
	zassert_ok(zsock_setsockopt(fd, ZSOCK_SOL_SOCKET, ZSOCK_SO_RCVTIMEO, &timeout,
				    sizeof(timeout)));
	zassert_ok(zsock_connect(fd, (struct net_sockaddr *)&sa, sizeof(sa)), "connect: %d", errno);

	n = snprintk(req, sizeof(req),
		     "GET %s HTTP/1.1\r\nHost: rasprover\r\nConnection: close\r\n\r\n", path);
	zassert_equal(zsock_send(fd, req, n, 0), n, "send: %d", errno);

	/* The server closes after the response, which delimits it. */
	while ((n = zsock_recv(fd, rsp + len, sizeof(rsp) - 1 - len, 0)) > 0) {
		len += n;
	}
	zassert_equal(n, 0, "recv: %d", errno);
	zsock_close(fd);

	rsp[len] = '\0';
	return len;
}

/* The body of a chunked response, joined in place; NULL if malformed. */
static char *dechunk(char *msg, size_t *body_len)
{
	char *in = strstr(msg, "\r\n\r\n");
	char *body;
	char *out;

	if (in == NULL) {
		return NULL;
	}
	body = out = in + 4;
	in = body;
	for (;;) {
		char *end;
		unsigned long size = strtoul(in, &end, 16);

		if (end == in || strncmp(end, "\r\n", 2) != 0) {
			return NULL;
		}
		in = end + 2;
		if (size == 0) {
			break;
		}
		if (strlen(in) < size + 2 || strncmp(in + size, "\r\n", 2) != 0) {
			return NULL;
		}
		memmove(out, in, size);
		out += size;
		in += size + 2;
	}
	*out = '\0';
	*body_len = out - body;
	return body;
}

/* What /status.json must contain, parsed with Zephyr's JSON library so the
 * body is checked as JSON and not only as text.
 */
struct joint {
	const char *name;
	int64_t position_mrad;
	int64_t velocity_mrad_s;
};

struct power {
	int32_t voltage_mv;
	int32_t current_ma;
	int32_t power_mw;
	int64_t age_ms;
};

struct status {
	const char *version;
	int64_t uptime_ms;
	bool net;
	bool time_synced;
	struct power power;
	struct joint wheels[APP_MOTORS_JOINT_COUNT];
	size_t wheels_len;
	struct joint gimbal[APP_GIMBAL_JOINT_COUNT];
	size_t gimbal_len;
};

static const struct json_obj_descr joint_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct joint, name, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct joint, position_mrad, JSON_TOK_INT64),
	JSON_OBJ_DESCR_PRIM(struct joint, velocity_mrad_s, JSON_TOK_INT64),
};

static const struct json_obj_descr power_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct power, voltage_mv, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct power, current_ma, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct power, power_mw, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct power, age_ms, JSON_TOK_INT64),
};

static const struct json_obj_descr status_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct status, version, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct status, uptime_ms, JSON_TOK_INT64),
	JSON_OBJ_DESCR_PRIM(struct status, net, JSON_TOK_TRUE),
	JSON_OBJ_DESCR_PRIM(struct status, time_synced, JSON_TOK_TRUE),
	JSON_OBJ_DESCR_OBJECT(struct status, power, power_descr),
	JSON_OBJ_DESCR_OBJ_ARRAY(struct status, wheels, APP_MOTORS_JOINT_COUNT, wheels_len,
				 joint_descr, ARRAY_SIZE(joint_descr)),
	JSON_OBJ_DESCR_OBJ_ARRAY(struct status, gimbal, APP_GIMBAL_JOINT_COUNT, gimbal_len,
				 joint_descr, ARRAY_SIZE(joint_descr)),
};

static void assert_joint(const struct joint *j, const char *name, int64_t pos, int64_t vel)
{
	zassert_str_equal(j->name, name);
	zassert_equal(j->position_mrad, pos, "%s position %lld", name, j->position_mrad);
	zassert_equal(j->velocity_mrad_s, vel, "%s velocity %lld", name, j->velocity_mrad_s);
}

ZTEST(rasprover_http, test_status_json)
{
	struct status s = {0};
	int64_t before = k_uptime_get();
	size_t body_len;
	char *body;
	int64_t ret;

	power_ok = true;
	joints_ok = true;
	http_get("/status.json");

	zassert_true(strncmp(rsp, "HTTP/1.1 200", 12) == 0, "%s", rsp);
	zassert_not_null(strstr(rsp, "Content-Type: application/json\r\n"), "%s", rsp);
	body = dechunk(rsp, &body_len);
	zassert_not_null(body, "%s", rsp);

	ret = json_obj_parse(body, body_len, status_descr, ARRAY_SIZE(status_descr), &s);
	zassert_equal(ret, BIT_MASK(ARRAY_SIZE(status_descr)), "parsed fields 0x%llx", ret);

	zassert_str_equal(s.version, APP_VERSION_STRING);
	zassert_between_inclusive(s.uptime_ms, before, k_uptime_get());
	zassert_true(s.net);
	/* APP_TIME_SYNC is off here (no SNTP), so the inline stub says false. */
	zassert_false(s.time_synced);

	zassert_equal(s.power.voltage_mv, 12340);
	zassert_equal(s.power.current_ma, 567);
	zassert_equal(s.power.power_mw, 7000);
	zassert_true(s.power.age_ms >= 0 && s.power.age_ms < 1000, "age %lld", s.power.age_ms);

	zassert_equal(s.wheels_len, 2);
	assert_joint(&s.wheels[0], "left_wheel_joint", 1500, -250);
	assert_joint(&s.wheels[1], "right_wheel_joint", -2000, 125);
	zassert_equal(s.gimbal_len, 2);
	assert_joint(&s.gimbal[0], "pan_joint", 500, 0);
	assert_joint(&s.gimbal[1], "tilt_joint", -750, 1000);
}

/* Before the first INA219 reading, and with the actuators unreadable. */
ZTEST(rasprover_http, test_status_json_nulls)
{
	static const char gimbal_null[] = ",\"gimbal\":null}";
	size_t body_len;
	char *body;

	power_ok = false;
	joints_ok = false;
	http_get("/status.json");

	zassert_true(strncmp(rsp, "HTTP/1.1 200", 12) == 0, "%s", rsp);
	body = dechunk(rsp, &body_len);
	zassert_not_null(body, "%s", rsp);
	zassert_not_null(strstr(body, ",\"power\":null,"), "%s", body);
	zassert_not_null(strstr(body, ",\"wheels\":null,"), "%s", body);
	zassert_str_equal(body + body_len - (sizeof(gimbal_null) - 1), gimbal_null);
}

ZTEST(rasprover_http, test_index_polls_status)
{
	http_get("/");

	zassert_true(strncmp(rsp, "HTTP/1.1 200", 12) == 0, "%s", rsp);
	zassert_not_null(strstr(rsp, "Content-Type: text/html\r\n"), "%s", rsp);
	zassert_not_null(strstr(rsp, "fetch('/status.json')"), "%s", rsp);
}

ZTEST(rasprover_http, test_unknown_path_is_404)
{
	http_get("/state.json");

	zassert_true(strncmp(rsp, "HTTP/1.1 404 Not Found\r\n", 24) == 0, "%s", rsp);
}

static void *setup(void)
{
	zassert_ok(app_http_start());
	return NULL;
}

ZTEST_SUITE(rasprover_http, NULL, setup, NULL, NULL, NULL);
