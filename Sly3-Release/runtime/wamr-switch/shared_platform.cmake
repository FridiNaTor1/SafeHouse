# External adapter for WAMR 2.4.6. Keep the upstream checkout clean.
add_definitions(-DBH_PLATFORM_SWITCH)
include_directories("${CMAKE_CURRENT_LIST_DIR}" "${SHARED_DIR}/platform/include")
set(PLATFORM_SHARED_SOURCE "${CMAKE_CURRENT_LIST_DIR}/platform.c")
