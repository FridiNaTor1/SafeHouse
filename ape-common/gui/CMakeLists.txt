add_library(ape-gui STATIC gui_font.cpp gui_host.cpp gui_render.cpp gui_texture.cpp gui_widget.cpp hud_projection.cpp
            string_table.cpp)
target_link_libraries(ape-gui PUBLIC ape-common)
set_target_properties(ape-gui PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$" AND
    CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    target_compile_options(ape-gui PRIVATE -fsigned-char -ffp-contract=off)
endif()
