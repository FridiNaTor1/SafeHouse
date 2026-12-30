#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/gameplay.h"
#include <vector>

namespace slyforge::commands {
struct Session;

namespace gameplayApi {
// Called once before ticking the live sessions. Only one nearby prompt can
// receive the next button edge, including when multiple packages are loaded.
void beginFrame(bool allowInput);

class Store {
public:
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void clear();
    void tick(Session&, float dt);
    void draw(void (*drawCanvas)(const ui::Canvas&)) const;

private:
    struct Prompt {
        uint64_t lease{};
        sly::interaction::Prompt spec{};
        unsigned activations{};
    };
    struct Actor {
        uint64_t entity{};
        sly::damage::Health hp{100, 0};
        sly::ai::Progress progress{};
        sly::spatial::Path path{};
        float speed{}, elevation{};
    };
    std::vector<Prompt> prompts;
    std::vector<Actor> actors;
    uint64_t mission{};
    sly::mission::State state{};
    sly::mission::Definition definition{};

    Status apply(Session&, uint32_t, const void*, size_t, uint64_t);
    Status eligible(Session&, const sly::mission::Task&) const;
    void finishTask(bool success);
    void observe(unsigned objective, uint64_t subject);
    void advance(Session&, Actor&, float dt);
};
}
}
