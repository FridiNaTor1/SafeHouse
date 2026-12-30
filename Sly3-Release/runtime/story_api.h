#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/ui.h"
#include <memory>
#include <vector>

namespace slyforge::commands {
struct Session;

namespace storyApi {
struct Data;
// Slots never move. Create the mixer and story state only for guests that
// successfully issue one of these commands.
class Store {
public:
    Store();
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void tick(Session&, float dt);
    void clear();
private:
    std::unique_ptr<Data> data;
};

// Called only by the game thread. No guest code runs on the input or draw path.
bool modal();
void sample(const ui::Input& input);
const ui::Canvas* canvas();
} // namespace storyApi
} // namespace slyforge::commands
