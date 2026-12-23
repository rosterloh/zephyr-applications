# Runtime counters read over MCUmgr. An application picks it up with:
#
#   include(${CMAKE_CURRENT_LIST_DIR}/../common/stats/stats.cmake)
#
# after find_package(Zephyr), and sources `rsource "../common/stats/Kconfig"`.
# Same include() shape as ../watchdog/ and for the same reason. The include
# directory is added unconditionally so counters compile to nothing when
# CONFIG_APP_STATS is off.

zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})

target_sources_ifdef(CONFIG_APP_STATS app PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/app_stats.c)
