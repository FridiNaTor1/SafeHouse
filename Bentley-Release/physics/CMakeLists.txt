# Hackpack's HKX adapter, developer tool and physics regression tests.
cmake_minimum_required(VERSION 3.20)
get_filename_component(CANE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# the game's .hkx physics files -> bodies through the generic HKX reader: the developer tools
add_library(bentley_physics_hkx STATIC bphys_hkx.cpp)
target_include_directories(bentley_physics_hkx PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CANE_ROOT}/File Extractor/hackpack" "${CANE_ROOT}/Libraries/libchdr/deps/lzma-26.02/include"
                           "${CANE_ROOT}/Libraries/include" "${CANE_ROOT}/platform")
target_link_libraries(bentley_physics_hkx PUBLIC ape-physics-native PRIVATE ape-common)

if(BUILD_TESTING)
  # synthetic scenes only (no game data)
  add_executable(bentley-physics-tests tests/bphys_tests.cpp)
  target_link_libraries(bentley-physics-tests PRIVATE ape-physics)
  add_test(NAME bentley-physics COMMAND bentley-physics-tests)
endif()

# dev tool: census of the game's physics data, level loading, RPCS3 replay comparisons (needs the extracted data)
add_executable(bentley-physics-tool tools/bphys_tool.cpp)
target_include_directories(bentley-physics-tool PRIVATE "${CANE_ROOT}/File Extractor/hackpack" "${CANE_ROOT}/Libraries/include"
                           "${CANE_ROOT}/platform" "${CANE_ROOT}/Libraries/libchdr/deps/lzma-26.02/include")
target_link_libraries(bentley-physics-tool PRIVATE bentley_physics_hkx ape-common)
