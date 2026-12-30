#pragma once
#include "host.h"
#include <vector>

namespace slyforge::commands::gadgetApi {
// The session supplies the authenticated owner slot. A guest cannot select it.
Status prepare(int gadget, const void* in, uint32_t n, uint32_t m, std::vector<uint8_t>& bytes);
Status commit(int gadget, const std::vector<uint8_t>& bytes, uint64_t ticket);
Status inspect(int gadget, const void* in, uint32_t n, void* out, uint32_t m);
}
