#pragma once
// Included once by game.cpp. Only an explicit, isolated level test loads
// a design. The same validated snapshot supplies the floor, spawn and NPCs.
#include "level_design.h"
#include "runtime/level_npcs.h"
#include "player3.h"
#include "runtime/level_package.h"

namespace level_design {
namespace {
namespace levels = cane::mods::levels;
levels::Design layout;
bool ready = false;
}
bool active() { return ready; }
bool water() { return active() && layout.sea; }
char cell(int x,int y) {
    return active() && unsigned(x)<64 && unsigned(y)<64 ? layout.rows[y][x] : '.';
}
glm::vec3 spawn() { return {(layout.x-32)*200.f, (32-layout.y)*200.f, 100.f}; }

// The old --mod-package shortcut must not silently launch an empty test
// floor when given a Studio level, including a retired project-only export.
bool packageCandidate(const std::filesystem::path& dir) {
    std::error_code ec;
    if (std::filesystem::exists(dir / levels::folder, ec) ||
        std::filesystem::exists(dir / "data/LevelDesign.json", ec)) return true;
    try {
        return levels::parse(levels::read(dir / "mod.json", levels::manifestLimit)).contains("level_design");
    } catch (const std::exception&) { return false; }
}

bool load(const std::filesystem::path& path, const char* region, bool loose) {
    try {
        layout = region ? levels::installed(path, region, loose)
                        : levels::decode(levels::read(path, levels::levelLimit));
        ready = true;
        std::printf("level design: base=%s spawn=%d,%d actors=%zu\n",water()?"water":"empty",
                    layout.x,layout.y,layout.plan.actors.size());
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"level design: %s\n", e.what());
        return false;
    }
}
struct Session {
    ~Session() { if (active()) { level_npcs::unload(); layout={}; ready=false; } }
};
static void update(SW* world, float dt) {
    level_npcs::tick(dt);
    LO* player=sly3::PloSly3(world);
    STEP* step=player ? PstepFromLo(player) : nullptr;
    if (step && PosAloCenter(step->palo).z < -220.f) {
        SetStepPos(step,spawn());
        SetAloVelocityTo(step->palo,glm::vec3(0.f));
    }
}
}
