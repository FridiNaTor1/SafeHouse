// The Hackpack's services for the shared HUD 3D layer (ape-common/world/hud3d.cpp).
#include "hud3d.h"

#include <map>
#include <string>

#include "../ape/core.h"
#include "../ape/tune.h"
#include "../game/display.h"
#include "../game/game.h"
#include "world.h"

namespace world {

namespace {
ape::TuneVar& tune(const char* key) {
    // (the keys are the layer's string literals: looked up once each, a missing one reported once)
    static std::map<std::string, ape::TuneRef> refs;
    auto it = refs.find(key);
    if (it == refs.end()) it = refs.emplace(key, ape::TuneRef(key)).first;
    return *it->second;
}
}  // namespace

void Hud3D_Install(bool sly4Prefabs) {
    Hud3DHost host;
    host.prefabLights = host.prefabEmitters = sly4Prefabs;
    host.world = []() -> World& { return Current(); };
    host.frame = [] { return int(ape::Frame()); };
    host.language = [] { return game::Language_Get().index; };
    host.hudAspect = [](float aspect) { return game::display::HudAspect(aspect); };
    host.tuneFloat = [](const char* key) { return tune(key).f; };
    host.tuneVec3 = [](const char* key) {
        const ape::TuneVar& v = tune(key);
        return std::array<float, 3>{v.v[0], v.v[1], v.v[2]};
    };
    host.loadScoreWorld = []() -> std::unique_ptr<World> {
        auto source = std::make_unique<BentleyWorld>();
        if (!source->LoadHudSource(game::FrontEnd_Level())) return nullptr;
        return source;
    };
    Hud3D_Install(std::move(host));
}

}  // namespace world
