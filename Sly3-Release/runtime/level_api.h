#pragma once
#include "host.h"
#include <memory>
#include <vector>

struct SW;
struct SCENE;
namespace slyforge::commands {
struct Session;
namespace levelApi {
struct State;
class Store {
public:
    Store();
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void clear();
    void tick(Session&, float);
private:
    std::unique_ptr<State> state;
};
class DrawScope {
public:
    DrawScope(SCENE&, SW*);
    ~DrawScope();
    DrawScope(const DrawScope&)=delete;
    DrawScope& operator=(const DrawScope&)=delete;
private:
    SCENE& scene;
    size_t initial;
};
}
}
