#pragma once

#include "bytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <string>

namespace hp {

// Cursor for little-endian cooked records.
struct LeIn {
    const uint8_t* p = nullptr;
    size_t n = 0, o = 0;
    bool bad = false;
    LeIn(const uint8_t* d, size_t len) : p(d), n(len) {}
    bool need(size_t k) {
        if (k > left()) {
            bad = true;
            return false;
        }
        return true;
    }
    size_t left() const { return o < n ? n - o : 0; }
    uint8_t u8() { return need(1) ? p[o++] : 0; }
    int8_t s8() { return int8_t(u8()); }
    uint16_t u16() {
        if (!need(2)) return 0;
        const uint16_t v = le16(p + o);
        o += 2;
        return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        const uint32_t v = le32(p + o);
        o += 4;
        return v;
    }
    float f32() {
        const uint32_t u = u32();
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    std::array<float, 3> v3() { return {f32(), f32(), f32()}; }
    std::array<float, 4> v4() { return {f32(), f32(), f32(), f32()}; }
    std::array<uint8_t, 4> raw4() {
        std::array<uint8_t, 4> r{};
        if (need(4)) {
            std::memcpy(r.data(), p + o, 4);
            o += 4;
        }
        return r;
    }
    std::string name32() {
        if (!need(32)) return {};
        const char* c = reinterpret_cast<const char*>(p + o);
        o += 32;
        return std::string(c, std::find(c, c + 32, '\0'));
    }
};

}  // namespace hp
