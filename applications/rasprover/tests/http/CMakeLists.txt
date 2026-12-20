# SPDX-License-Identifier: Apache-2.0
#
# rasprover's HTTP status page on Zephyr's HTTP server over loopback. app_http.c
# is the shipped file; the modules it reads from are stubbed in src/main.c.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(rasprover_http)

set(APP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_sources(app PRIVATE
  src/main.c
  ${APP_DIR}/src/app_http.c
)
target_include_directories(app PRIVATE
  ${APP_DIR}/src
  ${APP_DIR}/../common/time
)

zephyr_linker_sources(SECTIONS ${APP_DIR}/sections-rom.ld)
zephyr_linker_section(NAME http_resource_desc_rasprover_http
  KVMA RAM_REGION GROUP RODATA_REGION
)
