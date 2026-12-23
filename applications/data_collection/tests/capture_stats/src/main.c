/*
 * Copyright (c) 2026 Richard Osterloh
 * SPDX-License-Identifier: Apache-2.0
 *
 * The "capture" stats group, driven through cam_mgmt_capture() against a fake
 * camera that behaves like the ESP32-P4 CSI driver: frames land in queued
 * buffers once streaming starts, and stopping hands the rest back.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/drivers/video.h>
#include <zephyr/kernel.h>
#include <zephyr/stats/stats.h>
#include <zephyr/video/formats.h>
#include <zephyr/video/video.h>
#include <zephyr/ztest.h>

#include "cam_mgmt.h"

#define CAM DEVICE_DT_GET(DT_CHOSEN(zephyr_camera))

/* What the next stream does. */
static struct {
	int frames;    /* frames that arrive before the stream is stopped */
	bool error;    /* then the driver reports VIDEO_BUF_ERROR */
	bool leak;     /* a cancelled buffer is never handed back */
	bool no_start; /* the stream does not start */
} plan;

static K_FIFO_DEFINE(fifo_in);
static K_FIFO_DEFINE(fifo_out);
static struct k_poll_signal *sig_out;
static struct video_buffer *leaked;
/* Frames after the first, still to land. */
static int late_frames;

static const struct video_format_cap fmts[] = {
	{
		.pixelformat = VIDEO_PIX_FMT_SBGGR8,
		.width_min = 64,
		.width_max = 64,
		.height_min = 4,
		.height_max = 4,
	},
	{0},
};

static void raise_sig(int result)
{
	if (sig_out != NULL) {
		k_poll_signal_raise(sig_out, result);
	}
}

static int fake_format(const struct device *dev, struct video_format *fmt)
{
	ARG_UNUSED(dev);
	fmt->pitch = fmt->width;
	return 0;
}

static int fake_get_caps(const struct device *dev, struct video_caps *caps)
{
	ARG_UNUSED(dev);
	caps->format_caps = fmts;
	return 0;
}

static void land_frames(int n)
{
	for (int i = 0; i < n; i++) {
		struct video_buffer *vbuf = k_fifo_get(&fifo_in, K_NO_WAIT);

		zassert_not_null(vbuf, "more frames than buffers");
		vbuf->timestamp = k_uptime_get_32() + 1;
		k_fifo_put(&fifo_out, vbuf);
		raise_sig(VIDEO_BUF_DONE);
		/* As the CSI driver's ISR does when it has no buffer to arm next. */
		if (k_fifo_is_empty(&fifo_in)) {
			raise_sig(VIDEO_BUF_ERROR);
		}
	}
}

/* A frame takes a while, so frames after the first land after the app has
 * dequeued that one: here, at its next call into the driver.
 */
static void land_late_frames(void)
{
	land_frames(late_frames);
	late_frames = 0;
}

static int fake_set_stream(const struct device *dev, bool enable, enum video_buf_type type)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(type);

	land_late_frames();
	if (!enable) {
		return 0;
	}
	if (plan.no_start) {
		return -EIO;
	}
	land_frames(MIN(plan.frames, 1));
	late_frames = plan.frames - MIN(plan.frames, 1);
	if (plan.error) {
		raise_sig(VIDEO_BUF_ERROR);
	}
	return 0;
}

static int fake_enqueue(const struct device *dev, struct video_buffer *vbuf)
{
	ARG_UNUSED(dev);
	vbuf->bytesused = vbuf->size;
	k_fifo_put(&fifo_in, vbuf);
	return 0;
}

static int fake_dequeue(const struct device *dev, struct video_buffer **vbuf, k_timeout_t timeout)
{
	ARG_UNUSED(dev);
	*vbuf = k_fifo_get(&fifo_out, timeout);
	return (*vbuf == NULL) ? -EAGAIN : 0;
}

static int fake_flush(const struct device *dev, bool cancel)
{
	struct video_buffer *vbuf;

	ARG_UNUSED(dev);
	ARG_UNUSED(cancel);
	while ((vbuf = k_fifo_get(&fifo_in, K_NO_WAIT)) != NULL) {
		if (plan.leak && leaked == NULL) {
			leaked = vbuf;
			continue;
		}
		k_fifo_put(&fifo_out, vbuf);
		raise_sig(VIDEO_BUF_ABORTED);
	}
	return 0;
}

static int fake_set_signal(const struct device *dev, struct k_poll_signal *sig)
{
	ARG_UNUSED(dev);
	land_late_frames();
	sig_out = sig;
	return 0;
}

static DEVICE_API(video, fake_api) = {
	.set_format = fake_format,
	.get_format = fake_format,
	.get_caps = fake_get_caps,
	.set_stream = fake_set_stream,
	.enqueue = fake_enqueue,
	.dequeue = fake_dequeue,
	.flush = fake_flush,
	.set_signal = fake_set_signal,
};

DEVICE_DT_DEFINE(DT_CHOSEN(zephyr_camera), NULL, NULL, NULL, NULL, POST_KERNEL,
		 CONFIG_KERNEL_INIT_PRIORITY_DEVICE, &fake_api);

