#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <span>

namespace hp {

// A cooked TAG2 table. The property views borrow the source payload.
class Tag2 {
public:
    static std::optional<Tag2> parse(std::span<const uint8_t> payload);

    uint8_t version() const { return version_; }
    uint32_t type() const { return type_; }
    bool has(uint32_t hash) const { return properties_.contains(hash); }
    uint8_t u8(uint32_t hash, uint8_t fallback) const;
    uint32_t u32(uint32_t hash, uint32_t fallback) const;
    float f(uint32_t hash, float fallback) const;

    // The format stores offsets without lengths. Each view ends at the payload boundary.
    const std::map<uint32_t, std::span<const uint8_t>>& properties() const { return properties_; }

private:
    uint8_t version_ = 0;
    uint32_t type_ = 0;
    std::map<uint32_t, std::span<const uint8_t>> properties_;
};

}  // namespace hp
