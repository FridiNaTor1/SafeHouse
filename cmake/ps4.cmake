# OpenOrbis PS4 configuration.
#
# This deliberately exposes the verified USB/VideoOut diagnostic as a CMake
# target. It does not pretend that the desktop Sly 3 runtime is already a PS4
# target: the game still depends on GLFW/desktop services and has no PS4 entry
# point or authorized package signer in this tree.

if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "CANE_PS4 requires a Linux host with the OpenOrbis tools")
endif()

set(OO_PS4_TOOLCHAIN "$ENV{OO_PS4_TOOLCHAIN}" CACHE PATH
    "OpenOrbis PS4 toolchain root (must contain link.x and include/orbis)")
if(NOT OO_PS4_TOOLCHAIN OR NOT EXISTS "${OO_PS4_TOOLCHAIN}/link.x" OR
   NOT EXISTS "${OO_PS4_TOOLCHAIN}/include/orbis/Pad.h")
  message(FATAL_ERROR
    "Set OO_PS4_TOOLCHAIN to an OpenOrbis toolchain containing link.x and include/orbis/Pad.h")
endif()

set(SAFEHOUSE_PS4_DRIVER_ROOT "${CMAKE_BINARY_DIR}/ps4-driver" CACHE PATH
    "Directory containing the previously built PS4 RADV libraries")
if(NOT EXISTS "${SAFEHOUSE_PS4_DRIVER_ROOT}/lib/radv.o")
  message(FATAL_ERROR
    "Missing ${SAFEHOUSE_PS4_DRIVER_ROOT}/lib/radv.o; run the pinned PS4 driver build first")
endif()

find_program(SAFEHOUSE_PS4_BASH bash REQUIRED)
find_program(SAFEHOUSE_PS4_PYTHON python3 REQUIRED)
find_program(SAFEHOUSE_PS4_GLSLANG glslangValidator REQUIRED)
option(SAFEHOUSE_PS4_BUILD_PKG "Build the OpenOrbis diagnostic PKG" ON)
if(SAFEHOUSE_PS4_BUILD_PKG)
  find_program(SAFEHOUSE_PS4_CREATE_FSELF create-fself HINTS "${OO_PS4_TOOLCHAIN}/bin/linux" REQUIRED)
  find_program(SAFEHOUSE_PS4_CREATE_GP4 create-gp4 HINTS "${OO_PS4_TOOLCHAIN}/bin/linux" REQUIRED)
  find_program(SAFEHOUSE_PS4_PKGTOOL PkgTool.Core HINTS "${OO_PS4_TOOLCHAIN}/bin/linux" REQUIRED)
endif()

set(SAFEHOUSE_PS4_KIT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../build/ps4-kit" CACHE PATH
    "PS4 Kit checkout containing gpu/ps4_vk_wsi.cpp and its headers")
if(NOT EXISTS "${SAFEHOUSE_PS4_KIT_ROOT}/gpu/ps4_vk_wsi.cpp")
  message(FATAL_ERROR
    "Missing ${SAFEHOUSE_PS4_KIT_ROOT}/gpu/ps4_vk_wsi.cpp; fetch the pinned PS4 Kit before configuring")
endif()

set(SAFEHOUSE_PS4_BUILD_ROOT "${CMAKE_BINARY_DIR}/ps4-build" CACHE PATH
    "Output directory for the PS4 port-check and package-input artifacts")
file(MAKE_DIRECTORY "${SAFEHOUSE_PS4_BUILD_ROOT}")

set(_ps4_env
  "BUILD_ROOT=${SAFEHOUSE_PS4_BUILD_ROOT}"
  "OPENORBIS=${OO_PS4_TOOLCHAIN}"
  "PSB=${SAFEHOUSE_PS4_DRIVER_ROOT}"
  "PS4_KIT_ROOT=${SAFEHOUSE_PS4_KIT_ROOT}"
  "GLSLANG_VALIDATOR=${SAFEHOUSE_PS4_GLSLANG}"
  "CREATE_FSELF=${SAFEHOUSE_PS4_CREATE_FSELF}"
  "CREATE_GP4=${SAFEHOUSE_PS4_CREATE_GP4}"
  "PKGTOOL_CORE=${SAFEHOUSE_PS4_PKGTOOL}"
  "GITHUB_SHA=${CANE_GIT_HASH}")
set(_ps4_package_step)
set(_ps4_package_dependency)
if(SAFEHOUSE_PS4_BUILD_PKG)
  set(_ps4_package_step
    COMMAND ${CMAKE_COMMAND} -E env ${_ps4_env}
            "${SAFEHOUSE_PS4_BASH}" "${CMAKE_SOURCE_DIR}/scripts/playstation/package-openorbis.sh")
  set(_ps4_package_dependency "${CMAKE_SOURCE_DIR}/scripts/playstation/package-openorbis.sh")
endif()

add_custom_command(
  OUTPUT "${SAFEHOUSE_PS4_BUILD_ROOT}/ps4-package-input/SafeHouse-PS4-USB-Test.elf"
  COMMAND ${CMAKE_COMMAND} -E env ${_ps4_env}
          "${SAFEHOUSE_PS4_BASH}" "${CMAKE_SOURCE_DIR}/scripts/playstation/check-port.sh" ps4
  COMMAND ${CMAKE_COMMAND} -E env ${_ps4_env}
          "${SAFEHOUSE_PS4_BASH}" "${CMAKE_SOURCE_DIR}/scripts/playstation/link-probe.sh"
  COMMAND ${CMAKE_COMMAND} -E env ${_ps4_env}
          "${SAFEHOUSE_PS4_BASH}" "${CMAKE_SOURCE_DIR}/scripts/playstation/package-input.sh"
  ${_ps4_package_step}
  COMMAND ${CMAKE_COMMAND} -E echo
          "PS4 package input is ready; any PKG is diagnostic-only, not the full SafeHouse game."
  DEPENDS
    "${CMAKE_SOURCE_DIR}/scripts/playstation/check-port.sh"
    "${CMAKE_SOURCE_DIR}/scripts/playstation/link-probe.sh"
    "${CMAKE_SOURCE_DIR}/scripts/playstation/package-input.sh"
    ${_ps4_package_dependency}
    "${CMAKE_SOURCE_DIR}/scripts/playstation/videoout_probe.cpp"
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  VERBATIM)

add_custom_target(SafeHouse-PS4-PackageInput ALL
  DEPENDS "${SAFEHOUSE_PS4_BUILD_ROOT}/ps4-package-input/SafeHouse-PS4-USB-Test.elf")
set_property(TARGET SafeHouse-PS4-PackageInput PROPERTY DESCRIPTION
  "Build the verified OpenOrbis PS4 diagnostic and package-input manifest")

message(STATUS "SafeHouse PS4: OpenOrbis diagnostic target enabled")
message(STATUS "SafeHouse PS4: package output is ${SAFEHOUSE_PS4_BUILD_ROOT}/ps4-package-input")
