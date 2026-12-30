# The desktop/mobile game and the Switch partial link both need the guest
# command handlers and their world and voyage implementations in the game target.
set(sly3_command_sources
    lighting_api.cpp
    scene_api.cpp
    material_api.cpp
    animation_api.cpp
    environment_api.cpp
    gameplay_api.cpp
    story_api.cpp
    level_api.cpp
    world_map.cpp
    world_tile.cpp
    voyage.cpp
)
list(TRANSFORM sly3_command_sources PREPEND "${CMAKE_CURRENT_LIST_DIR}/")
