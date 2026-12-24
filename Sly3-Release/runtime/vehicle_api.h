#pragma once

#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/garage_control.h"
#include <string>

namespace slyforge::commands::vehicleApi {
using Garage = sly::vehicle::Garage;
struct Request {
    Garage handles{};
    sly::vehicle::Pose pose{};
    sly::vehicle::Setup setup{};
};

// One store per approved module. Activation serials never cross the ABI.
class Store {
public:
    Status read(const std::string& id, Garage& out);
    Status decode(const std::string& id, uint32_t op, const void* input, uint32_t bytes, Request& out);
    Status commit(const std::string& id, uint32_t op, const Request& in);
    void reset() { *this = {}; }
private:
    Garage live{};
    uint32_t worldSerial{};
    uint64_t vehicleSerial{}, actorSerial{};
};
}
