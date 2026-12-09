# Shared Sanzaru engine utilities and asset format readers.
add_library(ape-common STATIC
    app_lifecycle.cpp archive_io.cpp compression.cpp cooked.cpp debug_controls.cpp diagnostics.cpp director.cpp display.cpp edge_geometry.cpp frame_clock.cpp frame_loop.cpp hkx.cpp image_png.cpp input_script.cpp
    install_cooked.cpp install_pack.cpp ../Libraries/lz4/lz4.c ../Libraries/lz4/lz4hc.c
    light_flicker.cpp material.cpp mesh.cpp mesh_container.cpp mouse_input.cpp outline.cpp pad_input.cpp param_sfo.cpp particle_emission.cpp
    particle_motion.cpp procedural_motion.cpp psarc.cpp spline.cpp string_table.cpp tag2.cpp texture.cpp uv_animation.cpp xmbl.cpp)

# ape-common can be configured before the desktop ARM flags are set.
if(NOT MSVC AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$" AND
    CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    set_source_files_properties(debug_controls.cpp director.cpp pad_input.cpp particle_emission.cpp particle_motion.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

target_compile_features(ape-common PUBLIC cxx_std_20)
set_target_properties(ape-common PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ape-common PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../Libraries/libchdr/deps/lzma-26.02/include")
# LZ4 1.10.0 (BSD 2-Clause; Libraries/lz4): the install packs' compressed blobs (install_pack.h)
target_include_directories(ape-common PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../Libraries/lz4")
target_link_libraries(ape-common PRIVATE cane_chd)

add_subdirectory(gui EXCLUDE_FROM_ALL)
add_subdirectory(trophies EXCLUDE_FROM_ALL)
