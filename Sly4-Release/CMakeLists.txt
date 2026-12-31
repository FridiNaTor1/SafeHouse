# Sly4-Release: Sly Cooper: Thieves in Time as a native port on the shared Sanzaru engine (ape-common), like
# Bentley-Release. In development (CANE_BUILD_SLY4, off by default). Built from
# install.cmake with CANE_BUILD_GAME on Linux for now. Sources: main.cpp, game/ (GameApp, the startup, the front end,
# the levels), install/ (the launcher's installer and the installation's formats). notes/PLAN.md.
get_target_property(agl_definitions ape-agl INTERFACE_COMPILE_DEFINITIONS)
if(NOT "CANE_VULKAN=1" IN_LIST agl_definitions)
  message(FATAL_ERROR "Sly4-Release requires Agl's Vulkan backend")
endif()
set(root "${CMAKE_CURRENT_SOURCE_DIR}/..")
file(GLOB sly4_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/game/*.cpp")
add_executable(Sly4-Release ${sly4_sources} "${CMAKE_CURRENT_SOURCE_DIR}/install/cooked_havok.cpp"
  "${root}/Libraries/miniz/miniz.c")
target_compile_definitions(Sly4-Release PRIVATE CANE_PRIVATE_PS3_TOOLS=1 GLFW_INCLUDE_NONE)
target_include_directories(Sly4-Release PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/game"
  "${CMAKE_CURRENT_SOURCE_DIR}/install" ${sly4_archive_includes} "${root}/platform/vulkan" "${root}/File Extractor")
target_link_libraries(Sly4-Release PRIVATE ape-world ape-gui ape-audio ape-physics-native ape-trophies)
if(TARGET cane_shadownet)
  target_link_libraries(Sly4-Release PRIVATE cane_shadownet)   # (ShadowNet Cross-Saves: game/cloud.cpp, shadownet/)
endif()
# the hacking missions: the shared minigames on the Hackpack's engine layer (the hackpack-engine library in ape-common/hackpack-engine,
# ape-common/minigames/hackpack_guest.h); without it a mission is skipped
if(TARGET hackpack-engine)
  target_link_libraries(Sly4-Release PRIVATE hackpack-engine)
  target_compile_definitions(Sly4-Release PRIVATE SLY4_HACKPACK_GUEST=1)
  target_include_directories(Sly4-Release PRIVATE "${root}/ape-common")
endif()
# the pads' motors through SDL (game/rumble.h, platform/pad_rumble.h; input stays on GLFW)
if(TARGET SDL2::SDL2)
  target_link_libraries(Sly4-Release PRIVATE SDL2::SDL2)
  target_compile_definitions(Sly4-Release PRIVATE CANE_SDL_RUMBLE SDL_MAIN_HANDLED)
endif()
include("${root}/cmake/ffmpeg.cmake")
cane_link_ffmpeg(Sly4-Release avformat avcodec swscale avutil)
if(MSVC)
  target_compile_options(Sly4-Release PRIVATE /W3)
else()
  target_compile_options(Sly4-Release PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
set_target_properties(Sly4-Release PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
install(TARGETS Sly4-Release RUNTIME DESTINATION bin)
if(BUILD_TESTING)
  # the save format (game/save.h): round trip, checksum, the .bak fallback; no installation needed
  add_test(NAME sly4-save COMMAND Sly4-Release --save-selftest "${CMAKE_BINARY_DIR}/sly4-save-test")
endif()

# the hacking mission route (notes/PROGRESS.md): Paris Streets from the "Bentley: Hacking" goal, the console
# used, System Cracker01 played and won on the Hackpack's engine, Paris back at the job's next goal; headless (software
# Vulkan), the goal and minigame autoplays. Register with -DSLY4_TEST_INSTALL=<a Sly 4 install (asset version 3)>.
set(SLY4_TEST_INSTALL "" CACHE PATH "Sly 4 install (installation.json + data/) for the route tests")
if(BUILD_TESTING AND TARGET hackpack-engine AND SLY4_TEST_INSTALL AND EXISTS "${SLY4_TEST_INSTALL}/data/index.hpi")
  set(route_dir "${CMAKE_BINARY_DIR}/sly4-route/mission")
  add_test(NAME sly4-paris-mission
           COMMAND Sly4-Release --headless --fixed-step --size 320x180 --level Paris/Streets --goal "Bentley: Hacking"
                   --frames 2400 --data-dir "${SLY4_TEST_INSTALL}" --user-dir "${route_dir}/user")
  set_tests_properties(sly4-paris-mission PROPERTIES TIMEOUT 1200
    PASS_REGULAR_EXPRESSION "mission System Cracker01 won: back to Paris/Streets at Bentley Outro Murray Intro"
    ENVIRONMENT "SLY4_GOAL_AUTOPLAY=1;BENTLEY_SC_AUTOPLAY=1;HOME=${route_dir}/home;XDG_CONFIG_HOME=${route_dir}/home/.config;XDG_DATA_HOME=${route_dir}/home/.local/share;XDG_CACHE_HOME=${route_dir}/home/.cache;XDG_STATE_HOME=${route_dir}/home/.local/state;SDL_AUDIODRIVER=dummy;MESA_SHADER_CACHE_DISABLE=1;LP_NUM_THREADS=2")
endif()

# trophies (docs/TROPHIES.md): the Breakout job's "Free Rioichi!" goal completed on autoplay runs the director's
# GiveAward AwardName="JapanMeetRioichi" (Scripts/Awards.xmb Number 1): trophy 1 earned
if(BUILD_TESTING AND SLY4_TEST_INSTALL AND EXISTS "${SLY4_TEST_INSTALL}/data/index.hpi")
  set(award_dir "${CMAKE_BINARY_DIR}/sly4-route/award")
  add_test(NAME sly4-trophy-award
           COMMAND Sly4-Release --headless --fixed-step --size 320x180 --level Japan/Prison --job Japan_Breakout
                   --goal "Free Rioichi!" --frames 1400 --data-dir "${SLY4_TEST_INSTALL}" --user-dir "${award_dir}/user")
  add_test(NAME sly4-trophy-award-clean COMMAND "${CMAKE_COMMAND}" -E rm -rf "${award_dir}/user")
  set_tests_properties(sly4-trophy-award-clean PROPERTIES FIXTURES_SETUP sly4-trophy-clean)
  set_tests_properties(sly4-trophy-award PROPERTIES TIMEOUT 900 PASS_REGULAR_EXPRESSION "awards: JapanMeetRioichi"
    FIXTURES_REQUIRED sly4-trophy-clean
    ENVIRONMENT "SLY4_GOAL_AUTOPLAY=1;HOME=${award_dir}/home;XDG_CONFIG_HOME=${award_dir}/home/.config;XDG_DATA_HOME=${award_dir}/home/.local/share;XDG_CACHE_HOME=${award_dir}/home/.cache;XDG_STATE_HOME=${award_dir}/home/.local/state;SDL_AUDIODRIVER=dummy;MESA_SHADER_CACHE_DISABLE=1;LP_NUM_THREADS=2")
endif()
