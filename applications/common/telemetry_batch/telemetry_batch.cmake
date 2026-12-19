# Bounded RAM buffer of encoded telemetry readings for link outages. An
# application picks it up with:
#
#   include(${CMAKE_CURRENT_LIST_DIR}/../common/telemetry_batch/telemetry_batch.cmake)
#
# after find_package(Zephyr), and sources `rsource "../common/telemetry_batch/Kconfig"`.
# Same include() shape as ../watchdog/ and for the same reason.

zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})

target_sources_ifdef(CONFIG_APP_TELEMETRY_BATCH app PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/telemetry_batch.c)
