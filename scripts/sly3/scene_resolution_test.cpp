// Standalone C++17. No driver, game files or persistent settings required.
#include "../../Sly3-Release/scene_resolution.h"
#include <cstdio>

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::fprintf(stderr, "scene_resolution:%d: %s\n", __LINE__, #__VA_ARGS__); return 1; \
} } while (false)

int main() {
    using namespace sly3::resolution;
    const Size picture{1920, 1080}, fsr{1280, 720};
    CHECK(same(choose(picture, 50, true, false, {}, 0, false), {960, 540}));
    CHECK(same(choose(picture, 75, true, false, {}, 0, false), {1440, 810}));
    CHECK(same(choose(picture, 200, true, false, {}, 0, false), {3840, 2160}));
    CHECK(same(choose(picture, 100, true, false, {}, 0, false), picture));
    CHECK(same(choose(picture, 201, true, false, {}, 0, false), picture));
    CHECK(same(choose(picture, 0, true, false, {}, 0, false), picture));
    // VR, explicit height, fixed aspect and FSR must not stack scale factors.
    CHECK(same(choose(picture, 200, false, false, {}, 0, false), picture));
    CHECK(same(choose(picture, 200, true, true, fsr, 900, false), fsr));
    CHECK(same(choose(picture, 50, true, true, {}, 0, false), picture));
    CHECK(same(choose(picture, 50, true, true, {}, 900, false), {1600, 900}));
    CHECK(same(choose(picture, 50, true, false, {}, 2160, true), picture));
    CHECK(same(choose(picture, 50, true, false, {}, 2160, false), {3840, 2160}));
    CHECK(same(choose({1440, 1080}, 125, true, false, {}, 0, false), {1800, 1350}));
    CHECK(same(choose({1365, 767}, 50, true, false, {}, 0, false), {683, 384}));
    CHECK(same(choose({1, 1}, 50, true, false, {}, 0, false), {1, 1}));
    for (const Size size : {Size{1365, 767}, Size{3440, 1440}, Size{1920, 810}, Size{819, 1024}}) {
        for (int p = 50; p <= 200; ++p) {
            const auto scaled = choose(size, p, true, false, {}, 0, false);
            CHECK(scaled.w == (size.w * p + 50) / 100);
            CHECK(scaled.h == (size.h * p + 50) / 100);
        }
    }

    CHECK(supported(2, 4 | 8) == 0);
    CHECK(supported(4, 2 | 8) == 2);
    CHECK(supported(16, 2 | 8) == 8);
    CHECK(supported(0, 30) == 0 && supported(1, 30) == 0);
    CHECK(supported(3, 30) == 2 && supported(8, 0) == 0);
    CHECK(sampleRange(1) == 0 && sampleRange(16) == 30);
    CHECK(nextSample(0, 1, 4 | 8) == 4 && nextSample(2, 1, 4 | 8) == 4);
    CHECK(nextSample(4, -1, 4 | 8) == 0 && nextSample(16, -1, 4 | 8) == 8);
    CHECK(nextSample(8, 1, 4 | 8) == 8 && nextSample(8, 0, 4 | 8) == 0);
    CHECK(nextSample(8, 1, 30) == 16 && nextSample(0, -1, 30) == 0);

    const Limits desktop{{16384, 16384}, 30, budget(false, false, 0, 0)};
    const auto full = plan({3840, 2160}, 4, desktop, pixels(picture) * 12);
    CHECK(same(full.size, {3840, 2160}) && full.samples == 4);
    CHECK(plan({3840, 2160}, 16, desktop, pixels(picture) * 12).samples == 4);
    CHECK(budget(true, false, 0, 0) < budget(false, false, 0, 0));
    CHECK(budget(false, true, 256, 0) == 128 * mib);
    CHECK(budget(false, true, 2048, 1024 * mib) == 256 * mib);
    CHECK(!valid(plan(picture, 4, {{4096, 4096}, 30, 0xff}, 0xff).size));
    CHECK(!valid(plan(picture, 4, {{4096, 4096}, 30, budget(false, true, 0, 0)}).size));
    CHECK(!valid(plan({0, 0}, 4, desktop).size));
    CHECK(!valid(plan(picture, 4, {}).size));
    CHECK(same(plan({7680, 2160}, 4, {{3840, 2160}, 30, 0}).size, {3840, 1080}));
    CHECK(same(plan({3840, 2160}, 4, {{8192, 1080}, 30, 0}).size, picture));

    for (const Size size : {picture, Size{8192, 8192}, Size{1, 16384}, Size{2147483647, 2147483647}}) {
        for (int memory : {1, 8, 16, 64, 128, 320, 512, 2048}) {
            const Limits caps{{8192, 4096}, 4 | 16, std::uint64_t(memory) * mib};
            const auto target = plan(size, 16, caps);
            CHECK(valid(target.size) && fits(target.size, caps.maximum) && fits(target.size, size));
            CHECK(pixels(target.size) * bytesPerPixel(target.samples) <= caps.bytes);
            CHECK(!target.samples || (target.samples & caps.sampleMask));
        }
    }

    Target attempt{{3840, 2160}, 8};
    for (int n : {4, 0}) {
        attempt = retry(attempt, picture, 4 | 8);
        CHECK(attempt.samples == n && same(attempt.size, {3840, 2160}));
    }
    for (int h : {1080, 810, 540, 0}) {
        attempt = retry(attempt, picture, 4 | 8);
        CHECK(attempt.samples == 0 && attempt.size.h == h);
    }
    std::puts("Scene resolution, FSR exclusivity, sample masks, caps and fallback passed.");
    return 0;
}
