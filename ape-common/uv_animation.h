#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace hp {
struct MaterialAnimation;
}

namespace ape {

// The three MTLC channels animate U, V, and rotation in turns around a pivot.
class UvAnimation {
public:
    void AddChannel(const hp::MaterialAnimation& record);
    void SetChannelValue(std::size_t channel, float value);
    bool Present() const { return present_; }
    // The caller supplies a random sample in [0, 1] whenever a channel begins a delay.
    void Advance(float dt, float (*randomUnit)());
    bool Transform(float scaleU, float scaleV, float row0[4], float row1[4]) const;

private:
    struct Channel {
        void Advance(float dt, float (*randomUnit)());

        float speed = 0, steps = 0, limit = 1, delayMin = 0, delayMax = 0, playTime = 0;
        float pivotU = 0.5f, pivotV = 0.5f;
        uint8_t mode = 0;  // 0 wraps, 1 ping-pongs, 3 is off
        bool sine = false;
        bool waiting = false;
        float value = 0, timer = 0, phase = 0;
    };

    bool present_ = false;
    bool grid_ = false;
    std::array<Channel, 3> channels_{};
};

}  // namespace ape
