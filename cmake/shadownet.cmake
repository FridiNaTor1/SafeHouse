# ShadowNet's client library (shadownet/): the headers, and below them the connection to the server (spy.cpp) with
# Monocypher (Libraries/monocypher) for its encryption. The same on every platform, without any key or setting.
if(TARGET cane_shadownet)
 return()
endif()
add_library(cane_shadownet_spy STATIC
 "${CMAKE_CURRENT_LIST_DIR}/../shadownet/spy.cpp" "${CMAKE_CURRENT_LIST_DIR}/../Libraries/monocypher/monocypher.c")
target_include_directories(cane_shadownet_spy PRIVATE "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_CURRENT_LIST_DIR}/../Libraries/monocypher")
target_compile_features(cane_shadownet_spy PRIVATE cxx_std_20)
set_target_properties(cane_shadownet_spy PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32)
 target_link_libraries(cane_shadownet_spy PRIVATE ws2_32 bcrypt)
endif()
add_library(cane_shadownet INTERFACE)
target_include_directories(cane_shadownet INTERFACE "${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_BINARY_DIR}/generated")
target_link_libraries(cane_shadownet INTERFACE cane_shadownet_spy)
