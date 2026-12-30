# Ship a single PAL + USA sample. Guest-capable launchers keep the normal review
# path. Classic targets get the same art, sound and the native flight behavior.
function(cane_embed_sly3_jetpack target)
 option(CANE_BUNDLE_SLY3_JETPACK "Bundle the removable Sly 3 Jetpack sample" ON)
 if(NOT CANE_BUNDLE_SLY3_JETPACK)
  return()
 endif()
 find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
 set(project_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
 set(samples "${project_root}/downloads/slyforge-sdk/samples/astra-jetpack-pro")
 set(script "${project_root}/scripts/sly3")
 set(flavor classic)
 set(args)
 if(ARGV1 STREQUAL "GUEST")
  set(flavor guest)
  list(APPEND args --guest)
  target_compile_definitions(${target} PRIVATE CANE_JETPACK_GUEST=1)
 endif()
 # The launcher and the installation tests link the same sample bytes.
 set(bundle "cane_jetpack_${flavor}")
 if(NOT TARGET ${bundle})
  set(source "${CMAKE_CURRENT_BINARY_DIR}/generated/jetpack_${flavor}.cpp")
  add_custom_command(OUTPUT "${source}"
   COMMAND "${Python3_EXECUTABLE}" -B "${script}/embed_jetpack.py" --samples "${samples}" --cpp "${source}" ${args}
   DEPENDS "${script}/embed_jetpack.py" "${script}/jetpack_classic.py"
           "${samples}/dist/astra-jetpack-pro.sly3mod"
   VERBATIM)
  add_library(${bundle} OBJECT "${source}")
  set_target_properties(${bundle} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_features(${bundle} PRIVATE cxx_std_20)
 endif()
 target_sources(${target} PRIVATE $<TARGET_OBJECTS:${bundle}>)
 target_compile_definitions(${target} PRIVATE CANE_BUNDLED_JETPACK=1)
endfunction()
