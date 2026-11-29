# Bentley-Release: Bentley's Hackpack as a native port (in development; notes/ENGINE.md). Built from the top-level
# CMake with CANE_BUILD_BENTLEY=ON (off by default). Linux first; the code keeps to portable APIs.
# The engine's sources: main, ape/ (engine core), game/, ui/ (the GUI system), middleware/ (the fenced Havok / SCREAM
# interfaces). The controller prompt atlases (cane_prompts) are linked by cmake/prompts.cmake when they are built.
# agl/ (the render layer) and shaders/ are hp-render's (cmake/bentley_agl.cmake on its branch): not globbed here.
cmake_minimum_required(VERSION 3.20)
project(BentleyRelease CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(CANE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

file(GLOB bentley_sources CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/ape/*.cpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/game/*.cpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/ui/*.cpp"
     "${CMAKE_CURRENT_SOURCE_DIR}/middleware/*.cpp")
# the render layer (cmake/bentley_agl.cmake: agl/, shaders/, the shared cane renderer; it brings glad through cane_ui)
if(TARGET bentley_agl)
  file(GLOB bentley_agl_glue CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/agl/ape_*.cpp"
       "${CMAKE_CURRENT_SOURCE_DIR}/world/*.cpp")   # the world (notes/WORLD.md) draws through agl
  if(ANDROID)
    # (cmake/android.cmake) a JNI library, as Sly 1 / 2 / 3: the game activity calls SDL_main
    # (platform/android/native_entry.cpp), which runs main.cpp's main under another name (notes/ANDROID.md)
    add_library(Bentley-Release SHARED ${bentley_sources} ${bentley_agl_glue} "${CANE_ROOT}/platform/android/native_entry.cpp")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" PROPERTIES COMPILE_DEFINITIONS main=cane_bentley_main)
    target_compile_definitions(Bentley-Release PRIVATE CANE_ANDROID_GAME_ENTRY CANE_ANDROID_GAME_MAIN=cane_bentley_main)
  elseif(CANE_IOS)
    add_library(Bentley-Release SHARED ${bentley_sources} ${bentley_agl_glue})
    cane_ios_program(Bentley-Release "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" cane_bentley_main game)
  elseif(NINTENDO_SWITCH)
    add_library(Bentley-Release STATIC ${bentley_sources} ${bentley_agl_glue})
  else()
    add_executable(Bentley-Release ${bentley_sources} ${bentley_agl_glue})
  endif()
  target_link_libraries(Bentley-Release PRIVATE bentley_agl)
  target_compile_definitions(Bentley-Release PRIVATE BENTLEY_AGL=1)
else()
  add_executable(Bentley-Release ${bentley_sources} "${CANE_ROOT}/Libraries/glad/glad.c")
endif()
target_include_directories(Bentley-Release PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CANE_ROOT}/Libraries/include" "${CANE_ROOT}/platform")
# sound: our SCREAM and the SoundMgr facade (audio/, notes/AUDIO.md); middleware/sound.cpp forwards to it
if(TARGET bentley_audio)
  target_link_libraries(Bentley-Release PRIVATE bentley_audio)
  target_compile_definitions(Bentley-Release PRIVATE BENTLEY_AUDIO=1)
endif()
# physics: our Havok-matched rigid bodies (physics/, notes/PHYSICS.md) for the minigames (System Cracker's walls,
# triggers, ship and enemies: game/sc_*.cpp), loaded from the install's native records (bphys_native.h)
if(TARGET bentley_physics_native)
  target_link_libraries(Bentley-Release PRIVATE bentley_physics_native)
  target_compile_definitions(Bentley-Release PRIVATE BENTLEY_PHYSICS=1)
endif()
target_compile_definitions(Bentley-Release PRIVATE GLFW_INCLUDE_NONE _CRT_SECURE_NO_WARNINGS)
if(APPLE)
  target_link_libraries(Bentley-Release PRIVATE "-framework CoreFoundation")
endif()
# Windows (notes/WINDOWS.md): <windows.h> first in every file, without its near / far macros (win_compat.h); the
# UTF-8 code page manifest, icon and version resource come from the top-level CMakeLists.txt (cane_windows_resources)
if(WIN32)
  if(MSVC)
    target_compile_options(Bentley-Release PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/win_compat.h")
  else()
    target_compile_options(Bentley-Release PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/win_compat.h")
  endif()
  target_link_libraries(Bentley-Release PRIVATE winmm)   # (platform/frame_pacer.h's timeBeginPeriod)
  # OpenGL frames through DXGI flip-model presentation, as Sly 2 / Sly 3 (platform/gl_context.h cane::gl::dxgi)
  target_sources(Bentley-Release PRIVATE "${CANE_ROOT}/platform/win32/gl_present_dxgi.cpp")
endif()
if(MSVC)
  target_compile_options(Bentley-Release PRIVATE /W3)
else()
  target_compile_options(Bentley-Release PRIVATE -Wall -Wextra -Wno-unused-parameter)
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
target_link_libraries(Bentley-Release PRIVATE glfw Threads::Threads ${CMAKE_DL_LIBS})

# Nintendo uses the console's GLFW gamepad adapter.
if(CANE_IOS)
  target_link_libraries(Bentley-Release PRIVATE cane_platform cane_sdl)
  target_compile_definitions(Bentley-Release PRIVATE BENTLEY_SDL2=1)
elseif(NOT NINTENDO_SWITCH)
  if(NOT TARGET SDL2::SDL2)
    find_package(SDL2 2.24 CONFIG QUIET)
  endif()
  if(TARGET SDL2::SDL2)
    target_link_libraries(Bentley-Release PRIVATE SDL2::SDL2)
    target_compile_definitions(Bentley-Release PRIVATE BENTLEY_SDL2=1 SDL_MAIN_HANDLED)
  endif()
endif()
