# Android, iOS and Switch use the same permission gate. Keep the three
# capabilities in step, including when a parent option is explicitly disabled.
include("${CMAKE_CURRENT_LIST_DIR}/sly3-guest-platform.cmake")
include(CMakeDependentOption)
option(SLY_RUNTIME "Build the Sly 3 native service host" ON)
cmake_dependent_option(SLY_RUNTIME_WASM "Build the metered WAMR adapter for Sly 3" ON "SLY_RUNTIME;SLY3_GUEST_PLATFORM" OFF)
cmake_dependent_option(SLY_RUNTIME_BEHAVIOR "Enable approved format 3 packages" ON "SLY_RUNTIME_WASM" OFF)
# Earlier mobile builds offered data-only gadgets. Keep existing installations usable.
if(SLY_RUNTIME_BEHAVIOR)
  option(SLY_LEGACY_GADGETS "Also support Alpha data-only and behavior.1 gadgets" ON)
else()
  set(SLY_LEGACY_GADGETS ON)
endif()

function(cane_mobile_sly3_launcher target)
  include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/sly3-jetpack.cmake")
  if(SLY_RUNTIME_BEHAVIOR AND TARGET sly3_wamr)
    # The launcher checks files and records consent. Only the game links WAMR.
    set(reader "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/editor/mod_guest.cpp")
    target_sources(${target} PRIVATE "${reader}")
    target_compile_definitions(${target} PRIVATE CANE_MOBILE_GUEST=1)
    set_property(SOURCE "${reader}" APPEND PROPERTY COMPILE_DEFINITIONS SLY_RUNTIME_BEHAVIOR=1)
    if(ANDROID OR CANE_IOS)
      set(lang_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../launcher/editor/lang")
      file(GLOB lang_files CONFIGURE_DEPENDS "${lang_dir}/*.json")
      set(lang_header "${CMAKE_BINARY_DIR}/generated/launcher_editor_lang.h")
      set(embed "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/embed-lang.cmake")
      add_custom_command(OUTPUT "${lang_header}"
        COMMAND "${CMAKE_COMMAND}" "-DDIR=${lang_dir}" "-DOUTPUT=${lang_header}" -DPREFIX=cane_editor_lang -P "${embed}"
        DEPENDS ${lang_files} "${embed}" VERBATIM)
      target_sources(${target} PRIVATE "${lang_header}")
    endif()
    cane_embed_sly3_jetpack(${target} GUEST)
  else()
    cane_embed_sly3_jetpack(${target})
  endif()
endfunction()
