#pragma once
// The map / status screen on Select: the level's HUDMap "MapMenu" (STATIC_MapMenu: the device frame, the
// Map page on STATIC_MapMenuHandleB, the Status page on HandleC). As the original shows it (RPCS3 build/ref/views1,
// the Japan hideout; Select in the hub and in jobs):
//  - Map: the tabs "Map" / "Status", the level's title (LevelParams headlineString), its map (the original: the
//    level pack's map texture, JPHideout_C / JPVillage_C, on the four STATIC_MapMenuMap* quads with Mat_Map, the
//    player's marker and the guards' red blips from the level's STATIC_MapNodeUL_01 / LR_01 corners), "Zoom" (left
//    stick) and "Pan" (right stick);
//  - Status: the episode and its time period, the job and the goal, Game / Episode Complete, the bottles, masks,
//    treasures and safes of the episode;
//  - D-pad left / right switch the page, Circle or Select closes; the world stands still while it is open.
// The map (the HUDMap runtime FUN_00356ba0 / 00385008 / 00387188 / 00388070 / 00389570): the level's own
// material named by MapMaterial (Japan's Village: Mat_Map with JPVillage_C) drawn between the HUD's STATIC_MapMenuMap*
// parts in MapColor, the section by the player's height (STATIC_MapNodeUL_NN ...), the window centred on the player
// (Hud.Map.ZoomDefault), the sticks' zoom / pan, the player's arrow and the guards' blips.
// Not yet: the goal / job blips (the player's radar component: its goals' waypoints, the hub's jobs, the Safehouse),
// the bottles and the safe (only with the BinocucomBottleVisible ability, which nothing gives yet in the port).
// The HUD's authored BgMaterial draws over GameApp's pause/map screen effect.
#include <cstdint>
#include <memory>
#include <string>

namespace cane::sly4 {

class GameApp;
class Job;
class LevelSession;

class MapMenu {
public:
    explicit MapMenu(GameApp& app);
    ~MapMenu();
    MapMenu(const MapMenu&) = delete;
    MapMenu& operator=(const MapMenu&) = delete;

    // job / goal: the running job's iD and goal ("" none: the hub, the hideout); running: the job / free roam whose
    // player and guards the map shows (null: none, the hideout)
    void Open(LevelSession& level, const std::string& job, const std::string& goal, const Job* running);
    bool IsOpen() const;
    bool BackdropActive() const;
    // one frame while open (menu buttons as the pause menu's; the sticks -1..1)
    void Update(float dt, uint32_t pressed, float lx, float ly, float rx, float ry);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
