#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hp::hk {

struct Qs {
    std::array<float, 3> t{0, 0, 0};
    std::array<float, 4> r{0, 0, 0, 1};  // x y z w
    std::array<float, 3> s{1, 1, 1};
};

struct Skeleton {
    std::string name;
    std::vector<std::string> bones;
    std::vector<int> parents;
    std::vector<Qs> reference;
    std::vector<float> referenceFloats;
    std::vector<std::string> floatSlots;
};

inline float dequantizeSplineValue(uint32_t value, int bits, float lo, float hi) {
    return lo + (hi - lo) * float(value) / float((1u << bits) - 1);
}

}  // namespace hp::hk
