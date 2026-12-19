# Lightweight trace events for recoverable errors. An application picks it up
# with:
#
#   include(${CMAKE_CURRENT_LIST_DIR}/../common/trace_event/trace_event.cmake)
#
# after find_package(Zephyr), and sources `rsource "../common/trace_event/Kconfig"`.
# Same include() shape as ../watchdog/ and for the same reason. The include
# directory is added unconditionally so APP_TRACE() compiles to nothing when
# CONFIG_APP_TRACE_EVENT is off.

zephyr_include_directories(${CMAKE_CURRENT_LIST_DIR})

target_sources_ifdef(CONFIG_APP_TRACE_EVENT app PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/app_trace_event.c)
