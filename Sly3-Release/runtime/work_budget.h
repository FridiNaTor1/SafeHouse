#pragma once

#include "host.h"
#include <algorithm>
#include <deque>
#include <chrono>
#include <cstdint>

namespace slyforge {
struct Work {
    uint64_t callbacks{}, hostCalls{}, serviceCalls{}, skipped{}, elapsedNs{}, peakNs{};
};

struct TickTotals {
    uint64_t frame{}, ticks{}, elapsedNs{}, peakNs{}, overruns{};
};

// One outer simulation tick, even if it runs several physics steps. Only time
// inside synchronous guest dispatch counts. Service time belongs to the caller
// and is not billed a second time when the provider enters WAMR.
class WorkBudget {
public:
    static constexpr uint64_t TargetNs = 2'000'000;
    static constexpr unsigned MaxDispatches = 16;
    enum class Result { Skipped, Failed, Ok };

    // GameHost prepares each slot before module initialization. Keep references
    // stable when a nested call dispatches to another registered module.
    void prepare(size_t slot) {
        if (slot >= mods.size()) mods.resize(slot + 1);
    }

    template<class Clock = std::chrono::steady_clock, class Callback>
    Result run(size_t slot, Callback callback) {
        prepare(slot);
        auto& m = mods[slot];
        if (m.entries >= MaxDispatches || spent >= TargetNs ||
            (priority != None && priority != slot)) {
            ++m.cost.skipped;
            m.missed = true;
            return Result::Skipped;
        }
        priority = None;
        const auto start = Clock::now();
        const bool ok = callback();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        spent += ns;
        m.tickNs += ns;
        ++m.entries;
        ++m.cost.callbacks;
        m.lastTurn = total.ticks + 1;
        return ok ? Result::Ok : Result::Failed;
    }

    void traffic(size_t slot, uint64_t calls, uint64_t services) {
        mods[slot].cost.hostCalls += calls;
        mods[slot].cost.serviceCalls += services;
    }

    void finish(uint64_t frame, bool stepped) {
        // Do not dilute the average with pause or interpolation-only frames.
        if (!stepped && !spent && std::none_of(mods.begin(), mods.end(),
            [](const auto& m) { return m.entries || m.missed; })) return;
        priority = None;
        total.frame = frame;
        ++total.ticks;
        total.elapsedNs += spent;
        total.peakNs = std::max(total.peakNs, spent);
        if (spent >= TargetNs) ++total.overruns;
        for (size_t i = 0; i < mods.size(); ++i) {
            auto& m = mods[i];
            m.cost.elapsedNs += m.tickNs;
            m.cost.peakNs = std::max(m.cost.peakNs, m.tickNs);
            // Preserve engine call order. After overload, give the longest
            // waiting owner first refusal for at most one tick. No queued
            // physics inputs or pointers survive the current call.
            if (spent >= TargetNs && m.missed && !m.entries &&
                (priority == None || mods[priority].lastTurn > m.lastTurn)) priority = i;
            m.tickNs = m.entries = 0;
            m.missed = false;
        }
        spent = 0;
    }

    const TickTotals& totals() const { return total; }
    const Work& cost(size_t slot) const { return mods[slot].cost; }
private:
    struct Slot {
        Work cost;
        uint64_t tickNs{}, lastTurn{};
        unsigned entries{};
        bool missed{};
    };
    static constexpr size_t None = SIZE_MAX;
    std::deque<Slot> mods;
    size_t priority{None};
    uint64_t spent{};
    TickTotals total{};
};
}
