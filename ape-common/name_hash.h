#pragma once

#include <cstdint>
#include <string_view>

namespace ape {

// Xmb_HashName folds ASCII lowercase letters to uppercase and accumulates signed bytes.
// Used for XMB names and string values, tuning keys, level names and GUI node names.
constexpr uint32_t HashName(std::string_view s) {
    uint32_t h = 0;
    for (char ch : s) {
        int c = static_cast<signed char>(ch);
        if (c > '`' && c < '{') c -= 0x20;
        h = h * 31u + static_cast<uint32_t>(c);
    }
    return h;
}
static_assert(HashName("Name") == 0x0024728bu, "Xmb_HashName");

} // namespace ape
