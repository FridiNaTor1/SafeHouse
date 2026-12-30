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
};

// Re-resolve the catalog key on the game thread. Never queue a raw LO*.
std::vector<Guard> guards(SW* world);
bool spawn(SW* world, int key);
int nearby(SW* world, float meters = 20.0f);
int defeat(SW* world, float meters = 20.0f);
bool paused();
void pause(bool value);
void onRetry(SW* world);
} // namespace debug_encounters
