# Run with ordinary host CTest. No disc, SDK, application install, or real user profile required.
add_executable(sly3-switch-storage-tests scripts/test-switch-image.cpp)
target_link_libraries(sly3-switch-storage-tests PRIVATE cane_platform)
add_test(NAME sly3-switch-storage COMMAND sly3-switch-storage-tests)

find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND AND SLY3N_GLSLANG AND SLY3_VULKAN)
 add_test(NAME sly3-vulkan-sampling COMMAND "${Python3_EXECUTABLE}" -B
  "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sly3/test_vulkan_bindless.py" --glslang "${SLY3N_GLSLANG}")
endif()

if(TARGET cane-launcher AND CANE_BUNDLE_SLY3_JETPACK)
 foreach(flavor IN ITEMS classic guest mobile)
  set(test_target "sly3-library-${flavor}-tests")
  add_executable(${test_target} scripts/sly3/test_mod_library.cpp Libraries/miniz/miniz.c)
  target_include_directories(${test_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/miniz")
  target_link_libraries(${test_target} PRIVATE cane_platform)
  if(flavor STREQUAL "mobile")
   # Use the handheld launcher path with the real v3 reader, without a game or an interpreter.
   set(package_mode GUEST)
   target_sources(${test_target} PRIVATE launcher/editor/mod_guest.cpp)
   target_compile_definitions(${test_target} PRIVATE CANE_MOBILE_GUEST=1 SLY_RUNTIME_BEHAVIOR=1)
   include("${CMAKE_CURRENT_LIST_DIR}/sly3-shader-samples.cmake")
   cane_embed_sly3_shaders(${test_target} weather)
  else()
   string(TOUPPER "${flavor}" package_mode)
  endif()
  cane_embed_sly3_jetpack(${test_target} ${package_mode})
  add_test(NAME sly3-library-${flavor} COMMAND "${Python3_EXECUTABLE}" -B
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sly3/check_bundled.py" "$<TARGET_FILE:${test_target}>")
 endforeach()
endif()
