# The Android build (android/README.md): the launcher, the extractor, Sly 2 and Sly 3 as JNI shared libraries for the
# org.safehouse.android app. Included from CMakeLists.txt right after project() when the NDK toolchain is used; the
# desktop targets below it are never configured for Android. Adapted from ThiefRush's cmake/android.cmake.
# SDL2 replaces GLFW (platform/android/glfw_sdl.cpp keeps the GLFW API), OpenGL ES 3.2 replaces desktop GL
# (platform/android/gles_sly2.cpp), and the activities own the processes (platform/android/android_app.cpp).
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(NOT CMAKE_BUILD_TYPE)
 set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
if(NOT ANDROID_ABI MATCHES "^(arm64-v8a|x86_64)$")
 message(FATAL_ERROR "SafeHouse Android supports arm64-v8a and the x86_64 emulator ABI")
endif()
# (API 21, Android 5.0, since 2026-11-24: the launcher and the games on OpenGL ES; Vulkan from API 24 where the device
# has it, loaded at run time; newer functions are looked up at run time or guarded, android/README.md "Older Android")
if(ANDROID_PLATFORM_LEVEL LESS 21)
 message(FATAL_ERROR "SafeHouse Android requires API 21 or newer")
endif()
include(FetchContent)
find_package(Threads REQUIRED)

# ---- Locked NDK dependencies (scripts/android/bootstrap-dependencies.py)
set(CANE_ANDROID_DEPENDENCY_ROOT "${CMAKE_SOURCE_DIR}/build/android-deps/${ANDROID_ABI}/install"
 CACHE PATH "Native Android dependency installation for this ABI (SDL2, FAudio, FFmpeg)")
foreach(required lib/libSDL2.so lib/libFAudio.a lib/libavcodec.so lib/libavutil.so lib/libswscale.so)
 if(NOT EXISTS "${CANE_ANDROID_DEPENDENCY_ROOT}/${required}")
  message(FATAL_ERROR "Android ${ANDROID_ABI} dependency is missing: ${required}. Run python3 scripts/android/bootstrap-dependencies.py --abi ${ANDROID_ABI} first, or set CANE_ANDROID_DEPENDENCY_ROOT.")
 endif()
endforeach()
list(PREPEND CMAKE_PREFIX_PATH "${CANE_ANDROID_DEPENDENCY_ROOT}")
find_package(SDL2 2.30.11 EXACT CONFIG REQUIRED NO_DEFAULT_PATH
 PATHS "${CANE_ANDROID_DEPENDENCY_ROOT}/lib/cmake/SDL2" NO_CMAKE_FIND_ROOT_PATH)
add_library(cane_android_ffmpeg INTERFACE)
foreach(component avformat avcodec avutil swscale)
 add_library(cane_android_${component} SHARED IMPORTED GLOBAL)
 set_target_properties(cane_android_${component} PROPERTIES
  IMPORTED_LOCATION "${CANE_ANDROID_DEPENDENCY_ROOT}/lib/lib${component}.so"
  INTERFACE_INCLUDE_DIRECTORIES "${CANE_ANDROID_DEPENDENCY_ROOT}/include")
 target_link_libraries(cane_android_ffmpeg INTERFACE cane_android_${component})
endforeach()
add_library(FAudio-static STATIC IMPORTED GLOBAL)
set_target_properties(FAudio-static PROPERTIES
 IMPORTED_LOCATION "${CANE_ANDROID_DEPENDENCY_ROOT}/lib/libFAudio.a"
 INTERFACE_INCLUDE_DIRECTORIES "${CANE_ANDROID_DEPENDENCY_ROOT}/include"
 INTERFACE_LINK_LIBRARIES "SDL2::SDL2;log;android;m")

# ---- Shared platform layer
add_library(cane_platform INTERFACE)
target_include_directories(cane_platform BEFORE INTERFACE
 "${CMAKE_CURRENT_SOURCE_DIR}/platform/android"
 "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/include"
 "${CMAKE_CURRENT_SOURCE_DIR}/platform")
