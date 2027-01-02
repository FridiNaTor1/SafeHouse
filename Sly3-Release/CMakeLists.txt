# Sly3-Release: Sly 3 as a native source port, a fresh fork of Sly2-Release (2026-11-05). Every Sly 3 number lives in game/ (game/sly3.h). Built standalone or from the top-level CMake (CANE_BUILD_SLY3).
cmake_minimum_required(VERSION 3.20)
project(Sly3Release CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(CANE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

file(GLOB sly3n_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/game/*.cpp")
set(slyforge_editor_entry "${CMAKE_CURRENT_SOURCE_DIR}/slyforge_editor_module.cpp")
list(REMOVE_ITEM sly3n_sources "${slyforge_editor_entry}" "${CMAKE_CURRENT_SOURCE_DIR}/modlua_sandbox.cpp")   # (cmake/sly3-lua.cmake)
# (platform/render: the renderer pieces Sly 2 and Sly 3 share, built against each game's own headers: FSR 1, texture mods)
list(APPEND sly3n_sources "${CANE_ROOT}/platform/render/fsr.cpp" "${CANE_ROOT}/platform/render/texmod.cpp" "${CANE_ROOT}/platform/render/gl_vertex_storage.cpp")

option(SLY3_HOLLAND_REPLAY "Include the optional two-seat PAL Hackathon test driver" OFF)
if(SLY3_HOLLAND_REPLAY)
  set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/hackgame3.cpp" APPEND PROPERTY COMPILE_DEFINITIONS SLY3_HOLLAND_REPLAY)
endif()

# (test build: the files' static constructors in reverse order, as MinGW runs them on Windows: its CRT walks the .ctors
# list backwards. A Linux run of it shows a Windows-only static initialization order dependency; PACKAGING.md section 7)
option(SLY3_REVERSE_INIT_ORDER "Link Sly3-Release's sources in reverse order (init-order test build)" OFF)
if(SLY3_REVERSE_INIT_ORDER)
  list(SORT sly3n_sources)
  list(REVERSE sly3n_sources)
endif()
if(ANDROID)
  # (cmake/android.cmake) a JNI library, as Sly 2's: the game activity calls SDL_main (platform/android/native_entry.cpp),
  # which runs main.cpp's main under another name; the tool service runs the same entry for --convert and the
  # other tools. The activity loads libSly3-Release.so for the game "Sly3-Release" (GameActivity.java).
  add_library(Sly3-Release SHARED ${sly3n_sources} "${CANE_ROOT}/platform/android/native_entry.cpp")
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" PROPERTIES COMPILE_DEFINITIONS main=cane_sly3_main)
  target_compile_definitions(Sly3-Release PRIVATE CANE_ANDROID_GAME_ENTRY CANE_ANDROID_GAME_MAIN=cane_sly3_main)
  target_compile_options(Sly3-Release PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CANE_ROOT}/platform/android/sly_android_compat.h>"
                         -Wno-error=format-security)
elseif(CANE_IOS)
  # (cmake/ios.cmake) Sly3Release.framework, as Sly 2's: the app's bridge runs main.cpp's main under another name in the
  # app's own process (platform/ios/program_entry.cpp, ios_app.mm), the game on the main thread, the tools on a worker
  add_library(Sly3-Release SHARED ${sly3n_sources} "${CANE_ROOT}/platform/ios/program_entry.cpp")
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" PROPERTIES COMPILE_DEFINITIONS main=cane_sly3_main)
  target_compile_definitions(Sly3-Release PRIVATE CANE_IOS_ENTRY=cane_sly3_main "CANE_IOS_ROLE=\"game\"")
  target_link_libraries(Sly3-Release PRIVATE cane_platform)
else()
  add_executable(Sly3-Release ${sly3n_sources})
endif()
target_include_directories(Sly3-Release PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CANE_ROOT}/Libraries/include" "${CANE_ROOT}/platform"
                           "${CANE_ROOT}/platform/render"
                           "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(Sly3-Release PRIVATE _CRT_SECURE_NO_WARNINGS "CANE_TEXMOD_CACHE_GAME=\"sly3\"")
option(SLY3_SDK_EDITOR_MODULE "Build the in-process SlyForge Windows Map Editor module" OFF)
# Desktop and physical iOS game builds can ship the metered host. Android and
# Switch set their defaults in sly3-mobile.cmake. Each mod still needs approval.
include("${CANE_ROOT}/cmake/sly3-guest-platform.cmake")
set(sly3_guest_default OFF)
if((SLY3_GUEST_PLATFORM STREQUAL "windows" OR SLY3_GUEST_PLATFORM STREQUAL "darwin" OR
    SLY3_GUEST_PLATFORM STREQUAL "linux")
   AND NOT SLY3_SDK_EDITOR_MODULE)
  set(sly3_guest_default ON)
endif()
include(CMakeDependentOption)
option(SLY_RUNTIME "Build the Sly 3 native service host" ${sly3_guest_default})
cmake_dependent_option(SLY_RUNTIME_WASM "Build the metered WAMR adapter for Sly 3" ${sly3_guest_default} "SLY_RUNTIME" OFF)
cmake_dependent_option(SLY_RUNTIME_BEHAVIOR "Enable scoped guest behavior and approved v3 libraries" ${sly3_guest_default} "SLY_RUNTIME_WASM" OFF)
if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  # A disabled dependency can retain an earlier ON in the cache. The launcher's
  # review path and bundled sample must follow the game's effective setting.
  set(SLY_RUNTIME_BEHAVIOR "${SLY_RUNTIME_BEHAVIOR}" PARENT_SCOPE)
endif()
# Classic builds have no WASM ability host. Avoid caching their compatibility
# default so switching an existing build to behavior.2 excludes Alpha flight.
if(SLY_RUNTIME_BEHAVIOR)
  option(SLY_LEGACY_GADGETS "Also support Alpha data-only and behavior.1 gadgets" OFF)
endif()
if(DEFINED SLY_LEGACY_GADGETS)
  set_property(SOURCE gadget.cpp modgadget.cpp shop.cpp APPEND PROPERTY
               COMPILE_DEFINITIONS SLY_LEGACY_GADGETS=$<BOOL:${SLY_LEGACY_GADGETS}>)
endif()
message(STATUS "Sly 3: runtime=${SLY_RUNTIME}, WASM=${SLY_RUNTIME_WASM}, guest behavior=${SLY_RUNTIME_BEHAVIOR}")
if(SLY_RUNTIME_BEHAVIOR)
  message(STATUS "Sly 3: legacy gadgets=${SLY_LEGACY_GADGETS}")
endif()
if(SLY_RUNTIME)
  if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
  endif()
  add_subdirectory(runtime)
  target_link_libraries(Sly3-Release PRIVATE sly3_runtime)
  target_sources(Sly3-Release PRIVATE runtime/game_host.cpp)
  # Scope the flags to the adapters so changing the host does not rebuild the whole game.
  set_property(SOURCE game.cpp modlua.cpp modloader.cpp runtime/game_host.cpp APPEND PROPERTY COMPILE_DEFINITIONS SLY_RUNTIME=1)
  if(SLY_RUNTIME_WASM)
    set_property(SOURCE main.cpp game.cpp modlua.cpp modloader.cpp runtime/game_host.cpp APPEND PROPERTY COMPILE_DEFINITIONS SLY_RUNTIME_WASM=1)
  endif()
  if(SLY_RUNTIME_BEHAVIOR)
    include("${CMAKE_CURRENT_SOURCE_DIR}/runtime/command_sources.cmake")
    target_sources(Sly3-Release PRIVATE ${sly3_command_sources})
    set(sly3_behavior_sources ${sly3_command_sources} po.cpp cheat.cpp frontend.cpp game/task3.cpp hudwidget.cpp screenrt.cpp render.cpp emitter.cpp gl.cpp modcharacter3.cpp cmworld.cpp cplcy.cpp gadget.cpp gadget_attachment.cpp game/rccar3.cpp game/ship3.cpp mod_vehicle_appearance.cpp
        damage.cpp jump.cpp water.cpp
        mod_vehicle_driver.cpp mod_vehicle_feedback.cpp mod_vehicle_headlights.cpp mod_vehicle_menu.cpp
        mod_vehicle_ragdoll.cpp
        mod_vehicle_scale.cpp vehicle_host.cpp mod_test_object.cpp mod_test_world.cpp mod_test_world_floor.cpp mod_test_water.cpp
        mod_test_objects.cpp mod_test_inventory.cpp pcinput.cpp hudwidget.cpp)
    set_property(SOURCE main.cpp disc.cpp game.cpp mark.cpp debugmenu.cpp menu.cpp modlua.cpp modgadget.cpp shop.cpp modloader.cpp runtime/game_host.cpp ${sly3_behavior_sources}
                 APPEND PROPERTY COMPILE_DEFINITIONS SLY_RUNTIME_BEHAVIOR=1)
  endif()
endif()
# Development data: the checkout's build/ folder (the reference's RAM maps, the test memory card), used only by the
# developer options (--loadmaps, the development card's fallback save). A git worktree uses its main checkout's, so
# every working copy reads the same data. SLY2N_DEV_ROOT overrides it.
if(NOT SLY2N_DEV_ROOT)
  set(SLY2N_DEV_ROOT "${CANE_ROOT}")
  find_package(Git QUIET)
  if(GIT_EXECUTABLE)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --path-format=absolute --git-common-dir
                    WORKING_DIRECTORY "${CANE_ROOT}" OUTPUT_VARIABLE sly2n_git_common RESULT_VARIABLE sly2n_git_result
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(sly2n_git_result EQUAL 0 AND IS_DIRECTORY "${sly2n_git_common}")
      get_filename_component(SLY2N_DEV_ROOT "${sly2n_git_common}" DIRECTORY)
    endif()
  endif()
endif()
target_compile_definitions(Sly3-Release PRIVATE "SLY2N_DEV_ROOT=\"${SLY2N_DEV_ROOT}\"")

# Statically link the interpreter used by opt-in Sly 3 script packages.
include("${CANE_ROOT}/cmake/sly3-lua.cmake")
target_link_libraries(Sly3-Release PRIVATE cane_sly3_lua)
if(BUILD_TESTING)
  add_executable(sly3_lua_tests tests/lua_sandbox_test.cpp)
  target_compile_features(sly3_lua_tests PRIVATE cxx_std_20)
  target_include_directories(sly3_lua_tests PRIVATE "${cane_lua_SOURCE_DIR}/src")
  target_link_libraries(sly3_lua_tests PRIVATE cane_sly3_lua)
  add_test(NAME sly3-lua-sandbox COMMAND sly3_lua_tests)
  set_tests_properties(sly3-lua-sandbox PROPERTIES TIMEOUT 60)
endif()
# The debug menu's title line (debugmenu.cpp): the release version (SAFEHOUSE_VERSION, the one the launcher shows; CI
# passes it) and the checkout's short git hash, regenerated at every build (cmake/sly2-version.cmake).
file(STRINGS "${CANE_ROOT}/CMakeLists.txt" sly2n_project_line REGEX "^project\\(ProjectCane VERSION")
string(REGEX MATCH "VERSION ([0-9.]+)" sly2n_version_match "${sly2n_project_line}")
set(SLY2N_PORT_VERSION "${CMAKE_MATCH_1}")
if(NOT SLY2N_PORT_VERSION)
  set(SLY2N_PORT_VERSION "0.0.0")
endif()
# (a hash from outside the checkout, e.g. the packaging container's: -DCANE_GIT_HASH=<hash>, or the environment
# variable CANE_GIT_HASH at build time; empty: git)
set(CANE_GIT_HASH "" CACHE STRING "The git hash for the Sly 2 port's version string (empty: ask git)")
add_custom_target(sly3_version
  COMMAND ${CMAKE_COMMAND} -DROOT=${CANE_ROOT} -DVERSION=${SLY2N_PORT_VERSION} -DRELEASE=${SAFEHOUSE_VERSION} -DHASH=${CANE_GIT_HASH}
          -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/generated/sly2_version.h -P ${CANE_ROOT}/cmake/sly2-version.cmake
  BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/sly2_version.h" VERBATIM)
add_dependencies(Sly3-Release sly3_version)
if(NOT MSVC)
  target_compile_options(Sly3-Release PRIVATE -fno-strict-aliasing -Wno-invalid-offsetof -ffp-contract=off)
endif()

# Renderer: GLFW window + OpenGL 4.3+ (glad from Sly1-Release), shaders embedded like Sly1-Release's.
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
target_sources(Sly3-Release PRIVATE "${CANE_ROOT}/Libraries/glad/glad.c")
# miniz (MIT; Libraries/miniz): inflate for the PS3 HD import's .zip sources (platform/ps3disc.h, ps3hd.cpp)
target_sources(Sly3-Release PRIVATE "${CANE_ROOT}/Libraries/miniz/miniz.c")
target_include_directories(Sly3-Release PRIVATE "${CANE_ROOT}/Libraries/miniz")
# LZ4 1.10.0 (BSD 2-Clause; Libraries/lz4): the texture cache's records (platform/texture_cache.h, texmod.cpp)
target_sources(Sly3-Release PRIVATE "${CANE_ROOT}/Libraries/lz4/lz4.c" "${CANE_ROOT}/Libraries/lz4/lz4hc.c")
target_include_directories(Sly3-Release PRIVATE "${CANE_ROOT}/Libraries/lz4")
target_link_libraries(Sly3-Release PRIVATE glfw ${CMAKE_DL_LIBS})
target_compile_definitions(Sly3-Release PRIVATE GLFW_INCLUDE_NONE)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(GLOB sly2n_shaders CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.vert" "${CMAKE_CURRENT_SOURCE_DIR}/*.frag" "${CMAKE_CURRENT_SOURCE_DIR}/*.geom")
# (and Sly 2's programs the shared renderer pieces draw with: platform/render/fsr.cpp's FSR 1 passes)
set(sly3n_shared_shaders "${CANE_ROOT}/Sly2-Release/vrfull.vert" "${CANE_ROOT}/Sly2-Release/fsreasu.frag" "${CANE_ROOT}/Sly2-Release/fsrrcas.frag")
string(REPLACE ";" "|" sly3n_shared_shaders_arg "${sly3n_shared_shaders}")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_shaders.h"
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR} "-DEXTRA=${sly3n_shared_shaders_arg}" -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_shaders.h -P ${CANE_ROOT}/cmake/embed-shaders.cmake
  DEPENDS ${sly2n_shaders} ${sly3n_shared_shaders} ${CANE_ROOT}/cmake/embed-shaders.cmake VERBATIM)
target_sources(Sly3-Release PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_shaders.h")
# Vulkan renderer (platform/vulkan: the game's GL calls on Vulkan, chosen at run time, OpenGL the fallback; notes/
# VULKAN_2026-11-10.md): Linux, Windows and Android (as Sly 2's: OpenGL / GLES the fallback). The programs are compiled to SPIR-V at build time (cmake/vulkan_shaders.py,
# glslangValidator); without glslangValidator or Python the game builds without it (OpenGL only).
if(WIN32 OR ANDROID OR (UNIX AND NOT APPLE))
  set(sly3n_vulkan_default ON)
else()
  set(sly3n_vulkan_default OFF)
endif()
option(SLY3_VULKAN "Sly 3's Vulkan renderer (needs glslangValidator and Python 3 at build time)" ${sly3n_vulkan_default})
if(ANDROID)
  set(SLY3_ANDROID_SHADERC OFF CACHE INTERNAL "Sly 3 links the Android NDK shader compiler")
endif()
if(SLY3_VULKAN)
  find_program(SLY3N_GLSLANG NAMES glslangValidator glslang)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(SLY3N_GLSLANG AND Python3_Interpreter_FOUND)
    file(GLOB sly3n_vk_native_shaders CONFIGURE_DEPENDS "${CANE_ROOT}/platform/vulkan/shaders/*")
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/vk_shaders.cpp"
      COMMAND ${Python3_EXECUTABLE} ${CANE_ROOT}/cmake/vulkan_shaders.py --source ${CANE_ROOT} --output ${CMAKE_CURRENT_BINARY_DIR}/generated
              --glslang ${SLY3N_GLSLANG} --game Sly3-Release
      DEPENDS ${sly2n_shaders} ${sly3n_vk_native_shaders} mod_atmosphere.h mod_surface_water.h
              ${CANE_ROOT}/cmake/vulkan_shaders.py ${CANE_ROOT}/cmake/switch_shaders.py VERBATIM)
    target_sources(Sly3-Release PRIVATE "${CANE_ROOT}/platform/vulkan/gl_vulkan.cpp" "${CANE_ROOT}/platform/vulkan/vk_loader.cpp" "${CANE_ROOT}/platform/vulkan/vk_compat.cpp"
                   "${CMAKE_CURRENT_BINARY_DIR}/generated/vk_shaders.cpp")
    target_include_directories(Sly3-Release PRIVATE "${CANE_ROOT}/platform/vulkan")
    target_compile_definitions(Sly3-Release PRIVATE CANE_VULKAN=1)
    if(ANDROID AND SLY_RUNTIME_BEHAVIOR)
      # Host glslang builds the fixed shader table. Approved user effects need
      # an on-device compiler with the game's ABI and shared C++ runtime.
      set(shaderc_archive "${CANE_ANDROID_DEPENDENCY_ROOT}/lib/libshaderc_combined.a")
      if(NOT EXISTS "${shaderc_archive}" OR NOT EXISTS "${CANE_ANDROID_DEPENDENCY_ROOT}/include/shaderc/shaderc.h")
        message(FATAL_ERROR "Run scripts/android/bootstrap-dependencies.py --abi ${ANDROID_ABI} to build the NDK shader compiler")
      endif()
      target_include_directories(Sly3-Release PRIVATE "${CANE_ANDROID_DEPENDENCY_ROOT}/include")
      target_link_libraries(Sly3-Release PRIVATE "${shaderc_archive}" log)
      target_link_options(Sly3-Release PRIVATE "LINKER:--exclude-libs,libshaderc_combined.a")
      target_compile_definitions(Sly3-Release PRIVATE SLY3_ANDROID_SHADERC=1)
      set(SLY3_ANDROID_SHADERC ON CACHE INTERNAL "Sly 3 links the Android NDK shader compiler")
      message(STATUS "Sly 3: Android Vulkan shader packs enabled with static shaderc (${ANDROID_ABI})")
    endif()
    message(STATUS "Sly 3: Vulkan renderer on (${SLY3N_GLSLANG})")
  else()
    message(WARNING "Sly 3: no glslangValidator or Python 3: built without the Vulkan renderer (OpenGL only)")
  endif()
endif()

# QoL (qolview.cpp): the launcher's high-quality Sly 2 logo, embedded (it replaces the front end's logo texture)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/sly2n_logo.h"
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CANE_ROOT}/launcher/assets/games/sly3-logo.png -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/generated/sly2n_logo.h -DSYMBOL=sly2n_logo_png -P ${CANE_ROOT}/cmake/embed-image.cmake
  DEPENDS ${CANE_ROOT}/launcher/assets/games/sly3-logo.png ${CANE_ROOT}/cmake/embed-image.cmake VERBATIM)
target_sources(Sly3-Release PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/sly2n_logo.h")

# Sound and movies (sound.cpp, snd989.cpp, spiop.cpp, fmv.cpp): FAudio (XAudio2 on SDL2, as Sly1-Release on Linux),
# FFmpeg's MPEG-2 decoder for the PSS movies, SDL2 for the stand-alone movie window (--play-movie).
if(ANDROID)
  target_link_libraries(Sly3-Release PRIVATE cane_android_ffmpeg)
elseif(WIN32)
  if(NOT CANE_FFMPEG_ROOT)
    set(CANE_FFMPEG_ROOT "${CANE_ROOT}/Libraries/ffmpeg/ffmpeg-master-latest-win64-lgpl-shared")
  endif()
  target_include_directories(Sly3-Release PRIVATE "${CANE_FFMPEG_ROOT}/include")
  target_link_directories(Sly3-Release PRIVATE "${CANE_FFMPEG_ROOT}/lib")
  target_link_libraries(Sly3-Release PRIVATE avcodec avutil swscale winmm cfgmgr32 ole32)
else()
  include("${CANE_ROOT}/cmake/ffmpeg.cmake")
  cane_link_ffmpeg(Sly3-Release avcodec avutil swscale)
endif()
if(APPLE)
  target_link_libraries(Sly3-Release PRIVATE cane_gl_metal)
endif()
if(NOT TARGET SDL2::SDL2)
  find_package(SDL2 2.24 CONFIG QUIET)
endif()
if(NOT TARGET FAudio-shared AND NOT TARGET FAudio-static)
  include(FetchContent)
  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
  endif()
  set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
  # Offline: -DFETCHCONTENT_SOURCE_DIR_FAUDIO=<FAudio-25.02 sources> (the dev machine's copy is found by itself).
  if(NOT FETCHCONTENT_SOURCE_DIR_FAUDIO AND EXISTS "$ENV{HOME}/Documents/tools/projectcane-deps/FAudio-25.02/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_FAUDIO "$ENV{HOME}/Documents/tools/projectcane-deps/FAudio-25.02")
  endif()
  FetchContent_Declare(faudio URL https://codeload.github.com/FNA-XNA/FAudio/tar.gz/refs/tags/25.02
                       URL_HASH SHA256=eab667d231e5036b0e5c3c6f89fb4ea792284493d46161bc056a88a6dadc2683)
  FetchContent_MakeAvailable(faudio)
endif()
if(TARGET FAudio-shared)
  target_link_libraries(Sly3-Release PRIVATE FAudio-shared)
else()
  target_link_libraries(Sly3-Release PRIVATE FAudio-static)
endif()
if(CANE_IOS)
  # (cmake/ios.cmake: SDL is linked whole into SafeHouseCore, which every program shares)
  target_link_libraries(Sly3-Release PRIVATE cane_sdl)
elseif(TARGET SDL2::SDL2)
  target_link_libraries(Sly3-Release PRIVATE SDL2::SDL2)
else()
  target_include_directories(Sly3-Release PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_libraries(Sly3-Release PRIVATE ${SDL2_LIBRARIES})
endif()
# Controller rumble (rumble.cpp, platform/pad_rumble.h): SDL drives the motors only; input stays on GLFW (as Sly1-Release).
target_compile_definitions(Sly3-Release PRIVATE CANE_SDL_RUMBLE)
find_package(Threads REQUIRED)
target_link_libraries(Sly3-Release PRIVATE Threads::Threads)
# ShadowNet (shadownet/: the save side files, Cross-Saves on the data access pages, speedrunner mode); the top level
# includes cmake/shadownet.cmake first, a configure of this folder alone here
if(NOT TARGET cane_shadownet)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/shadownet.cmake")
endif()
target_link_libraries(Sly3-Release PRIVATE cane_shadownet)
# The trophies (docs/TROPHIES.md; trophies.cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/trophies.cmake")
cane_trophies(Sly3-Release sly3)

# Controller prompt atlases (Kenney Input Prompts 1.5A, CC0: licenses/kenney-input-prompts) and SDL_GameControllerDB,
# embedded as cmake/prompts.cmake does for the launcher (platform/button_prompts.h, gamepad_mappings.h): the dynamic
# button icons (promptglyph.cpp) and the bundled pad mappings.
set(sly2n_prompt_source "${CANE_ROOT}/assets/prompts")
set(sly2n_gamecontrollerdb "${CANE_ROOT}/Libraries/gamecontrollerdb/gamecontrollerdb.txt")
if(EXISTS "${sly2n_prompt_source}/prompt_atlas_rects.inc" AND EXISTS "${sly2n_gamecontrollerdb}")
  set(sly2n_prompt_generated "${CMAKE_CURRENT_BINARY_DIR}/generated/prompts")
  file(MAKE_DIRECTORY "${sly2n_prompt_generated}")
  set(sly2n_prompt_headers "")
  foreach(family keyboard playstation xbox nintendo steamdeck steamcontroller ps4 ps5 steamcontroller2026 gamecube switch2 wii wiiu metaquest valveindex steamframe vivewand pico devices)
    set(image "${sly2n_prompt_source}/prompts_${family}.png")
    set(header "${sly2n_prompt_generated}/prompts_${family}_png.h")
    add_custom_command(OUTPUT "${header}" COMMAND ${CMAKE_COMMAND} -DSOURCE=${image} -DOUTPUT=${header} -DSYMBOL=cane_prompts_${family}
      -P ${CANE_ROOT}/cmake/embed-image.cmake DEPENDS "${image}" ${CANE_ROOT}/cmake/embed-image.cmake VERBATIM)
    list(APPEND sly2n_prompt_headers "${header}")
  endforeach()
  set(header "${sly2n_prompt_generated}/gamecontrollerdb_txt.h")
  add_custom_command(OUTPUT "${header}" COMMAND ${CMAKE_COMMAND} -DSOURCE=${sly2n_gamecontrollerdb} -DOUTPUT=${header} -DSYMBOL=cane_gamecontrollerdb
    -P ${CANE_ROOT}/cmake/embed-image.cmake DEPENDS "${sly2n_gamecontrollerdb}" ${CANE_ROOT}/cmake/embed-image.cmake VERBATIM)
  list(APPEND sly2n_prompt_headers "${header}")
  target_sources(Sly3-Release PRIVATE "${sly2n_prompt_source}/prompt_data.cpp" ${sly2n_prompt_headers})
  target_include_directories(Sly3-Release PRIVATE "${sly2n_prompt_source}" "${sly2n_prompt_generated}")
  target_compile_definitions(Sly3-Release PRIVATE CANE_HAVE_PROMPT_ATLAS=1 CANE_HAVE_GAMECONTROLLERDB=1)
endif()

# The map editor's 3D view for Sly 3 (editor.cpp: the shell shared with Sly 2, editor/game/; --editor W; Sly2-Release/
# notes/EDITOR_2026-11-12.md "Phase 5"): desktop Linux / Windows only, as Sly 2's. ImGui on OpenGL. Every other build
# compiles the stubs. The mod-package loading (platform/mod_package.h, disc.cpp) is in every build.
if((WIN32 OR (UNIX AND NOT APPLE)) AND NOT ANDROID AND NOT CANE_IOS)
  set(sly3n_editor_default ON)
else()
  set(sly3n_editor_default OFF)
endif()
option(SLY3_EDITOR "Sly 3's map editor (desktop)" ${sly3n_editor_default})
if(SLY_RUNTIME_BEHAVIOR AND NOT SLY3_EDITOR)
  # Only the model reader is needed for the opt-in vehicle, player and attachment adapters.
  if(NOT TARGET cane_editor_model)
    add_subdirectory("${CANE_ROOT}/editor" "${CMAKE_CURRENT_BINARY_DIR}/editor" EXCLUDE_FROM_ALL)
  endif()
  set_property(SOURCE ${sly3_behavior_sources} APPEND PROPERTY INCLUDE_DIRECTORIES "${CANE_ROOT}/editor")
  # Avoid propagating the editor's public include directory to unrelated engine sources.
  add_dependencies(Sly3-Release cane_editor_model)
  target_link_libraries(Sly3-Release PRIVATE "$<TARGET_FILE:cane_editor_model>" m)
elseif(NOT SLY3_EDITOR AND (NOT DEFINED SLY_LEGACY_GADGETS OR SLY_LEGACY_GADGETS))
  include("${CANE_ROOT}/cmake/sly3-gadget-model.cmake")
  cane_sly3_gadget_model(Sly3-Release "${CANE_ROOT}")
endif()
if(SLY3_EDITOR)
  if(NOT TARGET cane_editor_core)
    add_subdirectory("${CANE_ROOT}/editor" "${CMAKE_CURRENT_BINARY_DIR}/editor")
  endif()
  set(sly3n_imgui "${CANE_ROOT}/Libraries/include/imgui")
  target_sources(Sly3-Release PRIVATE ${sly3n_imgui}/imgui.cpp ${sly3n_imgui}/imgui_draw.cpp ${sly3n_imgui}/imgui_tables.cpp
                 ${sly3n_imgui}/imgui_widgets.cpp ${sly3n_imgui}/imgui_impl_glfw.cpp ${sly3n_imgui}/imgui_impl_opengl3.cpp)
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/editor_font.h"
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CANE_ROOT}/launcher/assets/AtkinsonHyperlegible-Regular.ttf
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/generated/editor_font.h -P ${CANE_ROOT}/cmake/embed-font.cmake
    DEPENDS ${CANE_ROOT}/launcher/assets/AtkinsonHyperlegible-Regular.ttf ${CANE_ROOT}/cmake/embed-font.cmake VERBATIM)
  target_sources(Sly3-Release PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/editor_font.h")
  # The SlyForge host switches between these two Latin-script locales on the editor thread.
  set(sly3n_editor_languages "${CMAKE_CURRENT_BINARY_DIR}/generated/editor3d_lang.h")
  add_custom_command(OUTPUT "${sly3n_editor_languages}"
    COMMAND ${CMAKE_COMMAND} "-DDIR=${CANE_ROOT}/editor/lang" "-DCODES=en;nl" -DPREFIX=cane_editor3d_lang
            "-DOUTPUT=${sly3n_editor_languages}" -P "${CANE_ROOT}/cmake/embed-lang.cmake"
    DEPENDS "${CANE_ROOT}/editor/lang/en.json" "${CANE_ROOT}/editor/lang/nl.json" "${CANE_ROOT}/cmake/embed-lang.cmake" VERBATIM)
  target_sources(Sly3-Release PRIVATE "${sly3n_editor_languages}")
  set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/editor.cpp" APPEND PROPERTY COMPILE_DEFINITIONS CANE_EDITOR3D_L10N=1)
  target_link_libraries(Sly3-Release PRIVATE cane_editor_core cane_editor_model)
  target_compile_definitions(Sly3-Release PRIVATE SLY3_EDITOR=1)
endif()

if(SLY3_SDK_EDITOR_MODULE)
  if(NOT WIN32 OR NOT SLY3_EDITOR)
    message(FATAL_ERROR "SLY3_SDK_EDITOR_MODULE requires Windows and SLY3_EDITOR=ON")
  endif()
  # Windows COFF objects from the regular game can be linked into the module directly.
  # Only the SDK entry/exports are separate. The game executable is not a DLL dependency.
  # TARGET_OBJECTS only exports objects compiled directly by the game target.
  # Its trophies.cpp also needs the two object libraries added by cane_trophies.
  add_library(SlyForgeWorldEditor MODULE "${slyforge_editor_entry}" $<TARGET_OBJECTS:Sly3-Release>
    $<TARGET_OBJECTS:cane_trophy_sets_Sly3-Release>
    $<TARGET_OBJECTS:cane_trophy_module_Sly3-Release>)
  set_target_properties(SlyForgeWorldEditor PROPERTIES
    PREFIX "" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk-module"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk-module")
  target_include_directories(SlyForgeWorldEditor PRIVATE "$<TARGET_PROPERTY:Sly3-Release,INCLUDE_DIRECTORIES>")
  target_compile_definitions(SlyForgeWorldEditor PRIVATE "$<TARGET_PROPERTY:Sly3-Release,COMPILE_DEFINITIONS>" SLY3_SDK_EDITOR_MODULE=1)
  target_compile_options(SlyForgeWorldEditor PRIVATE "$<TARGET_PROPERTY:Sly3-Release,COMPILE_OPTIONS>")
  target_link_directories(SlyForgeWorldEditor PRIVATE "$<TARGET_PROPERTY:Sly3-Release,LINK_DIRECTORIES>")
  set(slyforge_libraries "$<TARGET_PROPERTY:Sly3-Release,LINK_LIBRARIES>")
  if(TARGET FAudio-static AND NOT TARGET FAudio-shared AND MINGW AND CMAKE_OBJCOPY)
    # FAudio's static MinGW archive marks its public functions for export even when linked statically.
    # Remove those PE directives from a module-only copy so the DLL exposes just the SlyForge ABI.
    set(slyforge_faudio "${CMAKE_CURRENT_BINARY_DIR}/libSlyForgeFAudio.a")
    add_custom_command(OUTPUT "${slyforge_faudio}"
      COMMAND "${CMAKE_OBJCOPY}" --remove-section .drectve "$<TARGET_FILE:FAudio-static>" "${slyforge_faudio}"
      DEPENDS FAudio-static VERBATIM)
    add_custom_target(slyforge_faudio_archive DEPENDS "${slyforge_faudio}")
    add_dependencies(SlyForgeWorldEditor slyforge_faudio_archive)
    set_property(TARGET SlyForgeWorldEditor APPEND PROPERTY LINK_DEPENDS "${slyforge_faudio}")
    set(slyforge_libraries "$<FILTER:${slyforge_libraries},EXCLUDE,^FAudio-static$>" "${slyforge_faudio}")
  endif()
  target_link_libraries(SlyForgeWorldEditor PRIVATE ${slyforge_libraries})
  target_link_options(SlyForgeWorldEditor PRIVATE "$<TARGET_PROPERTY:Sly3-Release,LINK_OPTIONS>")

  if(MSVC)
    get_filename_component(slyforge_linker_dir "${CMAKE_LINKER}" DIRECTORY)
    find_program(SLYFORGE_DEPENDENCY_READER dumpbin HINTS "${slyforge_linker_dir}" REQUIRED)
    set(slyforge_dependency_tool dumpbin)
  else()
    set(SLYFORGE_DEPENDENCY_READER "${CMAKE_OBJDUMP}")
    set(slyforge_dependency_tool objdump)
  endif()
  get_filename_component(slyforge_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set(slyforge_search_dirs "$<TARGET_FILE_DIR:Sly3-Release>" "${CANE_FFMPEG_ROOT}/bin" "${slyforge_compiler_dir}")
  if(CANE_MINGW_ROOT)
    list(APPEND slyforge_search_dirs "${CANE_MINGW_ROOT}/${CANE_MINGW_ARCH}-w64-mingw32/bin")
  endif()
  FetchContent_GetProperties(sdl2)
  set(slyforge_notices
    "${CANE_ROOT}/THIRD_PARTY_NOTICES.md"
    "${CANE_FFMPEG_ROOT}/LICENSE.txt" "${CANE_FFMPEG_ROOT}/COPYING.LGPLv2.1" "${CANE_FFMPEG_ROOT}/RECIPE"
    "${sdl2_SOURCE_DIR}/LICENSE.txt" "${faudio_SOURCE_DIR}/LICENSE" "${glfw_SOURCE_DIR}/LICENSE.md")
  set(slyforge_notice_destinations
    THIRD_PARTY_NOTICES.md ffmpeg/LICENSE.txt ffmpeg/COPYING.LGPLv2.1 ffmpeg/BUILD-CONFIGURATION.txt
    sdl2/LICENSE.txt faudio/LICENSE glfw/LICENSE.md)
  if(EXISTS "${CANE_FFMPEG_ROOT}/COPYING.libopus.txt")
    list(APPEND slyforge_notices "${CANE_FFMPEG_ROOT}/COPYING.libopus.txt")
    list(APPEND slyforge_notice_destinations ffmpeg/COPYING.libopus.txt)
  endif()
  if(CANE_MINGW_ROOT)
    list(APPEND slyforge_notices "${CANE_MINGW_ROOT}/LICENSE.TXT")
    list(APPEND slyforge_notice_destinations llvm-mingw/LICENSE.TXT)
  endif()
  set(slyforge_stage_script "${CANE_ROOT}/cmake/stage-slyforge-world-editor.cmake")
  set_property(TARGET SlyForgeWorldEditor APPEND PROPERTY LINK_DEPENDS "${slyforge_stage_script}")
  add_custom_command(TARGET SlyForgeWorldEditor POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
      "-DMODULE=$<TARGET_FILE:SlyForgeWorldEditor>" "-DGAME=$<TARGET_FILE:Sly3-Release>" "-DSTAGE=${CMAKE_BINARY_DIR}/WorldEditor"
      "-DTOOL=${slyforge_dependency_tool}" "-DREADER=${SLYFORGE_DEPENDENCY_READER}"
      "-DSEARCH_DIRS=${slyforge_search_dirs}" "-DNOTICES=${slyforge_notices}"
      "-DNOTICE_DESTINATIONS=${slyforge_notice_destinations}"
      -P "${slyforge_stage_script}"
    VERBATIM)
endif()
