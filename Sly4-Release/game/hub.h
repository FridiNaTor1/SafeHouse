#pragma once
// The episode's hub between the jobs: the open-world level (the episode's h_af980af1: Japan Village) entered
// from the hideout as a character with no job (game/hideout.h). The level's job triggers (its Entities.xmb instances
// <TriggerJob Name="TriggerJob_PhotoOp" h_d5227ba8="Japan_PhotoOp">) carry the episode's available jobs' markers (the
// job's MarkerDef: SlyMarker ...); entering one starts its job (as the job's character, else after the original's
// question). The way back to the hideout is the level's hideout teleporter (Steleporter_Hideout, game/teleporters.h).
#include <cstdint>
#include <memory>
#include <string>

namespace cane::sly4 {

class GameApp;
class Job;
class LevelSession;

class Hub {
public:
    Hub(GameApp& app, LevelSession& level, Job& player);
    ~Hub();
    Hub(const Hub&) = delete;
    Hub& operator=(const Hub&) = delete;

    // the spawn point a free-roaming player starts at in a hub level: the hideout's door, where the episode's first job
    // in this level starts (its first goal's checkPoint: Japan Village's Spawn_Player_PhotoOp, RPCS3's hideout exit)
    // spawnPoint: a teleporter's DestLevelSpawnPoint, used when the level has it
    static std::string Spawn(GameApp& app, LevelSession& level, const std::string& registryPath,
                             const std::string& spawnPoint = {});

    // a trigger a player entered (seat 0 player 1; the local split screen's others: any player at a job marker starts
    // that job as the original's player would, asked with its own character, the question answered on its pad)
    void Trigger(const std::string& trigger, int seat = 0);
    // one frame, after the player's (the menu buttons as the pause menu reads them); false: the job update is held (a
    // question is open)
    bool Update(float dt, uint32_t held, uint32_t pressed);
    bool InMenu() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
