# SPDX-License-Identifier: Apache-2.0
# common/telemetry_batch, through the same include() an application uses.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(telemetry_batch)

target_sources(app PRIVATE src/main.c)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../telemetry_batch.cmake)
