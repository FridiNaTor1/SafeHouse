# Bentley's Hackpack: the Agl render layer (Bentley-Release/agl) and its shader families (Bentley-Release/shaders),
# on the shared cane renderer: OpenGL 4.3, and Vulkan through platform/vulkan's OpenGL-on-Vulkan layer with the
# programs compiled to SPIR-V at build time (cmake/vulkan_shaders.py --game Bentley-Release/shaders). Included from
# the top-level CMakeLists.txt when CANE_BUILD_BENTLEY is on. Bentley-Release/notes/RENDER.md, RENDER_API.md.
set(bentley_dir "${CMAKE_CURRENT_SOURCE_DIR}/Bentley-Release")
set(bentley_gen "${CMAKE_BINARY_DIR}/bentley-generated")
file(MAKE_DIRECTORY "${bentley_gen}")
file(GLOB bentley_shaders CONFIGURE_DEPENDS "${bentley_dir}/shaders/*.vert" "${bentley_dir}/shaders/*.frag")
# the GLSL for the OpenGL path (compiled at run time with the variant's #defines)
add_custom_command(OUTPUT "${bentley_gen}/bentley_shaders.h"
 COMMAND ${CMAKE_COMMAND} -DSOURCE=${bentley_dir}/shaders -DOUTPUT=${bentley_gen}/bentley_shaders.h
         -DFUNCTION=BentleyEmbeddedShader -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-shaders.cmake
 DEPENDS ${bentley_shaders} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-shaders.cmake VERBATIM)
add_library(bentley_agl STATIC
 "${bentley_dir}/agl/agl_level.cpp" "${bentley_dir}/agl/agl_families.cpp" "${bentley_dir}/agl/agl_frame.cpp"
 "${bentley_dir}/agl/agl_fx.cpp" "${bentley_dir}/agl/agl_outline.cpp"
 "${bentley_dir}/agl/agl_viewer.cpp" "${bentley_gen}/bentley_shaders.h"
 "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_game.cpp"
 "${CMAKE_CURRENT_SOURCE_DIR}/platform/render/gl_vertex_storage.cpp")
target_include_directories(bentley_agl PUBLIC "${bentley_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/File Extractor"
 "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/libchdr/deps/lzma-26.02/include" PRIVATE "${bentley_gen}" "${CMAKE_CURRENT_SOURCE_DIR}/platform")
target_link_libraries(bentley_agl PUBLIC cane_ui cane_chd Threads::Threads)
if(APPLE)
 target_link_libraries(bentley_agl PUBLIC cane_gl_metal)
 find_program(BENTLEY_METAL_GLSLANG NAMES glslangValidator glslang REQUIRED)
 find_program(BENTLEY_SPIRV_CROSS NAMES spirv-cross REQUIRED)
 find_package(Python3 REQUIRED COMPONENTS Interpreter)
 if(CANE_IOS)
  set(bentley_metal_platform --ios)
 endif()
 add_custom_command(OUTPUT "${bentley_gen}/metal_programs.cpp"
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/metal_shaders.py --source ${CMAKE_CURRENT_SOURCE_DIR}
          --game Bentley-Release/shaders --output ${bentley_gen} --glslang ${BENTLEY_METAL_GLSLANG}
          --spirv-cross ${BENTLEY_SPIRV_CROSS} ${bentley_metal_platform}
  DEPENDS ${bentley_shaders} cmake/metal_shaders.py cmake/switch_shaders.py cmake/vulkan_shaders.py VERBATIM)
 set(prebuilt "${CMAKE_CURRENT_SOURCE_DIR}/platform/metal/prebuilt_programs.mm")
 target_sources(bentley_agl PRIVATE "${bentley_gen}/metal_programs.cpp" "${prebuilt}")
 target_include_directories(bentley_agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/metal")
 set_property(SOURCE "${prebuilt}" TARGET_DIRECTORY bentley_agl APPEND PROPERTY COMPILE_OPTIONS "-fobjc-arc")
endif()
# Android: OpenGL ES 3.2 / 3.1 as the fallback when Vulkan is missing or fails (as Sly 1's): the GL 4.3 calls mapped and the
# programs translated by platform/render/gles_sly1.cpp (agl_frame.cpp compile / OpenWindow)
if(ANDROID)
 target_sources(bentley_agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/render/gles_sly1.cpp")
 target_compile_definitions(bentley_agl PUBLIC CANE_GLES1=1)
endif()
target_compile_features(bentley_agl PUBLIC cxx_std_20)
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_game.cpp" TARGET_DIRECTORY bentley_agl APPEND PROPERTY
 COMPILE_DEFINITIONS "CANE_GAME_VERSION=\"bentley dev\"")
if(NOT NINTENDO_SWITCH AND (WIN32 OR ANDROID OR (UNIX AND NOT APPLE)))
 find_program(BENTLEY_GLSLANG NAMES glslangValidator glslang)
 find_package(Python3 COMPONENTS Interpreter QUIET)
 if(BENTLEY_GLSLANG AND Python3_Interpreter_FOUND)
  set(bentley_vk_out "${bentley_gen}/vk")
  file(MAKE_DIRECTORY "${bentley_vk_out}")
  add_custom_command(OUTPUT "${bentley_vk_out}/vk_shaders.cpp"
   COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vulkan_shaders.py --source ${CMAKE_CURRENT_SOURCE_DIR}
           --output ${bentley_vk_out} --glslang ${BENTLEY_GLSLANG} --game Bentley-Release/shaders
   DEPENDS ${bentley_shaders} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/vulkan_shaders.py ${CMAKE_CURRENT_SOURCE_DIR}/cmake/switch_shaders.py
           ${CMAKE_CURRENT_SOURCE_DIR}/cmake/glsl_fuse.py VERBATIM)
  target_sources(bentley_agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/gl_vulkan.cpp"
   "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan/vk_loader.cpp" "${bentley_vk_out}/vk_shaders.cpp")
  target_include_directories(bentley_agl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/platform/vulkan")
  target_compile_definitions(bentley_agl PUBLIC CANE_VULKAN=1)
  message(STATUS "Bentley's Hackpack: Vulkan renderer on (${BENTLEY_GLSLANG})")
 else()
  message(WARNING "Bentley's Hackpack: no glslangValidator or Python 3: OpenGL only")
 endif()
endif()
# The executable is the engine's (Bentley-Release/CMakeLists.txt, hp-engine): it links bentley_agl, its main forwards
# --view-level to agl::ViewerMain and its window comes from agl::OpenWindow (RENDER_API.md).
