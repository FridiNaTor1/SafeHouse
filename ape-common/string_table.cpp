#include "string_table.h"

#include "bytes.h"

#include <cstring>

namespace hp {

std::optional<StringTable> StringTable::parse(std::span<const uint8_t> bytes) {
    constexpr size_t headerSize = 0x30;
    if (bytes.size() < headerSize || std::memcmp(bytes.data(), "SSTRPS3 ", 8) != 0) return std::nullopt;
    const uint32_t count = be32(bytes.data() + 0x14);
    const uint64_t hashes = be32(bytes.data() + 0x18);
    const uint64_t offsets = be32(bytes.data() + 0x1c);
    const uint64_t strings = be32(bytes.data() + 0x20);
    if (hashes < headerSize || hashes + 8ull * count > offsets ||
        offsets + 4ull * count > strings || strings > bytes.size())
        return std::nullopt;

    StringTable table;
    table.entries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* record = bytes.data() + hashes + 8ull * i;
        const uint32_t key = be32(record);
        const uint32_t index = be32(record + 4);
        if (index >= count) return std::nullopt;
        const uint64_t at = strings + be32(bytes.data() + offsets + 4ull * index);
        if (at >= bytes.size()) return std::nullopt;
        const char* start = reinterpret_cast<const char*>(bytes.data() + at);
        const auto* end = static_cast<const char*>(std::memchr(start, 0, bytes.size() - at));
        if (!end) return std::nullopt;
        table.entries.emplace_back(key, std::string(start, end));
    }
    return table;
}

} // namespace hp