struct lookup {
	const char *name;
	bool found;
	uint32_t value;
};

static int match(struct stats_hdr *hdr, void *arg, const char *name, uint16_t off)
{
	struct lookup *want = arg;

	if (strcmp(name, want->name) == 0) {
		want->found = true;
		want->value = *(uint32_t *)((uint8_t *)hdr + off);
	}
	return 0;
}

/* Read by name from the registered group, as `stat capture` does. */
static uint32_t counter(const char *name)
{
	struct stats_hdr *hdr = stats_group_find("capture");
	struct lookup want = {.name = name};

	zassert_not_null(hdr, "group not registered");
	zassert_ok(stats_walk(hdr, match, &want));
	zassert_true(want.found, "no counter \"%s\"", name);
	return want.value;
}

#define zassert_counter(name, expected)                                                            \
	zassert_equal(counter(name), expected, "%s is %u", name, counter(name))

ZTEST(capture_stats, test_good_captures)
{
	plan.frames = 1;
	zassert_ok(cam_mgmt_capture(CAM));
	zassert_ok(cam_mgmt_capture(CAM));
	zassert_ok(cam_mgmt_capture(CAM));

	zassert_counter("captured", 3);
	zassert_counter("failed", 0);
	zassert_counter("timeouts", 0);
	zassert_counter("driver_errors", 0);
	zassert_counter("dropped", 0);
	/* The frame kept for READ, and nothing else. */
	zassert_counter("bufs_in_use", 1);
}

ZTEST(capture_stats, test_second_frame_is_dropped)
{
	plan.frames = 2;
	zassert_ok(cam_mgmt_capture(CAM));

	zassert_counter("captured", 1);
	zassert_counter("dropped", 1);
	/* Both buffers filled, so the driver ran out. */
	zassert_counter("driver_errors", 1);
	zassert_counter("bufs_in_use", 1);

	/* Not counted again by a capture that fails before streaming: hold the
	 * second buffer (before() releases it).
	 */
	leaked = video_buffer_aligned_alloc(256, CONFIG_VIDEO_BUFFER_POOL_ALIGN, K_NO_WAIT);
	zassert_not_null(leaked);
	zassert_equal(cam_mgmt_capture(CAM), -ENOMEM);
	zassert_counter("driver_errors", 1);
}

ZTEST(capture_stats, test_stalled_receiver)
{
	plan.frames = 1;
	zassert_ok(cam_mgmt_capture(CAM));
	plan.frames = 0;
	zassert_equal(cam_mgmt_capture(CAM), -EAGAIN);

	zassert_counter("captured", 1);
	zassert_counter("failed", 1);
	zassert_counter("timeouts", 1);
	zassert_counter("driver_errors", 0);
	/* Cancelled buffers hold no frame, so none was dropped. */
	zassert_counter("dropped", 0);
	zassert_counter("bufs_in_use", 0);
}

ZTEST(capture_stats, test_driver_error)
{
	plan.error = true;
	zassert_equal(cam_mgmt_capture(CAM), -EAGAIN);
	zassert_counter("driver_errors", 1);
	zassert_counter("timeouts", 1);
	zassert_counter("failed", 1);

	/* The error is not counted again by the next, good capture. */
	plan.error = false;
	plan.frames = 1;
	zassert_ok(cam_mgmt_capture(CAM));
	zassert_counter("driver_errors", 1);
	zassert_counter("captured", 1);
}

ZTEST(capture_stats, test_stream_does_not_start)
{
	plan.no_start = true;
	zassert_equal(cam_mgmt_capture(CAM), -EIO);

	zassert_counter("failed", 1);
	zassert_counter("timeouts", 0);
	zassert_counter("driver_errors", 0);
	zassert_counter("bufs_in_use", 0);
}

ZTEST(capture_stats, test_leaked_buffer_stays_in_use)
{
	plan.frames = 1;
	plan.leak = true;
	zassert_ok(cam_mgmt_capture(CAM));
	zassert_counter("bufs_in_use", 2);

	/* The pool holds two, so the leak costs the next capture. */
	zassert_equal(cam_mgmt_capture(CAM), -ENOMEM);
	zassert_counter("captured", 1);
	zassert_counter("failed", 1);
	zassert_counter("timeouts", 0);
	zassert_counter("driver_errors", 0);
	zassert_counter("bufs_in_use", 1);
}

/* End with no buffer out and every counter at zero: a failed capture releases
 * the retained frame.
 */
static void before(void *f)
{
	ARG_UNUSED(f);

	if (leaked != NULL) {
		zassert_ok(video_buffer_release(leaked));
		leaked = NULL;
	}
	memset(&plan, 0, sizeof(plan));
	plan.no_start = true;
	zassert_equal(cam_mgmt_capture(CAM), -EIO);
	memset(&plan, 0, sizeof(plan));
	stats_reset(stats_group_find("capture"));
}

ZTEST_SUITE(capture_stats, NULL, NULL, before, NULL, NULL);
