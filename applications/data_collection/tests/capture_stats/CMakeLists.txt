# SPDX-License-Identifier: Apache-2.0
# The capture path's counters: the real cam_mgmt.c against a fake camera.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(capture_stats)

set(APP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
include(${APP_DIR}/../common/stats/stats.cmake)
include(${APP_DIR}/../common/watchdog/watchdog.cmake)

target_sources(app PRIVATE
  src/main.c
  ${APP_DIR}/src/cam_mgmt.c
)
target_include_directories(app PRIVATE ${APP_DIR}/src)
# Only an architecture with a data cache has this symbol; cam_mgmt.c rounds
# buffers up to it.
target_compile_definitions(app PRIVATE CONFIG_DCACHE_LINE_SIZE=64)
