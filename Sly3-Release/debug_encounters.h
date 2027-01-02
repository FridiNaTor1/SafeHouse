#pragma once
#include <string>
#include <vector>

struct SW;
struct LO;

namespace debug_encounters {
struct Guard {
    int key;
    std::string name;
    LO* preview;  // borrowed for this menu frame only
    int cid;
    int world;
    bool boss;
    const char* group; // stable across translations and regional object numbering
};

// Re-resolve the catalog key on the game thread. Never queue a raw LO*.
std::vector<Guard> guards(SW* world);
bool needsGroup(int record, const std::string& name);
void preview(SW* world, int key);
const char* request(SW* world, int key);
const char* step(SW* world, bool enabled);
bool spawn(SW* world, int key);
// For immediate, game-thread possession. The caller borrows only a live private copy.
bool spawn(SW* world, int key, LO** outActor);
bool spawnedGuard(const LO* actor);
int nearby(SW* world, float meters = 20.0f);
int defeat(SW* world, float meters = 20.0f);
bool paused();
void pause(bool value);
void onRetry(SW* world);
} // namespace debug_encounters
