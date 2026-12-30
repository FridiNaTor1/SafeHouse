# The pinned WAMR 2.4.6 uses the Windows x64 calling convention for every
# Windows target. MinGW ARM64 needs the standard AArch64 argument layout
# (x0-x7 and d0-d7 with independent indices), and COFF rejects ELF .type.
# Adapt only these two files in the build tree. Keep the verified checkout clean.
function(sly3_wamr_winarm64)
  set(common "${WAMR_ROOT_DIR}/core/iwasm/common")
  set(runtime "${common}/wasm_runtime_common.c")
  set(bridge "${common}/arch/invokeNative_aarch64.s")
  if(NOT runtime IN_LIST WAMR_RUNTIME_LIB_SOURCE OR NOT bridge IN_LIST WAMR_RUNTIME_LIB_SOURCE)
    message(FATAL_ERROR "Unexpected WAMR sources for Windows ARM64")
  endif()
  file(READ "${runtime}" c)
  file(READ "${bridge}" asm)
  string(REPLACE "\r\n" "\n" c "${c}")
  string(REPLACE "\r\n" "\n" asm "${asm}")
  # Only change the two register-selection conditions. Windows API
  # selection and the pinned AArch64 instruction sequence stay intact.
  set(win "#if defined(_WIN32) || defined(_WIN32_)")
  set(x64 "#if ((defined(_WIN32) || defined(_WIN32_)) && !defined(BUILD_TARGET_AARCH64))")
  foreach(tail IN ITEMS "\n#define MAX_REG_FLOATS 4" " || defined(BUILD_TARGET_RISCV64_LP64)")
    string(FIND "${c}" "${win}${tail}" found)
    if(found EQUAL -1)
      message(FATAL_ERROR "Unexpected WAMR register layout for Windows ARM64")
    endif()
    string(REPLACE "${win}${tail}" "${x64}${tail}" c "${c}")
  endforeach()
  string(REPLACE "        .type  invokeNative, function\n" "" asm "${asm}")
  if(asm MATCHES "[.]type")
    message(FATAL_ERROR "Unexpected WAMR assembly for Windows ARM64")
  endif()
  set(out "${CMAKE_CURRENT_BINARY_DIR}/wamr-winarm64")
  file(CONFIGURE OUTPUT "${out}/wasm_runtime_common.c" CONTENT "${c}" @ONLY)
  file(CONFIGURE OUTPUT "${out}/invokeNative_aarch64.S" CONTENT "${asm}" @ONLY)
  list(REMOVE_ITEM WAMR_RUNTIME_LIB_SOURCE "${runtime}" "${bridge}")
  list(APPEND WAMR_RUNTIME_LIB_SOURCE "${out}/wasm_runtime_common.c" "${out}/invokeNative_aarch64.S")
  set(WAMR_RUNTIME_LIB_SOURCE "${WAMR_RUNTIME_LIB_SOURCE}" PARENT_SCOPE)
endfunction()

sly3_wamr_winarm64()
