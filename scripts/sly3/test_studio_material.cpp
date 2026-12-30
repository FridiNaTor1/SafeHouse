// Standalone C++17 test. No game, GPU context or installed packs required.
#include "../../Sly3-Release/shader_studio_material.h"

#include <cstdio>
#include <limits>

namespace {
struct Color {
    float x = 1.f, y = 1.f, z = 1.f, w = 1.f;
    bool unchanged() const { return x == 1.f && y == 1.f && z == 1.f && w == 1.f; }
};

float control(float packed, bool second) {
    const float code = packed * 1048576.f;
    return (second ? std::floor(code / 1024.f) : std::fmod(code, 1024.f)) / 1023.f;
}
}

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main() {
    namespace m = slyforge::packs::studioMaterial;
    Color record;
    CHECK(!m::apply(record, 100, .05f) && record.unchanged());
    m::set(0, 1, 1, 1, 1, 1);
    CHECK(!m::apply(record, 200, .05f) && record.unchanged());
    m::set(1, 1, 1, 1, 1, 1);
    CHECK(!m::apply(record, 0, 0.f) && record.unchanged());
    CHECK(m::apply(record, 75, 0.f) && record.x == -3.f && record.w == 1.f);
    CHECK(control(record.y, false) == 1.f && control(record.y, true) == 0.f);
    CHECK(control(record.z, false) == 0.f && control(record.z, true) == 1.f);
    CHECK(m::apply(record, 0, .05f) && record.x == -2.f && record.w == 1.f);
    CHECK(control(record.y, false) == 0.f && control(record.y, true) == 1.f && record.z == 0.f);
    CHECK(m::apply(record, 200, .05f) && record.x == -3.f && record.w == 1.f);
    CHECK(record.y == 1.f - 1.f / 1048576.f && record.z == record.y);

    for (unsigned i = 0; i <= 1023; ++i) {
        const float k = float(i) / 1023.f;
        m::set(.65f, k, k, 1.f - k, .5f * k, .25f);
        CHECK(m::apply(record, 100, .025f) && record.w == 1.f);
        CHECK(std::abs(-record.x - 2.f - k * .65f) <= 2e-7f);
        CHECK(std::abs(control(record.y, false) - k * .65f) <= .00049f);
        CHECK(std::abs(control(record.y, true) - (1.f - k) * .65f) <= .00049f);
        CHECK(std::abs(control(record.z, false) - k * .325f) <= .00049f);
        CHECK(std::abs(control(record.z, true) - .1625f) <= .00049f);
    }

    record = {};
    m::set(1.f, -1.f, 0.f, 0.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN());
    CHECK(!m::apply(record, 100, .05f) && record.unchanged());
    m::set(1.f, 1.f, 1.f, 1.f, 1.f, 1.f);
    m::clear();
    CHECK(!m::apply(record, 100, .05f) && record.unchanged());
    std::puts("Studio material controls passed");
}
