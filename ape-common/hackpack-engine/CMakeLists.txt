# The Hackpack's engine layer as the static library hackpack-engine (engine.cmake): Bentley-Release (main.cpp and its
# dev tools) and Sly4-Release (its hacking missions: ape-common/minigames/hackpack_guest.h) link it. Added by
# Bentley-Release/CMakeLists.txt, or by Sly4-Release/install.cmake in a build without the Hackpack.
include("${CMAKE_CURRENT_LIST_DIR}/engine.cmake")
add_library(hackpack-engine STATIC ${hackpack_engine_sources})
hackpack_engine_setup(hackpack-engine SOURCES)
