#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

namespace ape {

class ParticleRandom {
public:
    ParticleRandom(uint32_t state, uint16_t value) : state_(state), value_(value) {}

    uint32_t State() const { return state_; }

    // Use one batch per stream at a time. The first draw uses the stored value,
    // followed by one state step and then continuation steps. Closing the batch
    // stores the next value, even for an empty batch.
    class Batch {
    public:
        explicit Batch(ParticleRandom& stream) : stream_(stream) {}
        Batch(const Batch&) = delete;
        Batch& operator=(const Batch&) = delete;

        ~Batch() {
            const uint32_t next = count_ <= 1 ? Step(stream_.state_) : Continue(word_);
            stream_.value_ = uint16_t(next);
            stream_.state_ = std::rotl(next, 16);
        }

        float Unit() {
            uint16_t value = stream_.value_;
            if (count_ != 0) {
                word_ = count_ == 1 ? Step(stream_.state_) : Continue(word_);
                value = uint16_t(word_);
            }
            ++count_;
            return float(value) * 1.5259022e-05f;
        }

    private:
        static uint32_t Step(uint32_t state) {
            return (std::rotl(state, 4) + std::rotl(state, 16)) ^ 0x87654321u;
        }
        static uint32_t Continue(uint32_t word) {
            return (std::rotl(word, 20) + word) ^ 0x87654321u;
        }

        ParticleRandom& stream_;
        uint32_t word_ = 0;
        std::size_t count_ = 0;
    };

private:
    uint32_t state_;
    uint16_t value_;
};

}  // namespace ape
