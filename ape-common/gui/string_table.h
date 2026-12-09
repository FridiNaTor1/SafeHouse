#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>

namespace gui {

class StringTable {
public:
    // PS3 SSTR tables map each name hash to an index in the string offsets.
    bool Load(std::span<const uint8_t> bytes);
    const char* Find(uint32_t key) const;

private:
    std::map<uint32_t, std::string> strings_;
};

} // namespace gui
