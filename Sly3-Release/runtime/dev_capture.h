#pragma once

#include "dev_entry.h"
#include "dev_snapshot.h"
#include <atomic>
#include <optional>

namespace slyforge::dev {
// Retain only aggregate counters for 120 completed simulation steps. Repeated
// inspection of the same tick does not turn interpolation into extra data.
class FrameHistory {
public:
    static constexpr unsigned Capacity = 120;
    struct Sample {
        uint64_t sequence{}, epoch{};
        unsigned serial{};
        TickTotals total{};
        uint64_t wallNs{};
        std::optional<uint64_t> threadCpuNs;
        uint64_t calls{}, callbacks{}, services{}, skipped{};
    };
    using Entry = std::shared_ptr<const Sample>;

    void publish(const Snapshot& snapshot, uint64_t wallNs, std::optional<uint64_t> threadCpuNs) {
        if (!snapshot.inWorld || !snapshot.worldEpoch || !snapshot.worldSerial || !snapshot.profile) {
            previous = {};
            published.store(0);
            return;
        }
        const auto& t = snapshot.profile->total;
        const auto seq = published.load();
        const bool same = previous && previous->epoch == snapshot.worldEpoch &&
                          previous->serial == snapshot.worldSerial;
        if (same && t.ticks == previous->total.ticks) return;
        const bool reset = !same || seq == UINT64_MAX || t.ticks != previous->total.ticks + 1;
        auto sample = std::make_shared<Sample>();
        sample->sequence = reset ? 1 : seq + 1;
        sample->serial = snapshot.worldSerial;
        sample->epoch = snapshot.worldEpoch;
        sample->total = t;
        sample->wallNs = wallNs;
        sample->threadCpuNs = threadCpuNs;
        for (const auto& mod : snapshot.profile->mods) {
            sample->calls += mod.work.hostCalls;
            sample->callbacks += mod.work.callbacks;
            sample->services += mod.work.serviceCalls;
            sample->skipped += mod.work.skipped;
        }
        previous = std::move(sample);
        entries[previous->sequence % entries.size()].store(previous);
        published.store(previous->sequence);
    }

    // The first sample is the baseline. World changes, torn ranges, or a gap
    // in the tick counter make the whole requested capture unavailable.
    std::vector<Entry> read(const Snapshot& snapshot, unsigned frames) const {
        if (!frames || frames > Capacity || !snapshot.inWorld) return {};
        const auto end = published.load();
        if (end <= frames) return {};
        std::vector<Entry> samples;
        samples.reserve(frames + 1);
        for (unsigned i = 0; i <= frames; ++i) {
            const auto sequence = end - frames + i;
            auto next = entries[sequence % entries.size()].load();
            if (!next || next->sequence != sequence || next->epoch != snapshot.worldEpoch ||
                next->serial != snapshot.worldSerial) return {};
            if (i) {
                const auto& prev = *samples.back();
                if (next->total.ticks != prev.total.ticks + 1 || next->wallNs < prev.wallNs ||
                    next->total.elapsedNs < prev.total.elapsedNs || next->total.overruns < prev.total.overruns ||
                    next->calls < prev.calls || next->services < prev.services ||
                    next->callbacks < prev.callbacks || next->skipped < prev.skipped) return {};
            }
            samples.push_back(std::move(next));
        }
        return samples;
    }
private:
    Entry previous;
    std::array<PublishedEntry<Entry>, Capacity + 1> entries{};
    std::atomic<uint64_t> published{};
};
}
