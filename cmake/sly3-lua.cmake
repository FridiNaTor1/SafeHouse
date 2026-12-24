# Lua 5.4.9 (MIT, licenses/lua.txt) for Sly 3's script mods (Sly3-Release/modlua.cpp, modlua_sandbox.cpp): a static library, linked into
# the game on every platform (Sly3-Release/CMakeLists.txt; cmake/Switch.cmake, which lists the games' sources itself).
# Offline: -DFETCHCONTENT_SOURCE_DIR_CANE_LUA=<the unpacked lua-5.4.9>.
include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(cane_lua
  URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
  URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6)
FetchContent_MakeAvailable(cane_lua)
file(GLOB cane_lua_sources "${cane_lua_SOURCE_DIR}/src/*.c")
# Scripts get no files, programs, modules or debugger, so those libraries are not built (some platforms have no system()).
list(FILTER cane_lua_sources EXCLUDE REGEX "/(lua|luac|linit|liolib|loslib|loadlib|ldblib|lcorolib)\\.c$")
# A pattern can run for hours in one call: a copy of the string library charges the script's budget (modlua_sandbox.cpp).
get_filename_component(cane_lua_user "${CMAKE_CURRENT_LIST_DIR}/../Sly3-Release" ABSOLUTE)
include("${CMAKE_CURRENT_LIST_DIR}/sly3-lua-limits.cmake")
sly3_lua_limit_patterns("${cane_lua_SOURCE_DIR}/src/lstrlib.c" "${CMAKE_CURRENT_BINARY_DIR}/sly3-lua/lstrlib.c")
list(FILTER cane_lua_sources EXCLUDE REGEX "/lstrlib\\.c$")
add_library(cane_sly3_lua STATIC ${cane_lua_sources} "${CMAKE_CURRENT_BINARY_DIR}/sly3-lua/lstrlib.c" "${cane_lua_user}/modlua_sandbox.cpp")
target_compile_features(cane_sly3_lua PRIVATE cxx_std_20)
set_target_properties(cane_sly3_lua PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(cane_sly3_lua PRIVATE "${cane_lua_SOURCE_DIR}/src")
# Only these files see Lua's headers: their names are too general for the whole game.
set_property(SOURCE "${cane_lua_user}/modlua.cpp" "${cane_lua_user}/modlua_sandbox.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${cane_lua_SOURCE_DIR}/src")
