# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Uploads only while the printer prints: set the printer's address and
  PrusaLink API key and the camera polls PrusaLink each interval, uploading
  while it is PRINTING, PAUSED or ATTENTION and once more as the print ends.
  A printer that does not answer or rejects the key uploads as before and shows
  as `unreachable` or `key rejected`.

### Changed

- 13 KB more free DRAM on the AI-Thinker (97% to 90% used): the AES tables are in flash, and
  the uploader runs on the main thread's stack instead of its own
  (`CONFIG_PRUSA_CAM_CONNECT_STACK_SIZE` is gone; `CONFIG_MAIN_STACK_SIZE` is
  now 6 KB).

### Fixed

- The board hung a few seconds after Home Assistant connected: the thread
  publishing states to it overflowed its 1.5 KB stack into the web shell's.
  It now has 3 KB (`CONFIG_PRUSA_CAM_HA_STACK_SIZE`).
- Home Assistant resolving the camera over mDNS could deadlock the network
  stack until reset (Zephyr patch 0007).
- With a hawkBit server set, every DNS lookup timed out until reboot:
  hawkBit's failed first probe closed the mDNS responder's socket (Zephyr
  patch 0008). hawkBit now also waits for an IPv4 address before probing.
- Answering Home Assistant's mDNS queries overflowed the socket service
  thread's stack into the RX packet pool and crashed the board; it now has
  2.5 KB (ESP32 boards).
- hawkBit polls never completed: requests carried an empty `Host` header,
  and a DDI token over 32 characters cut the end off the request so the
  server waited for more (Zephyr patch 0009 now rejects such a token).

## [0.3.0] - 2026-11-19

### Added

- Terminal in the web page: the device shell over a WebSocket at `/shell`,
  behind the same admin login as the API. ESP32 boards only; costs about 8 KB
  of DRAM (the AI-Thinker goes from 92% to 96% DRAM).

### Changed

- Redesigned web page: status header, snapshot with stat tiles, settings in
  tabs, status refreshed every 10 s, dark and light themes.

### Fixed

- Camera stopped producing frames after the resolution was changed on the
  DFR1154: FHD needed more DMA descriptors than were reserved, and buffers
  kept from a larger resolution overran them after switching back.
- Back-to-back web requests were refused (RST): closed connections held a
  network context for 1.5 s in TIME_WAIT, now 500 ms.

## [0.2.0] - 2026-11-19

Ports the applicable changes from Prusa-Firmware-ESP32-Cam v1.1.3.

### Added

- HD (1280x720) and FHD (1920x1080) resolutions. The web page, the shell and
  `POST /api/config` offer only the sizes the sensor reports as JPEG, and
  `GET /api/config` lists them in a new `resolutions` array. The OV3660
  (DFR1154) gets both; the OV2640 (AI-Thinker) stays at QVGA..UXGA.
- `prusa factory_reset` shell command: erases all settings (config, WiFi
  networks, Home Assistant key, hawkBit settings) and reboots.

### Changed

- WiFi retries back off from 10 s to 5 minutes while the network is missing
  or rejects the password, instead of retrying every 10 s.

### Fixed

- A frame that is not a whole JPEG (SOI..EOI) is dropped and the next one is
  taken, up to 3 tries, instead of being uploaded or streamed.

## [0.1.0] - 2026-11-18

First release: Prusa Connect camera for the AI-Thinker ESP32-CAM and the
DFRobot ESP32-S3 AI Camera (DFR1154).

### Added

- Periodic JPEG upload to the Prusa Connect camera service, with camera info,
  backoff on network and server errors, and a `prusa` shell.
- Config page and JSON API behind basic auth: name, token, interval,
  resolution, quality, flips, rotation (also written to Exif), flash, sensor
  tuning, static IPv4.
- mDNS (`prusa-zcam.local`), MJPEG stream on port 81, `/snapshot.jpg`.
- hawkBit OTA through MCUboot, with the image confirmed only after a camera
  frame and an IPv4 address.
- Home Assistant via the ESPHome native API: camera entity, status and
  controls.
- Core dumps to flash and a build ID in the image.
- native_sim integration tests and on-board HIL tests (`mise run hil prusa_cam`).
