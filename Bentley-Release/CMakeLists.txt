# Bentley-Release: Bentley's Hackpack as a native port (in development; notes/ENGINE.md). Built from the top-level
# CMake with CANE_BUILD_BENTLEY=ON (off by default). Linux first; the code keeps to portable APIs.
# Sources here: main.cpp and the Hackpack's own dev tools / self-tests; the engine layer is in ape-common/hackpack-engine/.
# The controller prompt atlases (cane_prompts) are linked by cmake/prompts.cmake when they are built.
cmake_minimum_required(VERSION 3.20)
project(BentleyRelease CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(CANE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# The engine layer (ape/, game/, ui/, middleware/, world/, agl/ glue) is shared with Sly 4 and lives in
# ape-common/hackpack-engine/ (engine.cmake: its sources and settings). On desktops it is the library hackpack-engine
# and Bentley-Release is main.cpp + the Hackpack's own dev tools and self-tests linking it; Android / iOS / Switch
# compile everything into their single target.
include("${CANE_ROOT}/ape-common/hackpack-engine/engine.cmake")
set(bentley_own "${CMAKE_CURRENT_SOURCE_DIR}/selftest.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/ui/gui_selftest.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/game/devtools.cpp")
if(TARGET ape-agl)
  # (the render layer's viewer mode and the load / Havok benches: notes/RENDER.md "Viewer", notes/ENGINE.md)
  list(APPEND bentley_own "${CMAKE_CURRENT_SOURCE_DIR}/agl/viewer.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/world/havok_bench.cpp"
       "${CMAKE_CURRENT_SOURCE_DIR}/world/load_bench.cpp")
  set(bentley_main "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
  if(ANDROID)
    # (cmake/android.cmake) a JNI library, as Sly 1 / 2 / 3: the game activity calls SDL_main
    # (platform/android/native_entry.cpp), which runs main.cpp's main under another name (notes/ANDROID.md)
    add_library(Bentley-Release SHARED ${bentley_main} ${bentley_own} ${hackpack_engine_sources} "${CANE_ROOT}/platform/android/native_entry.cpp")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" PROPERTIES COMPILE_DEFINITIONS main=cane_bentley_main)
    target_compile_definitions(Bentley-Release PRIVATE CANE_ANDROID_GAME_ENTRY CANE_ANDROID_GAME_MAIN=cane_bentley_main)
    hackpack_engine_setup(Bentley-Release SOURCES)
  elseif(CANE_IOS)
    add_library(Bentley-Release SHARED ${bentley_main} ${bentley_own} ${hackpack_engine_sources})
    hackpack_engine_setup(Bentley-Release SOURCES)
    cane_ios_program(Bentley-Release "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" cane_bentley_main game)
  elseif(NINTENDO_SWITCH)
    add_library(Bentley-Release STATIC ${bentley_main} ${bentley_own} ${hackpack_engine_sources})
    hackpack_engine_setup(Bentley-Release SOURCES)
  else()
    # the engine library Sly4-Release links too (its hacking missions: ape-common/minigames/hackpack_guest.h)
    if(NOT TARGET hackpack-engine)
      add_subdirectory("${CANE_ROOT}/ape-common/hackpack-engine" "${CMAKE_BINARY_DIR}/hackpack-engine")
    endif()
    add_executable(Bentley-Release ${bentley_main} ${bentley_own})
    target_link_libraries(Bentley-Release PRIVATE hackpack-engine)
    hackpack_engine_setup(Bentley-Release)
  endif()
else()
  add_executable(Bentley-Release "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" ${bentley_own} ${hackpack_engine_sources}
    "${CANE_ROOT}/Libraries/glad/glad.c")
  hackpack_engine_setup(Bentley-Release SOURCES)
endif()
