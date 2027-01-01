# Sanzaru Agl render layer and shader families, built on SafeHouse's platform backends.
set(agl_dir "${CMAKE_CURRENT_LIST_DIR}")
set(agl_shaders_path "ape-common/agl/shaders")
set(agl_gen "${CMAKE_BINARY_DIR}/agl-generated")
file(MAKE_DIRECTORY "${agl_gen}")
file(GLOB agl_shaders CONFIGURE_DEPENDS "${agl_dir}/shaders/*.vert" "${agl_dir}/shaders/*.frag")
# the GLSL for the OpenGL path (compiled at run time with the variant's #defines)
add_custom_command(OUTPUT "${agl_gen}/agl_shaders.h"
 COMMAND ${CMAKE_COMMAND} -DSOURCE=${agl_dir}/shaders -DOUTPUT=${agl_gen}/agl_shaders.h
         -DFUNCTION=AglEmbeddedShader -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-shaders.cmake
 DEPENDS ${agl_shaders} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-shaders.cmake VERBATIM)
add_library(ape-agl STATIC
 "${agl_dir}/agl_level.cpp" "${agl_dir}/agl_families.cpp" "${agl_dir}/agl_frame.cpp"
 "${agl_dir}/agl_fx.cpp" "${agl_dir}/agl_outline.cpp" "${agl_dir}/agl_parallel.cpp" "${agl_dir}/render2d.cpp" "${agl_dir}/headless.cpp"
 "${agl_gen}/agl_shaders.h"
 "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_game.cpp"
 "${CMAKE_CURRENT_SOURCE_DIR}/platform/render/gl_vertex_storage.cpp")
target_include_directories(ape-agl PUBLIC "${agl_dir}/.." PRIVATE "${agl_gen}" "${CMAKE_CURRENT_SOURCE_DIR}/platform")
target_link_libraries(ape-agl PUBLIC cane_ui ape-common Threads::Threads)
if(APPLE)
 target_link_libraries(ape-agl PUBLIC cane_gl_metal)
 find_program(BENTLEY_METAL_GLSLANG NAMES glslangValidator glslang REQUIRED)
 find_program(BENTLEY_SPIRV_CROSS NAMES spirv-cross REQUIRED)
 find_package(Python3 REQUIRED COMPONENTS Interpreter)
 if(CANE_IOS)
  set(bentley_metal_platform --ios)
 endif()
 add_custom_command(OUTPUT "${agl_gen}/metal_programs.cpp"
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/metal_shaders.py --source ${CMAKE_CURRENT_SOURCE_DIR}
          --game "${agl_shaders_path}" --output ${agl_gen} --glslang ${BENTLEY_METAL_GLSLANG}
          --spirv-cross ${BENTLEY_SPIRV_CROSS} ${bentley_metal_platform}
  DEPENDS ${agl_shaders} cmake/metal_shaders.py cmake/switch_shaders.py cmake/vulkan_shaders.py VERBATIM)
 set(prebuilt "${CMAKE_CURRENT_SOURCE_DIR}/platform/metal/prebuilt_programs.mm")
 target_sources(ape-agl PRIVATE "${agl_gen}/metal_programs.cpp" "${prebuilt}")
 target_include_directories(ape-agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/metal")
 set_property(SOURCE "${prebuilt}" TARGET_DIRECTORY ape-agl APPEND PROPERTY COMPILE_OPTIONS "-fobjc-arc")
endif()
# Android: OpenGL ES 3.2 / 3.1 as the fallback when Vulkan is missing or fails (as Sly 1's): the GL 4.3 calls mapped and the
# programs translated by platform/render/gles_sly1.cpp (agl_frame.cpp compile / OpenWindow)
if(ANDROID)
 target_sources(ape-agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/render/gles_sly1.cpp")
 target_compile_definitions(ape-agl PUBLIC CANE_GLES1=1)
endif()
target_compile_features(ape-agl PUBLIC cxx_std_20)
if(NOT NINTENDO_SWITCH AND (WIN32 OR ANDROID OR (UNIX AND NOT APPLE)))
 find_program(BENTLEY_GLSLANG NAMES glslangValidator glslang)
 find_package(Python3 COMPONENTS Interpreter QUIET)
 if(BENTLEY_GLSLANG AND Python3_Interpreter_FOUND)
  set(bentley_vk_out "${agl_gen}/vk")
  file(MAKE_DIRECTORY "${bentley_vk_out}")
  add_custom_command(OUTPUT "${bentley_vk_out}/vk_shaders.cpp"
   COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vulkan_shaders.py --source ${CMAKE_CURRENT_SOURCE_DIR}
           --output ${bentley_vk_out} --glslang ${BENTLEY_GLSLANG} --game "${agl_shaders_path}"
   DEPENDS ${agl_shaders} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vulkan_shaders.py ${CMAKE_CURRENT_SOURCE_DIR}/cmake/switch_shaders.py
           ${CMAKE_CURRENT_SOURCE_DIR}/cmake/glsl_fuse.py VERBATIM)
  target_sources(ape-agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/gl_vulkan.cpp"
   "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_loader.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_compat.cpp" "${bentley_vk_out}/vk_shaders.cpp")
  target_include_directories(ape-agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan")
  target_compile_definitions(ape-agl PUBLIC CANE_VULKAN=1)
  message(STATUS "Agl: Vulkan renderer on (${BENTLEY_GLSLANG})")
 else()
  message(WARNING "Agl: no glslangValidator or Python 3: OpenGL only")
 endif()
endif()

add_subdirectory("${agl_dir}/../world" "${CMAKE_BINARY_DIR}/ape-world" EXCLUDE_FROM_ALL)
