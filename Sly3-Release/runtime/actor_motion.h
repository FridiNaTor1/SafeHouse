#pragma once
#include "host.h"

namespace slyforge::commands::actorMotion {
struct Request { uint64_t actor; Position vector; float yaw; };
static_assert(sizeof(Request) == 24);
}
