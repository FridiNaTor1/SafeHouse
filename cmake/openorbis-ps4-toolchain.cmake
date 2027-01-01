# Minimal OpenOrbis toolchain description used by the SafeHouse PS4 CMake
# diagnostic target. The final ELF link remains in scripts/playstation/link-probe.sh
# because it must use OpenOrbis' linker script and PS4 system libraries explicitly.

set(CMAKE_SYSTEM_NAME FreeBSD)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(OO_PS4_TOOLCHAIN "$ENV{OO_PS4_TOOLCHAIN}" CACHE PATH
    "OpenOrbis PS4 toolchain root")
if(NOT OO_PS4_TOOLCHAIN)
  message(FATAL_ERROR "Set OO_PS4_TOOLCHAIN to the OpenOrbis toolchain root")
endif()

set(CMAKE_C_COMPILER clang-18 CACHE FILEPATH "OpenOrbis C compiler")
set(CMAKE_CXX_COMPILER clang++-18 CACHE FILEPATH "OpenOrbis C++ compiler")
set(CMAKE_C_COMPILER_TARGET x86_64-pc-freebsd12-elf)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-freebsd12-elf)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_POSITION_INDEPENDENT_CODE OFF CACHE BOOL
    "OpenOrbis uses the PS4 link script for the final executable" FORCE)
set(CMAKE_C_FLAGS_INIT
    "--target=x86_64-pc-freebsd12-elf -fPIC -march=btver2 -D_BSD_SOURCE=1 -isystem${OO_PS4_TOOLCHAIN}/include")
set(CMAKE_CXX_FLAGS_INIT
    "--target=x86_64-pc-freebsd12-elf -fPIC -march=btver2 -D_BSD_SOURCE=1 -nostdinc++ -isystem${OO_PS4_TOOLCHAIN}/include/c++/v1 -isystem${OO_PS4_TOOLCHAIN}/include")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-nostdlib -fuse-ld=lld -Wl,-m,elf_x86_64 -Wl,-pie -Wl,--script=${OO_PS4_TOOLCHAIN}/link.x")
