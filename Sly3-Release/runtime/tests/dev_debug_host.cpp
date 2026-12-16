// Optional isolated integration fixture for Test-DevDebug.py. Uses the real
// Windows pipe, metered Guest and CLI. World and frame scheduling are synthetic.
#include "dev_server.h"
#include "guest.h"
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace slyforge;
using namespace std::chrono_literals;

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    std::ifstream file(argv[1], std::ios::binary);
    if (!file.good()) return 3;
    std::vector<uint8_t> module(std::istreambuf_iterator<char>{file}, {});
    dev::Server inspector;
    Host host;
    if (host.start() != Status::Ok || host.loadWorld(4) != Status::Ok ||
        host.beginFrame() != Status::Ok) return 4;
    Guest guest(host);
    Guest::Services services;
    services.modId = argv[2];
    services.command = [](void*, Context, uint32_t, const void*, uint32_t, void*, uint32_t) -> int32_t {
        return int32_t(Status::Unsupported);
    };
    constexpr auto grants = Basic | HudWrite;
    if (!guest.load(std::move(module), grants, grants, &services)) {
        std::fprintf(stderr, "%s\n", guest.error().c_str());
        return 5;
    }
    if (host.endFrame() != Status::Ok || !inspector.start(false, {}, services.modId)) return 6;
    dev::Snapshot state{true, 0, 1};
    state.worldEpoch = 1;
    state.record = 4;
    state.editable = true;
    state.entities = std::make_shared<const std::vector<dev::Entity>>();
    WorkBudget budget;
    budget.prepare(0);
    uint64_t suspended{};
    for (unsigned frame = 1; frame <= 2400; ++frame) {
        if (host.beginFrame() != Status::Ok) return 7;
        state.frame = frame;
        auto profile = std::make_shared<dev::Profile>();
        profile->total = budget.totals();
        profile->mods.push_back({services.modId, "hud", true, budget.cost(0), guest.memoryBytes()});
        state.profile = std::move(profile);
        inspector.publish(state);
        if (guest.debugPaused()) ++suspended;
        else if (budget.run(0, [&] { return guest.update(1.f / 60.f); }) == WorkBudget::Result::Failed) {
            std::fprintf(stderr, "%s\n", guest.error().c_str());
            return 8;
        }
        auto used = guest.takeTraffic();
        budget.traffic(0, used.imports, used.services);
        budget.finish(frame, true);
        if (host.endFrame() != Status::Ok) return 9;
        std::this_thread::sleep_for(4ms);
    }
    inspector.publish({});
    if (host.beginFrame() != Status::Ok || !guest.shutdown() || host.endFrame() != Status::Ok) return 10;
    std::printf("Fixture ticks %llu, callbacks %llu, suspended %llu\n",
        (unsigned long long)budget.totals().ticks, (unsigned long long)budget.cost(0).callbacks,
        (unsigned long long)suspended);
    return suspended && suspended + budget.cost(0).callbacks == budget.totals().ticks ? 0 : 11;
}
