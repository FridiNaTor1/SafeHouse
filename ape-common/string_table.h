#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace hp {

struct StringTable {
    std::vector<std::pair<uint32_t, std::string>> entries; // hash and localized text in file order

    static std::optional<StringTable> parse(std::span<const uint8_t> bytes);
};

} // namespace hp
