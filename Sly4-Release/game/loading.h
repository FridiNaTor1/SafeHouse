#pragma once
// The loading screen between two levels, as the Hackpack's LevelWipe (ape-common/hackpack-engine/game/
// levelwipe.cpp) with Sly 4's page: the old level's "LevelWipe" HUD (Wipes/Death: STATIC_DeathWipe, the Sly mask) comes in
// over the picture, the new level loads behind it, the new level's "LevelWipe" stays at its idle a moment, then its
// outro reveals the level. The page's texts (Common.3DElements.LevelWipe): a hint and the completion numbers (Bottles,
// Treasures, Safes, Masks, Trophies). RPCS3 (the hideout2 e1-e3): Cross on Sly with Photo Op -> the black page with
// "Every character has a binocucom ..." ($HINT_JP_Photo_001: the job's own hint, Episode.xmb h_72ac4ca2 / h_be8b7b06 /
// h_74bc9c7b), the Sly mask and the five numbers, then Japan Village.
#include <string>

namespace cane::sly4 {

class LoadingScreen {
public:
    // the old level's page: the hint for `job` ("" none: a general one); false when the level has no LevelWipe HUD
    // hud: another wipe instead (the job-fail retry's "DeathWipe": no page, no hold, as the death's reveal)
    bool Begin(const std::string& job, unsigned seed, const char* hud = nullptr);
    bool Active() const { return m_phase != Phase::Off; }
    // the old level's page coming in (true once it covers the screen: load now)
    bool Covering(float dt);
    bool InPhase() const { return m_phase == Phase::In; }
    // after the load: the new level's page at its idle
    void Loaded();
    // the new level's page held, then its outro; true while the game should wait under it
    bool Holding(float dt);

private:
    enum class Phase { Off, In, Hold };
    void texts();
    Phase m_phase = Phase::Off;
    float m_time = 0;
    std::string m_hint;
    std::string m_hud = "LevelWipe";
    float m_hold = 1.0f;
};

// a wipe whose HUD sets h_2ec1584c hides its stat handles (the DeathWipe: the Hackpack's C8e0e08::vf1c ->
// FUN_0027dc48; the handles Sly 4's wipe class looks up in FUN_0035a5b0)
void WipeStatsHidden(const char* hud, bool hide);

}  // namespace cane::sly4
