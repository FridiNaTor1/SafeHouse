#pragma once
#include "host.h"
#include "command_rights.h"
#include "asset_api.h"
#include "actor_motion.h"
#include "actor_binding.h"
#include "lighting_api.h"
#include "vehicle_api.h"
#include "scene_api.h"
#include "material_api.h"
#include "animation_api.h"
#include "environment_api.h"
#include "gameplay_api.h"
#include "story_api.h"
#include "level_api.h"
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace slyforge::commands {
// One session per verified instance. It lives in the same heap-stable slot as
// the WAMR binding. No request or ticket survives removal of that slot.
struct Session {
    Host* host{};
    uint32_t base{}, rights{}, topics{};
    int gadget=-1;
    std::string vehicle;
    std::filesystem::path storage;
    std::vector<std::pair<std::string,double>> settings;
    assetApi::Store assets;
    lightingApi::Store lights;
    vehicleApi::Store garage;
    Context who{};
    sceneApi::Store scene;
    materialApi::Store materials;
    animationApi::Store animation;
    environmentApi::Store environment;
    gameplayApi::Store gameplay;
    storyApi::Store story;
    levelApi::Store levels;
    actorBinding::Store actors;

    static int32_t run(void*, Context, uint32_t, const void*, uint32_t, void*, uint32_t);
    bool event(uint32_t topic, uint32_t& value, uint32_t& detail);
    void flush(bool allowDrive, bool& moved);
    bool flushSeaSetup();
    void cancelDrive();
    bool committingPlacement() const { return inCommit && pending.op==71; }
    // Code reload keeps the approved inputs and disk limits. Handles,
    // subscriptions and pending work belong to the retired module.
    void resetInstance() {
        levels.clear();
        story.clear();
        gameplay.clear();
        environment.clear();
        animation.clear();
        materials.clear();
        scene.clear();
        who={};
        assets.resetHandles();
        lights.clear();
        garage.reset();
        pending={};
        replies={};
        cursor=topics=0;
        lastGadget=lastVehicle=~0u;
    }
private:
    struct Request {
        uint64_t ticket{};
        uint32_t op{};
        int32_t argument{};
        Context who{};
        uint64_t lease{};
        CameraView view{};
        actorMotion::Request motion{};
        vehicleApi::Request boarding{};
        std::array<float,3> controls{};
        std::string key;
        std::vector<uint8_t> bytes;
    };
    struct Reply { uint64_t ticket{}; Status status{}; };
    std::array<Reply,8> replies{};
    unsigned cursor{};
    Request pending;
    uint64_t frame{}, nextDiskWrite{};
    uint32_t queries{}, lastGadget=~0u, lastVehicle=~0u;
    std::map<std::string,std::vector<uint8_t>> values;
    bool loaded{}, inCommit{};
    void loadValues();
    // A module owns its own stores. Each block contains 15 queued commands
    // followed by 5 read-only requests. Never expose a pointer to a guest.
    template<class Action> Status route(uint32_t op, Action action) {
        switch (op/20) {
        case 10: return action(scene);
        case 11: return action(materials);
        case 12: return action(animation);
        case 13: return action(environment);
        case 14: return action(gameplay);
        case 15: return action(story);
        case 16: return action(levels);
        case 17: return action(actors);
        default: return Status::Unsupported;
        }
    }
    Status commit(bool& moved);
    Status dispatch(Context, uint32_t, const void*, uint32_t, void*, uint32_t);
};
} // namespace slyforge::commands
