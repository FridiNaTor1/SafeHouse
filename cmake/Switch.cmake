# Nintendo Switch build: SafeHouse.nro, one homebrew program (sdmc:/switch/SafeHouse/) holding the launcher, Sly 1,
# Sly 2 and Sly 3 (in development, as on PC). Included by CMakeLists.txt with the devkitA64 toolchain
# (cmake/devkitA64-libnx.cmake):
#
#   cmake --preset switch-release
#   cmake --build --preset switch-release
#
# The Nintendo Switch 2 build (SafeHouse-NX2.nro) uses libounce, drako3d and uam2 in place of libnx, deko3d and uam:
#
#   cmake --preset switch2-release
#   cmake --build --preset switch2-release
#
# The games share thousands of global names, so each game is first linked on its own into one relocatable object
# whose only global symbol is its descriptor (cane_game_<key>, platform/switch/runtime.h). The launcher and the Switch
# layer (cane_switch) are then linked with both objects.
#
# Requires devkitPro's switch-dev and switch-ffmpeg packages (dkp-pacman -S switch-dev switch-ffmpeg), Python 3 and Git
# (libusbhsfs is fetched: cmake/usbhsfs.cmake). The Switch 2 build also needs ouncebrew's ounce-devkit, drako3d and uam2
# installed in devkitPro (https://github.com/ouncebrew).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)   # newlib hides some POSIX declarations in strict ISO mode
set(CMAKE_C_STANDARD 17)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(PORTLIBS "${DEVKITPRO}/portlibs/switch")
# Release CI passes SAFEHOUSE_VERSION (x.y.z) as for the desktop packages. Without it the build is a development build
# that never checks for updates (platform/switch/launcher/update.h).
set(CANE_SWITCH_AUTHOR "naga")
set(SAFEHOUSE_VERSION "" CACHE STRING "Release version of the packages (x.y.z); empty for development builds")
if(SAFEHOUSE_VERSION AND NOT SAFEHOUSE_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  message(FATAL_ERROR "SAFEHOUSE_VERSION must be x.y.z (got ${SAFEHOUSE_VERSION})")
endif()
if(NINTENDO_SWITCH2)
  set(cane_program SafeHouse-NX2)
else()
  set(cane_program SafeHouse)
endif()
# The Homebrew Menu's version: the release's, else the checkout's newest vX.Y.Z tag, else the project's
find_package(Git QUIET)
set(nacp_version "${SAFEHOUSE_VERSION}")
if(NOT nacp_version AND GIT_EXECUTABLE)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" tag --list "v[0-9]*.[0-9]*.[0-9]*" --sort=-v:refname
                  OUTPUT_VARIABLE cane_release_tags OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(cane_release_tags MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+)")
    set(nacp_version "${CMAKE_MATCH_1}")
  endif()
endif()
if(NOT nacp_version)
  set(nacp_version "${CMAKE_PROJECT_VERSION}")
endif()
option(CANE_SWITCH_LTO "Link-time optimization for the Switch build (slower link, faster game)" ON)
# Sly 1 on the Switch: the game from the Sly1/ submodule (cmake/sly1.cmake's cane_sly1_game(), as the desktop, Android
# and iOS builds), drawn by its own deko3d backend (platform/switch/sly1/deko: the fork's renderer calls it under
# CANE_DEKO3D). OFF leaves Sly 1 out (the launcher shows it as not ported).
option(CANE_SWITCH_SLY1 "Switch: build Sly 1 (the Sly1/ submodule)" ON)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(NINTENDO_SWITCH2)
  set(cane_deko_library drako3d)
  set(cane_shader_gpu ampere)
  find_program(CANE_UAM NAMES uam2 HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
  if(NOT EXISTS "${CANE_NX_ROOT}/lib/libdrako3d.a" OR NOT EXISTS "${CANE_NX_ROOT}/include/drako3d.h")
    message(FATAL_ERROR "drako3d is not installed in ${CANE_NX_ROOT} (https://github.com/ouncebrew/drako3d)")
  endif()
else()
  set(cane_deko_library deko3d)
  set(cane_shader_gpu maxwell)
  find_program(CANE_UAM NAMES uam HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
endif()
find_program(CANE_ELF2NRO NAMES elf2nro HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(CANE_NACPTOOL NAMES nacptool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
set(ffmpeg_libraries avformat avcodec swresample swscale avutil dav1d)
foreach(lib ${ffmpeg_libraries} z)
  if(NOT EXISTS "${PORTLIBS}/lib/lib${lib}.a")
    message(FATAL_ERROR "Missing the Switch portlib lib${lib}.a: install switch-ffmpeg (dkp-pacman -S switch-ffmpeg)")
  endif()
endforeach()
# avformat's own dependencies, where the portlibs have them
foreach(lib bz2 zstd lzma expat elf)
  if(EXISTS "${PORTLIBS}/lib/lib${lib}.a")
    list(APPEND ffmpeg_libraries ${lib})
  endif()
endforeach()

set(gen "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${gen}" "${gen}/prompts")
set(root "${CMAKE_CURRENT_SOURCE_DIR}")
set(imgui_root "${root}/Libraries/include/imgui")

# -fno-strict-aliasing: the decompiled code's type punning. -ffp-contract=off: keep the PC builds' float results (aarch64
# GCC fuses multiply-adds by default).
set(cane_switch_options -fno-strict-aliasing -ffp-contract=off "$<$<COMPILE_LANGUAGE:CXX>:-Wno-invalid-offsetof>")
set(cane_switch_defines GLFW_INCLUDE_NONE _CRT_SECURE_NO_WARNINGS IMGUI_DEFINE_MATH_OPERATORS CANE_DEKO3D)

# ---- generated files
# the installer's background
add_custom_command(OUTPUT "${gen}/switch_assets.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${gen}/switch_assets.h"
          cane_installer_background "${root}/platform/switch/installer-background.png"
  DEPENDS "${root}/platform/switch/installer-background.png" "${root}/cmake/switch_embed.py" VERBATIM)
# the launcher's covers (launcher/assets)
add_custom_command(OUTPUT "${gen}/launcher_assets.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${gen}/launcher_assets.h"
          cane_cover_sly1 "${root}/launcher/assets/steam/sly1/grid.png"
          cane_cover_sly2 "${root}/launcher/assets/steam/sly2/grid.png"
          cane_cover_sly3 "${root}/launcher/assets/steam/sly3/grid.jpg"
          cane_cover_hackpack "${root}/platform/switch/launcher/hackpack.png"
  DEPENDS "${root}/launcher/assets/steam/sly1/grid.png" "${root}/launcher/assets/steam/sly2/grid.png"
          "${root}/launcher/assets/steam/sly3/grid.jpg" "${root}/platform/switch/launcher/hackpack.png" "${root}/cmake/switch_embed.py" VERBATIM)
# the shaders, compiled offline for deko3d by uam (uam2 on the Switch 2): the shared GL layer's (launcher, Sly 2, Sly 3)
# and Sly 1's backend's
file(GLOB deko_shader_sources CONFIGURE_DEPENDS "${root}/platform/switch/deko/shaders/*"
  "${root}/Sly2-Release/*.vert" "${root}/Sly2-Release/*.frag" "${root}/Sly2-Release/*.geom"
  "${root}/Sly3-Release/*.vert" "${root}/Sly3-Release/*.frag" "${root}/Sly3-Release/*.geom")
if(CANE_BUILD_BENTLEY)
  file(GLOB hackpack_shader_sources CONFIGURE_DEPENDS "${root}/ape-common/agl/shaders/*.vert" "${root}/ape-common/agl/shaders/*.frag")
  list(APPEND deko_shader_sources ${hackpack_shader_sources} "${root}/cmake/vulkan_shaders.py")
  set(hackpack_shaders --bentley)
endif()
add_custom_command(OUTPUT "${gen}/deko_shaders.cpp"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_shaders.py" --source "${root}" --output "${gen}" --uam "${CANE_UAM}"
          --gpu ${cane_shader_gpu} ${hackpack_shaders}
  DEPENDS ${deko_shader_sources} "${root}/cmake/switch_shaders.py" VERBATIM)
if(CANE_SWITCH_SLY1)
set(SLY1_DIR "${root}/Sly1" CACHE PATH "The Sly 1 submodule (the ProjectCane fork)")
file(GLOB sly1_shader_sources CONFIGURE_DEPENDS "${root}/platform/switch/sly1/deko/shaders/*"
  "${SLY1_DIR}/Sly1-Release/*.vert" "${SLY1_DIR}/Sly1-Release/*.frag")
add_custom_command(OUTPUT "${gen}/sly1/deko/deko_shaders.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_shaders_sly1.py" --source "${root}" --game "${SLY1_DIR}/Sly1-Release"
          --output "${gen}/sly1/deko" --uam "${CANE_UAM}" --gpu ${cane_shader_gpu}
  DEPENDS ${sly1_shader_sources} "${root}/cmake/switch_shaders_sly1.py" VERBATIM)
endif()

# ---- the Switch layer, shared by the launcher and the games
add_library(cane_switch STATIC
  "${root}/platform/switch/runtime.cpp"
  "${root}/platform/switch/network.cpp"
  "${root}/platform/switch/glfw_switch.cpp"
  "${root}/platform/switch/audio_switch.cpp"
  "${root}/platform/switch/audio_audren.cpp"
  "${root}/platform/switch/installer.cpp"
  "${root}/platform/switch/image_install.cpp"
  "${root}/platform/switch/switch_ui.cpp"
  "${root}/platform/switch/saltynx.cpp"
  "${root}/platform/switch/io_worker.cpp"
  "${root}/platform/switch/deko/gl_deko.cpp"
  "${root}/platform/switch/deko/imgui_impl_deko.cpp"
  "${imgui_root}/imgui.cpp" "${imgui_root}/imgui_draw.cpp" "${imgui_root}/imgui_tables.cpp" "${imgui_root}/imgui_widgets.cpp"
  "${imgui_root}/imgui_impl_glfw.cpp"
  "${root}/Libraries/glad/glad.c"
  "${gen}/switch_assets.h")
target_include_directories(cane_switch BEFORE PUBLIC "${root}/platform/switch/include")
target_include_directories(cane_switch PUBLIC "${root}/Libraries/include" "${root}/platform/switch" "${gen}" "${PORTLIBS}/include")
target_compile_definitions(cane_switch PUBLIC ${cane_switch_defines})
target_compile_options(cane_switch PRIVATE ${cane_switch_options})
set_source_files_properties("${imgui_root}/imgui.cpp" "${imgui_root}/imgui_draw.cpp" "${imgui_root}/imgui_tables.cpp"
  "${imgui_root}/imgui_widgets.cpp" "${imgui_root}/imgui_impl_glfw.cpp" "${root}/Libraries/glad/glad.c" PROPERTIES COMPILE_OPTIONS "-w")
if(CANE_SWITCH_LTO)
  set_target_properties(cane_switch PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
endif()
# CHD disc images for the installers (platform/disc_image.h)
include("${root}/cmake/chd.cmake")
target_link_libraries(cane_switch PUBLIC cane_chd)
# USB drives for the installer
include("${root}/cmake/usbhsfs.cmake")
target_link_libraries(cane_switch PRIVATE libusbhsfs)

# libnx's switch.specs finds its linker script through the DEVKITPRO environment variable, and GCC's parallel LTO runs
# make: both are given to the link steps.
set(link_launcher "${CMAKE_COMMAND};-E;env;DEVKITPRO=${DEVKITPRO}")
find_program(CANE_MAKE NAMES make gmake HINTS "${DEVKITPRO}/../../usr/bin")
if(CANE_MAKE)
  list(APPEND link_launcher "MAKE=${CANE_MAKE}")
endif()

# ---- the games: each one a static library of its sources, then one partially linked object (see the top). COMDAT
# groups are placed like plain sections so no section is shared with the other game or the launcher in the final link.
# -flto-partition=none: GCC's LTO partitioner fails an assertion on incremental links (lto-partition.cc
# add_symbol_to_partition_1), so each game's LTO runs as one job.
string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type)
separate_arguments(game_link_flags UNIX_COMMAND "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${build_type}}")
list(APPEND game_link_flags -r -nostdlib -Wl,--force-group-allocation -Wl,-d)
if(CANE_SWITCH_LTO)
  list(APPEND game_link_flags -flto=auto -flinker-output=nolto-rel -flto-partition=none)
endif()
set(cane_switch_game_objects "")
function(cane_switch_game target key)
  target_link_libraries(${target} PRIVATE cane_switch)
  target_compile_options(${target} PRIVATE ${cane_switch_options})
  if(CANE_SWITCH_LTO)
    set_target_properties(${target} PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
  endif()
  set(partial "${CMAKE_CURRENT_BINARY_DIR}/${key}.partial.o")
  set(object "${CMAKE_CURRENT_BINARY_DIR}/${key}.o")
  add_custom_command(OUTPUT "${object}"
    COMMAND ${link_launcher} "${CMAKE_CXX_COMPILER}" ${game_link_flags} -o "${partial}"
            -Wl,--whole-archive "$<TARGET_FILE:${target}>" ${ARGN} -Wl,--no-whole-archive
    COMMAND "${CMAKE_OBJCOPY}" "--keep-global-symbol=cane_game_${key}" "${partial}" "${object}"
    DEPENDS ${target} ${ARGN}
    COMMENT "Linking the game object ${key}.o (every symbol local but cane_game_${key})"
    VERBATIM)
  set(cane_switch_game_objects ${cane_switch_game_objects} "${object}" PARENT_SCOPE)
endfunction()

# ---- Sly 2
file(GLOB sly2_sources CONFIGURE_DEPENDS "${root}/Sly2-Release/*.cpp" "${root}/Sly2-Release/*.c")
list(APPEND sly2_sources "${root}/platform/render/fsr.cpp" "${root}/platform/render/texmod.cpp" "${root}/platform/render/gl_vertex_storage.cpp")   # (shared with Sly 3)
add_library(sly2_game STATIC ${sly2_sources} "${root}/Libraries/miniz/miniz.c" "${root}/Libraries/lz4/lz4.c" "${root}/Libraries/lz4/lz4hc.c" "${root}/assets/prompts/prompt_data.cpp")
cane_switch_game(sly2_game sly2)
target_link_libraries(sly2_game PRIVATE cane_shadownet)   # (its headers; the connection itself joins the program below)
include("${root}/cmake/trophies.cmake")
cane_trophies(sly2_game sly2)
target_include_directories(sly2_game PRIVATE "${root}/Sly2-Release" "${root}/platform" "${root}/platform/render" "${root}/Libraries/miniz" "${root}/Libraries/lz4"
  "${root}/assets/prompts" "${gen}/prompts" "${gen}/sly2")
target_compile_definitions(sly2_game PRIVATE "SLY2N_DEV_ROOT=\"sdmc:/switch/SafeHouse\"" CANE_HAVE_PROMPT_ATLAS=1 CANE_HAVE_GAMECONTROLLERDB=1)
set_source_files_properties("${root}/Libraries/miniz/miniz.c" PROPERTIES COMPILE_OPTIONS "-w")
file(MAKE_DIRECTORY "${gen}/sly2")
# the game's shader sources (gl.cpp includes them; deko3d runs the offline programs)
add_custom_command(OUTPUT "${gen}/sly2/embedded_shaders.h"
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${root}/Sly2-Release -DOUTPUT=${gen}/sly2/embedded_shaders.h -P ${root}/cmake/embed-shaders.cmake
  DEPENDS ${root}/cmake/embed-shaders.cmake VERBATIM)
# the front end's logo (qolview.cpp)
add_custom_command(OUTPUT "${gen}/sly2/sly2n_logo.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${gen}/sly2/sly2n_logo.h" sly2n_logo_png "${root}/launcher/assets/games/sly2-logo.png"
  DEPENDS "${root}/launcher/assets/games/sly2-logo.png" "${root}/cmake/switch_embed.py" VERBATIM)
# the controller prompt atlases and SDL_GameControllerDB (prompt_data.cpp)
set(prompt_headers "")
# (every atlas in assets/prompts, as prompt_data.cpp includes them all)
file(GLOB prompt_pngs RELATIVE "${root}/assets/prompts" "${root}/assets/prompts/prompts_*.png")
set(prompt_families "")
foreach(png ${prompt_pngs})
  string(REGEX REPLACE "^prompts_(.*)\\.png$" "\\1" family "${png}")
  list(APPEND prompt_families "${family}")
endforeach()
foreach(family ${prompt_families})
  set(header "${gen}/prompts/prompts_${family}_png.h")
  add_custom_command(OUTPUT "${header}"
    COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${header}" cane_prompts_${family} "${root}/assets/prompts/prompts_${family}.png"
    DEPENDS "${root}/assets/prompts/prompts_${family}.png" "${root}/cmake/switch_embed.py" VERBATIM)
  list(APPEND prompt_headers "${header}")
endforeach()
add_custom_command(OUTPUT "${gen}/prompts/gamecontrollerdb_txt.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${gen}/prompts/gamecontrollerdb_txt.h" cane_gamecontrollerdb
          "${root}/Libraries/gamecontrollerdb/gamecontrollerdb.txt"
  DEPENDS "${root}/Libraries/gamecontrollerdb/gamecontrollerdb.txt" "${root}/cmake/switch_embed.py" VERBATIM)
list(APPEND prompt_headers "${gen}/prompts/gamecontrollerdb_txt.h")
# the debug menu's version line (debugmenu.cpp)
file(STRINGS "${root}/CMakeLists.txt" sly2_project_line REGEX "^project\\(ProjectCane VERSION")
string(REGEX MATCH "VERSION ([0-9.]+)" sly2_version_match "${sly2_project_line}")
set(sly2_port_version "${CMAKE_MATCH_1}")
add_custom_target(sly2_version
  COMMAND ${CMAKE_COMMAND} -DROOT=${root} -DVERSION=${sly2_port_version} -DHASH=${CANE_GIT_HASH}
          -DOUTPUT=${gen}/sly2/sly2_version.h -P ${root}/cmake/sly2-version.cmake
  BYPRODUCTS "${gen}/sly2/sly2_version.h" VERBATIM)
add_dependencies(sly2_game sly2_version)
target_sources(sly2_game PRIVATE "${gen}/sly2/embedded_shaders.h" "${gen}/sly2/sly2n_logo.h" ${prompt_headers})

# ---- Sly 3 (forked from Sly 2: the same build, its numbers in game/)
file(GLOB sly3_sources CONFIGURE_DEPENDS "${root}/Sly3-Release/*.cpp" "${root}/Sly3-Release/*.c" "${root}/Sly3-Release/game/*.cpp")
list(REMOVE_ITEM sly3_sources "${root}/Sly3-Release/slyforge_editor_module.cpp" "${root}/Sly3-Release/modlua_sandbox.cpp")   # (in cmake/sly3-lua.cmake's library)
list(APPEND sly3_sources "${root}/platform/render/fsr.cpp" "${root}/platform/render/texmod.cpp" "${root}/platform/render/gl_vertex_storage.cpp")   # (shared with Sly 2)
add_library(sly3_game STATIC ${sly3_sources} "${root}/Libraries/miniz/miniz.c" "${root}/Libraries/lz4/lz4.c" "${root}/Libraries/lz4/lz4hc.c" "${root}/assets/prompts/prompt_data.cpp")
# (the script mods' interpreter: linked into the game's object, so its names stay out of the other games)
include("${root}/cmake/sly3-lua.cmake")
target_compile_options(cane_sly3_lua PRIVATE ${cane_switch_options})
if(CANE_SWITCH_LTO)
  set_target_properties(cane_sly3_lua PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
endif()
include("${root}/cmake/sly3-mobile.cmake")
# This partial link bypasses transitive static-library dependencies. Keep each
# archive inside sly3.o exactly once. No game or WAMR symbols enter the launcher.
set(sly3_archives "$<TARGET_FILE:cane_sly3_lua>")
if(SLY_RUNTIME)
  add_subdirectory(Sly3-Release/runtime)
  list(APPEND sly3_archives "$<TARGET_FILE:sly3_runtime>")
  target_sources(sly3_game PRIVATE "${root}/Sly3-Release/runtime/game_host.cpp")
  target_compile_definitions(sly3_game PRIVATE SLY_RUNTIME=1)
  if(SLY_RUNTIME_WASM)
    list(APPEND sly3_archives "$<TARGET_FILE:sly3_wamr>")
    target_compile_definitions(sly3_game PRIVATE SLY_RUNTIME_WASM=1)
  endif()
  if(SLY_RUNTIME_BEHAVIOR)
    add_subdirectory(editor EXCLUDE_FROM_ALL)
    list(APPEND sly3_archives "$<TARGET_FILE:cane_editor_model>")
    target_compile_definitions(sly3_game PRIVATE SLY_RUNTIME_BEHAVIOR=1 SLY_LEGACY_GADGETS=$<BOOL:${SLY_LEGACY_GADGETS}>)
    include("${root}/Sly3-Release/runtime/command_sources.cmake")
    target_sources(sly3_game PRIVATE ${sly3_command_sources})
    set_property(SOURCE "${root}/Sly3-Release/modcharacter3.cpp" "${root}/Sly3-Release/gadget_attachment.cpp"
                 APPEND PROPERTY INCLUDE_DIRECTORIES "${root}/editor")
  endif()
endif()
cane_switch_game(sly3_game sly3 ${sly3_archives})
target_link_libraries(sly3_game PRIVATE cane_shadownet)
cane_trophies(sly3_game sly3)
target_include_directories(sly3_game PRIVATE "${root}/Sly3-Release" "${root}/platform" "${root}/platform/render" "${root}/Libraries/miniz" "${root}/Libraries/lz4"
  "${root}/assets/prompts" "${gen}/prompts" "${gen}/sly3")
target_compile_definitions(sly3_game PRIVATE "SLY2N_DEV_ROOT=\"sdmc:/switch/SafeHouse\"" "CANE_TEXMOD_CACHE_GAME=\"sly3\"" CANE_HAVE_PROMPT_ATLAS=1 CANE_HAVE_GAMECONTROLLERDB=1)
if(NOT SLY_RUNTIME_BEHAVIOR)
  include("${root}/cmake/sly3-gadget-model.cmake")
  cane_sly3_gadget_model(sly3_game "${root}")
endif()
file(MAKE_DIRECTORY "${gen}/sly3")
add_custom_command(OUTPUT "${gen}/sly3/embedded_shaders.h"
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${root}/Sly3-Release "-DEXTRA=${root}/Sly2-Release/vrfull.vert|${root}/Sly2-Release/fsreasu.frag|${root}/Sly2-Release/fsrrcas.frag" -DOUTPUT=${gen}/sly3/embedded_shaders.h -P ${root}/cmake/embed-shaders.cmake
  DEPENDS ${root}/cmake/embed-shaders.cmake VERBATIM)
add_custom_command(OUTPUT "${gen}/sly3/sly2n_logo.h"
  COMMAND "${Python3_EXECUTABLE}" "${root}/cmake/switch_embed.py" "${gen}/sly3/sly2n_logo.h" sly2n_logo_png "${root}/launcher/assets/games/sly3-logo.png"
  DEPENDS "${root}/launcher/assets/games/sly3-logo.png" "${root}/cmake/switch_embed.py" VERBATIM)
add_custom_target(sly3_version
  COMMAND ${CMAKE_COMMAND} -DROOT=${root} -DVERSION=${sly2_port_version} -DHASH=${CANE_GIT_HASH}
          -DOUTPUT=${gen}/sly3/sly2_version.h -P ${root}/cmake/sly2-version.cmake
  BYPRODUCTS "${gen}/sly3/sly2_version.h" VERBATIM)
add_dependencies(sly3_game sly3_version)
target_sources(sly3_game PRIVATE "${gen}/sly3/embedded_shaders.h" "${gen}/sly3/sly2n_logo.h" ${prompt_headers})

# ---- Sly 1 (CANE_SWITCH_SLY1, above): the Sly1/ submodule's sources and settings (cmake/sly1.cmake cane_sly1_game:
# the vcxproj's list, SafeHouse's files in Sly1-Release/safehouse, <safehouse/...> headers, CANE_SAFEHOUSE), with the
# Switch's parts: the deko3d backend and its ImGui renderer, the game's descriptor (platform/switch/sly1/game.cpp), and
# platform/switch/sly1/include (SDL.h: upstream's controller code over the Switch layer's pads). The audio is the Switch
# layer's (platform/switch/audio_switch.h, through the fork's platform/audio_linux.h). The installer (the disc's
# extraction, sly1_pcbrx: the submodule's level tools) is linked into SafeHouse.nro beside the launcher, outside the
# game object: the level tools' class names are the game's own.
set(sly1_switch_installer OFF)
if(CANE_SWITCH_SLY1)
include("${root}/cmake/sly1.cmake")
file(MAKE_DIRECTORY "${gen}/sly1/deko")
set(sly1_switch_sources "${root}/platform/switch/sly1/game.cpp" "${root}/platform/switch/sly1/deko/backend.cpp"
  "${root}/platform/switch/sly1/deko/imgui.cpp"
  # (the renderer choice and the prebuilt programs' ImGui, as on the desktop: Vulkan is not built here, so the game
  # stays on its GL calls, which the deko3d backend runs)
  "${root}/platform/vulkan/vk_game.cpp" "${root}/platform/render/imgui_gl.cpp" "${imgui_root}/ImGuiFileDialog.cpp")
# (the controller prompt atlases and SDL_GameControllerDB, as Sly 2's: the fork's prompt_glyphs.cpp / input)
add_library(sly1_game STATIC ${sly1_switch_sources} "${gen}/sly1/deko/deko_shaders.h" "${root}/assets/prompts/prompt_data.cpp"
  ${prompt_headers})
cane_sly1_game(sly1_game)
cane_switch_game(sly1_game sly1)
target_include_directories(sly1_game BEFORE PRIVATE "${root}/platform/switch/sly1/include")
target_include_directories(sly1_game PRIVATE "${root}/platform/switch/sly1" "${gen}/sly1/deko" "${root}/platform" "${root}/assets/prompts"
  "${gen}/prompts")
# (main.cpp's main is the descriptor's run: platform/switch/sly1/game.cpp)
set_property(SOURCE "${SLY1_GAME_DIR}/main.cpp" TARGET_DIRECTORY sly1_game APPEND PROPERTY COMPILE_DEFINITIONS main=Sly1Main)
target_compile_definitions(sly1_game PRIVATE GLM_ENABLE_EXPERIMENTAL USE_STD_FILESYSTEM IMGUI_IMPL_OPENGL_LOADER_CUSTOM
  CANE_HAVE_PROMPT_ATLAS=1 CANE_HAVE_GAMECONTROLLERDB=1)
set_source_files_properties(${sly1_switch_sources} "${root}/assets/prompts/prompt_data.cpp" TARGET_DIRECTORY sly1_game
  PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
set_source_files_properties("${imgui_root}/ImGuiFileDialog.cpp" TARGET_DIRECTORY sly1_game PROPERTIES COMPILE_OPTIONS "-w")
# the first-boot installer: the disc's extraction (platform/installer/iso_extractor.cpp) on the level tools
include("${root}/cmake/sly1_pcbrx.cmake")
target_compile_options(sly1_pcbrx PRIVATE ${cane_switch_options})
add_library(sly1_installer STATIC "${root}/platform/installer/iso_extractor.cpp" "${root}/platform/switch/sly1/install.cpp")
target_link_libraries(sly1_installer PUBLIC sly1_pcbrx PRIVATE cane_switch)
target_include_directories(sly1_installer PRIVATE "${root}/File Extractor" "${root}/platform")
target_compile_options(sly1_installer PRIVATE ${cane_switch_options})
if(CANE_SWITCH_LTO)
  set_target_properties(sly1_pcbrx sly1_installer PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
    INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
endif()
set(sly1_switch_installer ON)
endif()

if(CANE_BUILD_BENTLEY)
  find_package(Threads REQUIRED)
  add_library(cane_ui ALIAS cane_switch)
  add_library(glfw ALIAS cane_switch)
  add_subdirectory(ape-common/physics EXCLUDE_FROM_ALL)
  add_subdirectory(Bentley-Release/physics EXCLUDE_FROM_ALL)
  include(ape-common/agl/agl.cmake)
  set_target_properties(ape-agl PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ${CANE_SWITCH_LTO})
  add_subdirectory(ape-common/audio EXCLUDE_FROM_ALL)
  target_compile_options(ape-gui PRIVATE ${cane_switch_options})
  set_target_properties(ape-gui PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ${CANE_SWITCH_LTO})
  add_subdirectory(Bentley-Release EXCLUDE_FROM_ALL)
  target_sources(Bentley-Release PRIVATE "${root}/assets/prompts/prompt_data.cpp" ${prompt_headers})
  target_include_directories(Bentley-Release PRIVATE "${root}/assets/prompts" "${gen}/prompts")
  target_compile_definitions(Bentley-Release PRIVATE CANE_HAVE_PROMPT_ATLAS=1)
  cane_switch_game(Bentley-Release hackpack "$<TARGET_FILE:ape-world>" "$<TARGET_FILE:ape-agl>" "$<TARGET_FILE:ape-audio>"
    "$<TARGET_FILE:ape-trophies>"
    "$<TARGET_FILE:ape-gui>" "$<TARGET_FILE:ape-physics-native>" "$<TARGET_FILE:ape-physics>" "$<TARGET_FILE:ape-common>")
endif()

# ---- SafeHouse.nro: the launcher's main and the games' objects
set_source_files_properties(${cane_switch_game_objects} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
add_executable(safehouse "${root}/platform/switch/launcher/launcher.cpp" "${root}/platform/switch/launcher/update.cpp"
  "${gen}/launcher_assets.h" "${gen}/deko_shaders.cpp" ${cane_switch_game_objects})
set_target_properties(safehouse PROPERTIES OUTPUT_NAME ${cane_program} SUFFIX ".elf")
# The launcher imports Sly 3 packages. Each game's miniz symbols stay local to its object.
target_sources(safehouse PRIVATE "${root}/Libraries/miniz/miniz.c")
target_include_directories(safehouse PRIVATE "${root}/Libraries/miniz")
target_link_libraries(safehouse PRIVATE cane_switch cane_shadownet)
# (the ShadowNet page: launcher/shadownet_account.h, its texts in English as the rest of this launcher)
target_compile_definitions(safehouse PRIVATE CANE_LAUNCHER_ENGLISH=1)
target_compile_options(safehouse PRIVATE ${cane_switch_options})
if(CANE_BUILD_BENTLEY)
  target_compile_definitions(safehouse PRIVATE CANE_SWITCH_HACKPACK=1)
endif()
target_compile_definitions(safehouse PRIVATE "CANE_SWITCH_VERSION=\"${SAFEHOUSE_VERSION}\"")
if(sly1_switch_installer)
  target_link_libraries(safehouse PRIVATE sly1_installer)
else()
  # (platform/switch/launcher/launcher.cpp: no cane_game_sly1; Sly 1's cover reads "not ported yet")
  target_compile_definitions(safehouse PRIVATE CANE_SWITCH_NO_SLY1)
endif()
if(TARGET sly3_game)
  cane_mobile_sly3_launcher(safehouse)
endif()
set_property(TARGET safehouse PROPERTY CXX_LINKER_LAUNCHER "${link_launcher}")
# every pthread starts on cores 1-2 and getenv is cached (platform/switch/runtime.cpp)
target_link_options(safehouse PRIVATE
  -Wl,--wrap=__syscall_thread_create -Wl,--wrap=getenv -Wl,--wrap=setenv -Wl,--wrap=unsetenv -Wl,--wrap=putenv
  -Wl,--wrap=avformat_open_input
  # what the SD card or libnx refuses (platform/switch/runtime.cpp)
  -Wl,--wrap=rename -Wl,--wrap=chmod -Wl,--wrap=fchmod)
target_link_libraries(safehouse PRIVATE
  cane_shadownet_spy -Wl,--start-group ${cane_deko_library} ${ffmpeg_libraries} z nx m stdc++ -Wl,--end-group)
if(CANE_SWITCH_LTO)
  set_target_properties(safehouse PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
  target_link_options(safehouse PRIVATE -flto=auto)
endif()
set(nacp "${CMAKE_CURRENT_BINARY_DIR}/${cane_program}.nacp")
set(nro "${CMAKE_CURRENT_BINARY_DIR}/nro/${cane_program}.nro")
# rewritten only when the author or version change
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${cane_program}.nacp.txt" CONTENT "SafeHouse\n${CANE_SWITCH_AUTHOR}\n${nacp_version}\n")
add_custom_command(OUTPUT "${nacp}"
  COMMAND "${CANE_NACPTOOL}" --create "SafeHouse" "${CANE_SWITCH_AUTHOR}" "${nacp_version}" "${nacp}"
  DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/${cane_program}.nacp.txt" VERBATIM)
if(TARGET sly3_wamr)
  # The NRO is distributed as a single file.
  set(sly3_notice "${CMAKE_CURRENT_BINARY_DIR}/wamr-romfs/licenses/wamr/LICENSE.txt")
  configure_file("${root}/licenses/wamr/LICENSE.txt" "${sly3_notice}" COPYONLY)
  set(sly3_romfs "--romfsdir=${CMAKE_CURRENT_BINARY_DIR}/wamr-romfs")
endif()
add_custom_command(OUTPUT "${nro}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/nro"
  COMMAND "${CANE_ELF2NRO}" "$<TARGET_FILE:safehouse>" "${nro}" "--nacp=${nacp}" "--icon=${root}/platform/switch/icons/safehouse.jpg"
          ${sly3_romfs}
  DEPENDS safehouse "${nacp}" "${root}/platform/switch/icons/safehouse.jpg" ${sly3_notice} VERBATIM)
add_custom_target(nro ALL DEPENDS "${nro}")
