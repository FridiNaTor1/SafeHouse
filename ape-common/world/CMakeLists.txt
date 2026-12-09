# The world consumes rendered levels and borrowed XMBL documents from the host.
add_library(ape-world STATIC world.cpp anim.cpp procanim.cpp hud.cpp hud3d.cpp actions.cpp goals.cpp debugmenu_core.cpp
  targeting.cpp world_sound.cpp)
target_link_libraries(ape-world PUBLIC ape-agl ape-gui ape-audio)
set_target_properties(ape-world PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NINTENDO_SWITCH)
  target_compile_options(ape-world PRIVATE ${cane_switch_options})
  set_target_properties(ape-world PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE ${CANE_SWITCH_LTO})
endif()
