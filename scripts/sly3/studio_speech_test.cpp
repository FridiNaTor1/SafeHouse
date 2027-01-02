// Standalone C++17 check. Synthetic cues, no assets or audio device required.
#include "../../Sly3-Release/studio_speech.h"
#include <cstdio>
#include <limits>

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::fprintf(stderr, "studio_speech:%d: %s\n", __LINE__, #__VA_ARGS__); return 1; \
} } while (false)

using namespace studio_speech;

static bool same(Pose a, Pose b) {
    return a.upper == b.upper && a.lower == b.lower && a.left == b.left &&
           a.right == b.right && a.spread == b.spread && a.forward == b.forward &&
           a.chin == b.chin;
}

int main() {
    std::vector<Key> keys;
    CHECK(!evaluate(keys, 0, 3).active);
    append(keys, 0, 13895);
    append(keys, 2, -1);
    append(keys, 8, 13896);
    append(keys, 8, 13901);
    append(keys, 13, 13900);
    append(keys, 83, 13900);
    append(keys, 94, 13898);
    append(keys, 119, 13899);
    append(keys, 122, 13897);
    CHECK(keys.size() == 7 && keys[1].goal == 13901);
    constexpr float end = 2.f;
    CHECK(!evaluate(keys, -0.01f, end).active);
    CHECK(!evaluate(keys, std::numeric_limits<float>::quiet_NaN(), end).active);
    CHECK(!evaluate(keys, end, end).active);
    CHECK(!evaluate(keys, 122 / 60.f, end).active);

    // Every reachable target lands on its original timestamp, even after seeking.
    for (auto k : keys) {
        const float t = k.tick / 60.f;
        if (t >= end) continue;
        auto at = evaluate(keys, t, end);
        CHECK(at.active && at.from == k.goal && same(at.pose, shape(k.goal)));
        CHECK(same(at.pose, evaluate(keys, t, end).pose));
    }
    CHECK(shape(13901).lower < 0 && shape(13900).lower > 0);
    CHECK(same(evaluate(keys, 48 / 60.f, end).pose, {}));
    float activity = 1.f;
    CHECK(phraseAccent(keys, 48 / 60.f, end, &activity) == 0 && activity == 0);
    CHECK(phraseAccent(keys, 13 / 60.f, end, &activity) > .85f && activity > .9f);
    CHECK(phraseAccent(keys, end, end) == 0);

    for (int fps : {30, 60, 120}) {
        for (int frame = 0; frame < 2 * fps; ++frame) {
            float t = float(frame) / fps;
            auto sample = evaluate(keys, t, end);
            auto beat = phraseAccent(keys, t, end, &activity);
            CHECK(sample.active && sample.mix >= 0 && sample.mix <= 1);
            CHECK(beat >= 0 && beat <= 1 && activity >= 0 && activity <= 1);
            CHECK(sample.to != 13897);
            finishLine(sample, end);
            CHECK(std::isfinite(sample.pose.lower));
        }
    }
    auto last = evaluate(keys, end - .001f, end);
    finishLine(last, end);
    CHECK(std::abs(last.pose.lower) < .001f);
    std::puts("studio_speech passed");
}