target_compile_definitions(cane_platform INTERFACE CANE_ANDROID SDL_MAIN_HANDLED GLFW_INCLUDE_NONE IMGUI_IMPL_OPENGL_ES3
 IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(cane_platform INTERFACE log android GLESv3 EGL)
# The PS2 code expects x86's signed char and unfused multiply-adds (as the aarch64 Linux build, CMakeLists.txt).
target_compile_options(cane_platform INTERFACE -fsigned-char -ffp-contract=off)
set(imgui_root "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/include/imgui")
add_library(cane_ui STATIC ${imgui_root}/imgui.cpp ${imgui_root}/imgui_draw.cpp ${imgui_root}/imgui_tables.cpp
 ${imgui_root}/imgui_widgets.cpp ${imgui_root}/imgui_impl_glfw.cpp ${imgui_root}/imgui_impl_opengl3.cpp
 ${imgui_root}/ImGuiFileDialog.cpp Libraries/glad/glad.c
 platform/android/glfw_sdl.cpp platform/android/android_app.cpp platform/android/gles_sly2.cpp)
target_link_libraries(cane_ui PUBLIC cane_platform SDL2::SDL2 ${CMAKE_DL_LIBS})
# Custom Vulkan drivers (Mesa Turnip on Adreno; platform/android/vulkan_driver.h, platform/vulkan/vk_loader.cpp):
# libadrenotools (BSD-2-Clause, Libraries/adrenotools) loads a driver package the player imported in place of the
# system's driver. arm64 only (the library's own limit); its hooks libhook_impl.so / libmain_hook.so are staged beside
# the games (scripts/android/build-package.py), as the library loads them from the app's native library folder.
if(ANDROID_ABI STREQUAL "arm64-v8a")
 add_subdirectory(Libraries/adrenotools)
 target_link_libraries(cane_ui PUBLIC adrenotools)
 target_compile_definitions(cane_ui PUBLIC CANE_ADRENOTOOLS=1)
 foreach(hook hook_impl main_hook file_redirect_hook gsl_alloc_hook)
  target_link_options(${hook} PRIVATE "-Wl,-z,max-page-size=16384")
  set_target_properties(${hook} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
 endforeach()
endif()
# The games and the launcher link "glfw" (Sly2-Release/CMakeLists.txt, cmake/prompts.cmake): the SDL shim.
add_library(glfw ALIAS cane_ui)

# CHD disc images (platform/disc_image.h): cane_chd, as on the desktop
include(cmake/chd.cmake)
target_link_libraries(cane_chd PUBLIC cane_platform)

# ---- cane-extractor (libcane-extractor.so; the extractor service runs its entry point)
add_library(cane-extractor SHARED "File Extractor/main.cpp" platform/android/native_entry.cpp)
set_source_files_properties("File Extractor/main.cpp" PROPERTIES COMPILE_DEFINITIONS main=cane_extractor_implementation)
target_compile_definitions(cane-extractor PRIVATE CANE_ANDROID_EXTRACTOR_ENTRY)
# Sly 1's level tools in the extractor's own process (cmake/sly1_pcbrx.cmake)
include(cmake/sly1_pcbrx.cmake)
target_link_libraries(cane-extractor PRIVATE cane_ui cane_chd sly1_pcbrx Threads::Threads)

# ---- The launcher (libsafehouse.so)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/generated/launcher_font.h" COMMAND ${CMAKE_COMMAND}
 -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/AtkinsonHyperlegible-Regular.ttf
 -DOUTPUT=${CMAKE_BINARY_DIR}/generated/launcher_font.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-font.cmake
 DEPENDS launcher/assets/AtkinsonHyperlegible-Regular.ttf cmake/embed-font.cmake VERBATIM)
add_library(cane-launcher SHARED launcher/main.cpp platform/android/native_entry.cpp
 "${CMAKE_BINARY_DIR}/generated/launcher_font.h")
set_target_properties(cane-launcher PROPERTIES OUTPUT_NAME safehouse)
set_source_files_properties(launcher/main.cpp PROPERTIES COMPILE_DEFINITIONS main=cane_launcher_main)
target_compile_definitions(cane-launcher PRIVATE CANE_ANDROID_LAUNCHER_ENTRY)
# ShadowNet's country flags (tools/make-flag-atlas.py)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/generated/launcher_flags.h" COMMAND ${CMAKE_COMMAND}
 -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/flags.png -DOUTPUT=${CMAKE_BINARY_DIR}/generated/launcher_flags.h
 -DSYMBOL=cane_flags -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-image.cmake DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/flags.png" cmake/embed-image.cmake VERBATIM)
target_sources(cane-launcher PRIVATE "${CMAKE_BINARY_DIR}/generated/launcher_flags.h")
target_link_libraries(cane-launcher PRIVATE cane_shadownet)
foreach(image logo icon)
 set(image_header "${CMAKE_BINARY_DIR}/generated/launcher_${image}.h")
 set(image_source "${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/safehouse-${image}.png")
 add_custom_command(OUTPUT "${image_header}" COMMAND ${CMAKE_COMMAND} -DSOURCE=${image_source} -DOUTPUT=${image_header}
  -DSYMBOL=cane_${image} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-image.cmake DEPENDS "${image_source}" cmake/embed-image.cmake VERBATIM)
 target_sources(cane-launcher PRIVATE "${image_header}")
endforeach()
include(${CMAKE_CURRENT_LIST_DIR}/developers.cmake)
cane_embed_developers(cane-launcher)
foreach(game sly1 sly2 sly3 sly4 hackpack)
 set(image_header "${CMAKE_BINARY_DIR}/generated/launcher_game_${game}.h")
 set(image_source "${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/games/${game}-logo.png")
 add_custom_command(OUTPUT "${image_header}" COMMAND ${CMAKE_COMMAND} -DSOURCE=${image_source} -DOUTPUT=${image_header}
  -DSYMBOL=cane_game_${game} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-image.cmake DEPENDS "${image_source}" cmake/embed-image.cmake VERBATIM)
 target_sources(cane-launcher PRIVATE "${image_header}")
endforeach()
foreach(game sly1 sly2 sly3 collection collection_adaptive)
 if(game STREQUAL "collection_adaptive")
  set(image_file "collection-adaptive")
 else()
  set(image_file "${game}-logo")
 endif()
 set(image_header "${CMAKE_BINARY_DIR}/generated/launcher_shortcut_${game}.h")
 set(image_source "${CMAKE_CURRENT_SOURCE_DIR}/launcher/assets/shortcut/${image_file}.png")
 add_custom_command(OUTPUT "${image_header}" COMMAND ${CMAKE_COMMAND} -DSOURCE=${image_source} -DOUTPUT=${image_header}
  -DSYMBOL=cane_shortcut_${game} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-image.cmake DEPENDS "${image_source}" cmake/embed-image.cmake VERBATIM)
 target_sources(cane-launcher PRIVATE "${image_header}")
endforeach()
set(SAFEHOUSE_VERSION "" CACHE STRING "Release version (x.y.z); empty for development builds")
set(safehouse_build_date "${SAFEHOUSE_BUILD_DATE}")
set(safehouse_commit "${CANE_GIT_HASH}")
find_program(GIT_EXECUTABLE git)
if(NOT safehouse_commit AND GIT_EXECUTABLE)
 execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short=8 HEAD
  OUTPUT_VARIABLE safehouse_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
configure_file(cmake/safehouse_version.h.in "${CMAKE_BINARY_DIR}/generated/safehouse_version.h" @ONLY)
target_include_directories(cane-launcher BEFORE PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(cane-launcher PRIVATE cane_ui cane_chd Threads::Threads)
# miniz: the Collection Style Launcher's PS3 menu files (launcher/collection/ps3menu.h, platform/ps3disc.h)
target_sources(cane-launcher PRIVATE Libraries/miniz/miniz.c)
target_include_directories(cane-launcher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/miniz")

# ---- Sly 2 (libSly2-Release.so; Sly2-Release/CMakeLists.txt's ANDROID branches)
add_subdirectory(Sly2-Release)
# ---- Sly 3 (libSly3-Release.so; Sly3-Release/CMakeLists.txt's ANDROID branches): the same app, its own library, run
# in the game process / tool service like Sly 2's (GameActivity / RuntimeToolService load the one the launcher names).
# OpenGL ES 3.2 as Sly 2's fallback; its Vulkan renderer on Android comes with the Sly 3 Vulkan work (SLY3_VULKAN).
option(CANE_BUILD_SLY3 "Build Sly 3 (Sly3-Release) into the Android app" ON)
set(cane_android_games Sly2-Release)
if(CANE_BUILD_SLY3)
 include(cmake/sly3-mobile.cmake)
 add_subdirectory(Sly3-Release)
 cane_mobile_sly3_launcher(cane-launcher)
 if(SLY_RUNTIME_BEHAVIOR AND TARGET sly3_wamr AND SLY3_ANDROID_SHADERC)
  include(cmake/sly3-shader-samples.cmake)
  cane_embed_sly3_shaders(cane-launcher weather)
 endif()
 list(APPEND cane_android_games Sly3-Release)
endif()

# ---- Sly 1 (libSly1-Release.so, from the Sly1/ submodule: cmake/sly1.cmake's cane_sly1_game): the same app, its own
# library, a flat window also on a headset (FlatGameActivity, as Sly 3). Vulkan only (the game's OpenGL 4.3 renderer has
# no OpenGL ES path): Sly 2's OpenGL-on-Vulkan layer with Sly 1's programs compiled at build time.
option(CANE_BUILD_SLY1 "Build Sly 1 (the Sly1/ submodule) into the Android app" ON)
if(CANE_BUILD_SLY1)
 include(cmake/sly1.cmake)
 add_library(Sly1-Release SHARED "${CMAKE_CURRENT_SOURCE_DIR}/platform/android/native_entry.cpp")
 cane_sly1_game(Sly1-Release)
 cane_sly1_renderer(Sly1-Release)
 if(NOT SLY1_VULKAN_BUILT)
  message(FATAL_ERROR "Sly 1 on Android needs its Vulkan renderer (glslangValidator and Python 3 at build time), or "
   "configure with -DCANE_BUILD_SLY1=OFF")
 endif()
 set_source_files_properties("${SLY1_GAME_DIR}/main.cpp" TARGET_DIRECTORY Sly1-Release PROPERTIES
  COMPILE_DEFINITIONS main=cane_sly1_main)
 set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/platform/android/native_entry.cpp" TARGET_DIRECTORY Sly1-Release
  PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
 target_compile_definitions(Sly1-Release PRIVATE CANE_ANDROID_GAME_ENTRY CANE_ANDROID_GAME_MAIN=cane_sly1_main
  CANE_SDL_RUMBLE)   # (the controllers' motors through SDL: Input.cpp, platform/pad_rumble.h)
 target_compile_options(Sly1-Release PRIVATE
  "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/platform/android/sly_android_compat.h>")
 # (the GLFW shim and Dear ImGui: cane_ui; movies: FFmpeg; sound: upstream's XAudio2-on-FAudio, FAudio on SDL2)
 target_link_libraries(Sly1-Release PRIVATE cane_ui cane_android_ffmpeg FAudio-static SDL2::SDL2 Threads::Threads)
 # (the game's option tables are millions of pointers: 53 MB of relocations unpacked; Android's packed format, API 23+)
 target_link_options(Sly1-Release PRIVATE "-Wl,--pack-dyn-relocs=android")
 list(APPEND cane_android_games Sly1-Release)
endif()

# ---- Bentley's Hackpack (libBentley-Release.so; Bentley-Release/CMakeLists.txt's ANDROID branch; on by default,
# scripts/android/build-package.py --no-bentley leaves it out): the installer in cane-extractor (the PSN
# .pkg + .rap or an RPCS3 folder, with the player's key file), the launcher's dev entry, and the game in a flat window
# (FlatGameActivity, as Sly 1 / 3). Vulkan with OpenGL ES 3.2 as the fallback (platform/render/gles_sly1.h, the GL 4.3
# programs translated). Bentley-Release/notes/ANDROID.md.
if(CANE_BUILD_BENTLEY)
 target_compile_definitions(cane-extractor PRIVATE CANE_HACKPACK=1)
 target_sources(cane-extractor PRIVATE Libraries/miniz/miniz.c)
 target_include_directories(cane-extractor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/miniz")
 target_link_libraries(cane-extractor PRIVATE ape-common)
 target_compile_definitions(cane-launcher PRIVATE CANE_HACKPACK=1)
 # the public PS3 constants built in (File Extractor/hackpack/hp_keys_builtin.h; CMakeLists.txt's option)
 if(CANE_HACKPACK_BUILTIN_KEYS)
  target_compile_definitions(cane-extractor PRIVATE CANE_HACKPACK_BUILTIN_KEYS=1)
  target_compile_definitions(cane-launcher PRIVATE CANE_HACKPACK_BUILTIN_KEYS=1)
 endif()
 add_subdirectory(ape-common/physics EXCLUDE_FROM_ALL)
 add_subdirectory(Bentley-Release/physics EXCLUDE_FROM_ALL)
 include(ape-common/agl/agl.cmake)
 if(NOT BENTLEY_GLSLANG)
  message(FATAL_ERROR "Bentley's Hackpack on Android needs its Vulkan renderer (glslangValidator and Python 3 at build time)")
 endif()
 add_subdirectory(ape-common/audio EXCLUDE_FROM_ALL)
 add_subdirectory(Bentley-Release/audio EXCLUDE_FROM_ALL)
 add_subdirectory(Bentley-Release)
 list(APPEND cane_android_games Bentley-Release)
endif()

include(cmake/prompts.cmake OPTIONAL)
include(cmake/launcher_ui.cmake OPTIONAL)
foreach(target cane-launcher cane-extractor ${cane_android_games})
 target_link_options(${target} PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined"
  "-Wl,--wrap=exit" "-Wl,--wrap=_exit" "-Wl,--wrap=_Exit")   # (native_entry.cpp: the exit code reaches the launcher)
endforeach()
