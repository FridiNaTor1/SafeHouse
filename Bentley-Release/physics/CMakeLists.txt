# Bentley's Hackpack physics (notes/PHYSICS.md): our own rigid-body library, built to behave like the Havok 2011.3 the
# game uses. Added from the top-level CMakeLists with CANE_BUILD_BENTLEY=ON. The engine links `bentley_physics`; the
# HKX loader (`bentley_physics_hkx`) reads the game's physics files through File Extractor/hackpack/hp_havok.h.
cmake_minimum_required(VERSION 3.20)
get_filename_component(CANE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

add_library(bentley_physics STATIC bphys_shapes.cpp bphys_collide.cpp bphys_world.cpp)
target_include_directories(bentley_physics PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bentley_physics PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(bentley_physics PRIVATE /W3)
else()
  target_compile_options(bentley_physics PRIVATE -Wall -Wextra)
endif()

# the install's native physics records (hp_hknative.h, install codec 7) -> bodies: the game's path (no Havok parsing)
add_library(bentley_physics_native STATIC bphys_native.cpp)
target_include_directories(bentley_physics_native PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CANE_ROOT}/File Extractor/hackpack"
                           "${CANE_ROOT}/Libraries/libchdr/deps/lzma-26.02/include" "${CANE_ROOT}/Libraries/include" "${CANE_ROOT}/platform")
target_link_libraries(bentley_physics_native PUBLIC bentley_physics)
# the game's .hkx physics files -> bodies through hp_havok.h's generic reader (header-only): the developer tools
add_library(bentley_physics_hkx STATIC bphys_hkx.cpp)
target_include_directories(bentley_physics_hkx PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" PRIVATE "${CANE_ROOT}/File Extractor/hackpack" "${CANE_ROOT}/Libraries/libchdr/deps/lzma-26.02/include"
                           "${CANE_ROOT}/Libraries/include" "${CANE_ROOT}/platform")
target_link_libraries(bentley_physics_hkx PUBLIC bentley_physics_native)

if(BUILD_TESTING)
  # synthetic scenes only (no game data)
  add_executable(bentley-physics-tests tests/bphys_tests.cpp)
  target_link_libraries(bentley-physics-tests PRIVATE bentley_physics)
  add_test(NAME bentley-physics COMMAND bentley-physics-tests)
endif()

# dev tool: census of the game's physics data, level loading, RPCS3 replay comparisons (needs the extracted data)
add_executable(bentley-physics-tool tools/bphys_tool.cpp)
target_include_directories(bentley-physics-tool PRIVATE "${CANE_ROOT}/File Extractor/hackpack" "${CANE_ROOT}/Libraries/include"
                           "${CANE_ROOT}/platform" "${CANE_ROOT}/Libraries/libchdr/deps/lzma-26.02/include")
target_link_libraries(bentley-physics-tool PRIVATE bentley_physics_hkx cane_chd)
