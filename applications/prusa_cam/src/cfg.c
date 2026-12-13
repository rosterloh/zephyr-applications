/*
 * Copyright (c) 2026 Richard Osterloh <richard.osterloh@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

/* strnlen() */
#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <string.h>
#include <strings.h>

#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>

#include "cfg.h"
#include "prusa_camera.h"

LOG_MODULE_REGISTER(cfg, LOG_LEVEL_INF);

const struct cfg_resolution cfg_resolutions[CFG_RESOLUTION_COUNT] = {
	{"QVGA", 320, 240},   {"VGA", 640, 480},    {"SVGA", 800, 600}, {"XGA", 1024, 768},
	{"SXGA", 1280, 1024}, {"UXGA", 1600, 1200}, {"HD", 1280, 720},  {"FHD", 1920, 1080},
};

static struct cfg cfg = {
	.name = CONFIG_NET_HOSTNAME,
	.interval_s = 30,
	.resolution = 5, /* UXGA: the service suggests 1280x720..1920x1080 */
	.quality = 80,
	.auto_exposure = true,
	.auto_wb = true,
	.auto_gain = true,
};
static struct cfg_printer printer;
static K_MUTEX_DEFINE(cfg_lock);
/* The service wants 16..64 characters; the MAC alone is 12 hex digits. */
#define FP_PREFIX "zephyrcam"
#define FP_ID_MAX ((40 - (sizeof(FP_PREFIX) - 1)) / 2)
static char fingerprint[sizeof(FP_PREFIX) + 2 * FP_ID_MAX];

static int cfg_load(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	struct cfg tmp = {0};
	ssize_t n;

	if (strcmp(key, "printer") == 0) {
		struct cfg_printer p = {0};

		if (read_cb(cb_arg, &p, sizeof(p)) == sizeof(p)) {
			p.key[CFG_PRINTER_KEY_MAX] = '\0';
			printer = p;
		}
		return 0;
	}
	if (strcmp(key, "v1") != 0) {
		return 0;
	}
	n = read_cb(cb_arg, &tmp, sizeof(tmp));
	if (n != sizeof(tmp)) {
		LOG_WRN("Stored config has the wrong size, using defaults");
		return 0;
	}
	tmp.token[CFG_TOKEN_MAX] = '\0';
	tmp.password[CFG_PASSWORD_MAX] = '\0';
	tmp.name[CFG_NAME_MAX] = '\0';
	cfg = tmp;
	return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(prusa, "prusa", NULL, cfg_load, NULL, NULL);

int cfg_init(void)
{
	uint8_t id[FP_ID_MAX];
	ssize_t n = hwinfo_get_device_id(id, sizeof(id));
	int ret;

	if (n <= 0) {
		LOG_ERR("No device id (%d)", (int)n);
		return n < 0 ? (int)n : -EIO;
	}
	strcpy(fingerprint, FP_PREFIX);
	bin2hex(id, n, fingerprint + strlen(FP_PREFIX), sizeof(fingerprint) - strlen(FP_PREFIX));

	ret = settings_subsys_init();
	if (ret < 0) {
		return ret;
	}
	return settings_load_subtree("prusa");
}

void cfg_get(struct cfg *out)
{
	k_mutex_lock(&cfg_lock, K_FOREVER);
	*out = cfg;
	k_mutex_unlock(&cfg_lock);
}

int cfg_set(const struct cfg *in)
{
	struct cfg tmp = *in;
	int ret;

	if (prusa_camera_trigger_from_seconds(tmp.interval_s) < 0 ||
	    (tmp.token[0] != '\0' && !prusa_camera_token_valid(tmp.token)) || tmp.name[0] == '\0' ||
	    strnlen(tmp.name, sizeof(tmp.name)) > CFG_NAME_MAX ||
	    !IN_RANGE(tmp.brightness, -2, 2) || !IN_RANGE(tmp.contrast, -2, 2) ||
	    !IN_RANGE(tmp.saturation, -2, 2) || tmp.resolution >= CFG_RESOLUTION_COUNT ||
	    tmp.quality > 100 || tmp.rotation > 3 ||
	    (tmp.ip != 0 && (tmp.netmask == 0 || tmp.gateway == 0)) ||
	    strnlen(tmp.token, sizeof(tmp.token)) > CFG_TOKEN_MAX ||
	    strnlen(tmp.password, sizeof(tmp.password)) > CFG_PASSWORD_MAX) {
		return -EINVAL;
	}

	k_mutex_lock(&cfg_lock, K_FOREVER);
	ret = settings_save_one("prusa/v1", &tmp, sizeof(tmp));
	if (ret == 0) {
		cfg = tmp;
	}
	k_mutex_unlock(&cfg_lock);

	if (ret == 0) {
		cfg_changed();
	}
	return ret;
}

void cfg_printer_get(struct cfg_printer *out)
{
	k_mutex_lock(&cfg_lock, K_FOREVER);
	*out = printer;
	k_mutex_unlock(&cfg_lock);
}

bool cfg_printer_key_ok(const char *key)
{
	size_t len = strnlen(key, CFG_PRINTER_KEY_MAX + 1);

	/* Goes into a request header as is. */
	if (len > CFG_PRINTER_KEY_MAX) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		if (!isalnum((unsigned char)key[i])) {
			return false;
		}
	}
	return true;
}

int cfg_printer_set(const struct cfg_printer *in)
{
	struct cfg_printer tmp = *in;
	int ret;

	if (!cfg_printer_key_ok(tmp.key)) {
		return -EINVAL;
	}

	k_mutex_lock(&cfg_lock, K_FOREVER);
	ret = settings_save_one("prusa/printer", &tmp, sizeof(tmp));
	if (ret == 0) {
		printer = tmp;
	}
	k_mutex_unlock(&cfg_lock);

	if (ret == 0) {
		cfg_changed();
	}
	return ret;
}

int cfg_resolution_find(const char *name)
{
	for (int i = 0; i < CFG_RESOLUTION_COUNT; i++) {
		if (strcasecmp(name, cfg_resolutions[i].name) == 0) {
			return i;
		}
	}
	return -1;
}

int cfg_factory_reset(void)
{
	void *fs;
	int ret;

	k_mutex_lock(&cfg_lock, K_FOREVER);
	ret = settings_storage_get(&fs);
	if (ret == 0) {
		ret = zms_clear(fs);
	}
	if (ret == 0) {
		LOG_WRN("Settings erased, rebooting");
		log_panic();
		sys_reboot(SYS_REBOOT_COLD);
	}
	k_mutex_unlock(&cfg_lock);
	return ret;
}

const char *cfg_fingerprint(void)
{
	return fingerprint;
}
