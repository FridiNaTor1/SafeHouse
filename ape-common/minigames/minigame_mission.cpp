// A hacking mission's part (minigame_mission.h).
#include "minigame_mission.h"

namespace game::mission {
namespace {
const Part* g_part = nullptr;
bool g_jump = false;
std::function<void(const ape::XmbNode&)> g_goalHook;
uint32_t g_jumpTo = 0;
int g_checkpoint = -1;
bool g_reloading = false;
bool g_boardHold = false;
int g_carried = 0;
}  // namespace

const Part* Current() { return g_part; }

void SetCurrent(const Part* part) {
    g_part = part;
    g_jump = false;
    g_checkpoint = -1;
}

int GoalIndex(uint32_t goalHash) {
    if (!g_part) return -1;
    for (size_t i = 0; i < g_part->goals.size(); ++i) {
        const char* name = g_part->goals[i].GetString("Name");
        if (name && ape::HashName(name) == goalHash) return int(i);
    }
    return -1;
}

void RequestJump(uint32_t goalHash) {
    g_jump = true;
    g_jumpTo = goalHash;
}

bool TakeJump(uint32_t* goalHash) {
    if (!g_jump) return false;
    g_jump = false;
    if (goalHash) *goalHash = g_jumpTo;
    return true;
}

void SetGoalHook(std::function<void(const ape::XmbNode& goal)> hook) { g_goalHook = std::move(hook); }

void GoalActivated(size_t index) {
    if (!g_part || index >= g_part->goals.size()) return;
    const char* checkPoint = g_part->goals[index].GetString("checkPoint");
    if (checkPoint && *checkPoint) g_checkpoint = int(index);
    if (g_goalHook) g_goalHook(g_part->goals[index]);
}

int CheckpointGoal() { return g_checkpoint; }
bool Reloading() { return g_reloading; }
void SetReloading(bool on) { g_reloading = on; }
bool BoardHold() { return g_boardHold; }
void SetBoardHold(bool on) { g_boardHold = on; }
int CarriedScore() { return g_carried; }
void SetCarriedScore(int score) { g_carried = score; }

}  // namespace game::mission
