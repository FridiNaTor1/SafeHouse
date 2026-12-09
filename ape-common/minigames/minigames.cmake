# The shared minigames (System Cracker and the arcade front end: ported from Bentley's Hackpack, also Sly 4's hacking
# missions). They are written against the game's engine layer, so each game compiles them into its own target with
# its minigame_host.h on the include path: ape_add_minigames(<target>).
set(ape_minigames_dir "${CMAKE_CURRENT_LIST_DIR}")
function(ape_add_minigames target)
  target_sources(${target} PRIVATE "${ape_minigames_dir}/systemcracker.cpp" "${ape_minigames_dir}/arcade.cpp"
    "${ape_minigames_dir}/minigame_mission.cpp")
  target_include_directories(${target} PRIVATE "${ape_minigames_dir}")
endfunction()
