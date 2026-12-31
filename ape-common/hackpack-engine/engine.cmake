# The Hackpack's engine layer (moved here from Bentley-Release/ on 2026-12-01): ape/ (the engine core), game/ (the
# game application, front end, GUI, minigame host and the Hackpack's minigames the front end runs), ui/ (the GUI
# adapters), middleware/ (the fenced Havok / SCREAM interfaces), world/ and agl/ (the Agl render layer's level glue).
# Shared by Bentley's Hackpack (Bentley-Release: main.cpp and its dev tools) and Sly 4 (its hacking missions,
# ape-common/minigames/hackpack_guest.h). Desktops build it as the static library hackpack-engine (CMakeLists.txt
# here); Android / iOS / Switch compile its sources into Bentley-Release's single target.
# The engine's documentation stays with the Hackpack: Bentley-Release/notes/ (ENGINE.md, RENDER.md, GUI.md ...); a
# "notes/X.md" in these sources means that folder.
#   hackpack_engine_sources        the engine's sources (the Agl glue only with ape-agl)
#   hackpack_engine_setup(target [SOURCES])
#       the include paths, definitions, options and libraries the engine's sources (and code including its headers:
#       Bentley-Release's main.cpp) compile with; SOURCES: this target compiles the engine's sources (adds the shared
#       minigames and the platform sources they need)
set(hackpack_engine_dir "${CMAKE_CURRENT_LIST_DIR}")
get_filename_component(hackpack_engine_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(GLOB hackpack_engine_sources CONFIGURE_DEPENDS
     "${hackpack_engine_dir}/ape/*.cpp"
     "${hackpack_engine_dir}/game/*.cpp"
     "${hackpack_engine_dir}/ui/*.cpp"
     "${hackpack_engine_dir}/middleware/*.cpp")
if(TARGET ape-agl)
  file(GLOB hackpack_engine_agl CONFIGURE_DEPENDS "${hackpack_engine_dir}/world/*.cpp" "${hackpack_engine_dir}/agl/*.cpp")
  list(APPEND hackpack_engine_sources ${hackpack_engine_agl})
endif()

if(NOT TARGET glfw)
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  if(NOT FETCHCONTENT_SOURCE_DIR_GLFW AND EXISTS "$ENV{HOME}/Documents/tools/projectcane-deps/glfw-3.4/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_GLFW "$ENV{HOME}/Documents/tools/projectcane-deps/glfw-3.4")
  endif()
  FetchContent_Declare(glfw URL https://codeload.github.com/glfw/glfw/tar.gz/refs/tags/3.4 URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01)
  FetchContent_MakeAvailable(glfw)
endif()
find_package(Threads REQUIRED)
if(NOT CANE_IOS AND NOT NINTENDO_SWITCH AND NOT TARGET SDL2::SDL2)
  find_package(SDL2 2.24 CONFIG QUIET)
endif()
include("${hackpack_engine_root}/ape-common/minigames/minigames.cmake")

function(hackpack_engine_setup target)
  set(root "${hackpack_engine_root}")
  if(TARGET ape-agl)
    target_link_libraries(${target} PRIVATE ape-world)
    target_include_directories(${target} PRIVATE "${root}/File Extractor" "${root}/Libraries/libchdr/deps/lzma-26.02/include")
    target_compile_definitions(${target} PRIVATE BENTLEY_AGL=1)
  endif()
  target_include_directories(${target} PRIVATE "${hackpack_engine_dir}" "${root}/Libraries/include" "${root}/platform"
    "${hackpack_engine_dir}/game")
  if("SOURCES" IN_LIST ARGN)
    # the shared minigames (ape-common/minigames: System Cracker, the arcade) against game/minigame_host.h
    ape_add_minigames(${target})
    if(WIN32)
      # OpenGL frames through DXGI flip-model presentation, as Sly 2 / Sly 3 (platform/gl_context.h cane::gl::dxgi)
      target_sources(${target} PRIVATE "${root}/platform/win32/gl_present_dxgi.cpp")
    endif()
  endif()
  # SoundMgr and its mixer live in ape-common/audio (Bentley-Release/notes/AUDIO.md)
  if(TARGET ape-audio)
    target_link_libraries(${target} PRIVATE ape-audio)
    target_compile_definitions(${target} PRIVATE BENTLEY_AUDIO=1)
  endif()
  # physics: the shared rigid-body library (ape-common/physics/, Bentley-Release/notes/PHYSICS.md) for the minigames,
  # loaded from the install's native records (bphys_native.h)
  if(TARGET ape-physics-native)
    target_link_libraries(${target} PRIVATE ape-physics-native)
    target_compile_definitions(${target} PRIVATE BENTLEY_PHYSICS=1)
  endif()
  target_compile_definitions(${target} PRIVATE GLFW_INCLUDE_NONE _CRT_SECURE_NO_WARNINGS)
  if(APPLE)
    target_link_libraries(${target} PRIVATE "-framework CoreFoundation")
  endif()
  # Windows (Bentley-Release/notes/WINDOWS.md): <windows.h> first in every file, without its near / far macros
  # (win_compat.h)
  if(WIN32)
    if(MSVC)
      target_compile_options(${target} PRIVATE "/FI${hackpack_engine_dir}/win_compat.h")
    else()
      target_compile_options(${target} PRIVATE -include "${hackpack_engine_dir}/win_compat.h")
    endif()
    target_link_libraries(${target} PRIVATE winmm)   # (platform/frame_pacer.h's timeBeginPeriod)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /W3)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  target_link_libraries(${target} PRIVATE ape-gui ape-common ape-trophies glfw Threads::Threads ${CMAKE_DL_LIBS})
  if(TARGET cane_shadownet)
    target_link_libraries(${target} PRIVATE cane_shadownet)   # (ShadowNet: game/cloud.cpp, shadownet/)
  endif()
  # Nintendo uses the console's GLFW gamepad adapter.
  if(CANE_IOS)
    target_link_libraries(${target} PRIVATE cane_platform cane_sdl)
    target_compile_definitions(${target} PRIVATE BENTLEY_SDL2=1)
  elseif(NOT NINTENDO_SWITCH AND TARGET SDL2::SDL2)
    target_link_libraries(${target} PRIVATE SDL2::SDL2)
    target_compile_definitions(${target} PRIVATE BENTLEY_SDL2=1 SDL_MAIN_HANDLED)
  endif()
endfunction()
