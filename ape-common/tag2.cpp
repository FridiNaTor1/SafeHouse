#include "tag2.h"

#include "bytes.h"

#include <bit>

namespace hp {

std::optional<Tag2> Tag2::parse(std::span<const uint8_t> payload) {
    constexpr size_t headerSize = 0x1d;
    if (payload.size() < headerSize) return std::nullopt;

    // The little-endian header points to big-endian hash, offset and value data.
    const size_t count = le16(payload.data() + 9);
    const size_t offsetsStart = le16(payload.data() + 13);
    const size_t valuesStart = le16(payload.data() + 15);
    const auto table = payload.subspan(headerSize);
    if (offsetsStart < count * 4 || offsetsStart + count * 2 > table.size() || valuesStart > table.size())
        return std::nullopt;

    Tag2 tag;
    tag.version_ = payload[0];
    tag.type_ = le32(payload.data() + 1);
    const auto values = table.subspan(valuesStart);
    for (size_t i = 0; i < count; ++i) {
        const size_t offset = be16(table.data() + offsetsStart + i * 2);
        if (offset >= values.size()) continue;
        const uint32_t hash = be32(table.data() + i * 4);
        // The last in-range entry wins when a name appears more than once.
        tag.properties_[hash] = values.subspan(offset);
    }
    return tag;
}

uint8_t Tag2::u8(uint32_t hash, uint8_t fallback) const {
    const auto it = properties_.find(hash);
    return it == properties_.end() ? fallback : it->second.front();
}

uint32_t Tag2::u32(uint32_t hash, uint32_t fallback) const {
    const auto it = properties_.find(hash);
    if (it == properties_.end() || it->second.size() < 4) return fallback;
    return be32(it->second.data());
}

float Tag2::f(uint32_t hash, float fallback) const {
    const auto it = properties_.find(hash);
    if (it == properties_.end()) return fallback;
    // Preserve the runtime's zero result for a present property with a short word.
    return it->second.size() >= 4 ? std::bit_cast<float>(be32(it->second.data())) : 0.0f;
}

}  // namespace hp
