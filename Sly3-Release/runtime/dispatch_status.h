#pragma once

namespace slyforge {
// A failed callback may mean a missing grant, invalid response or a trap.
// Only an actual scheduling skip may preserve a visible modal interaction.
class DispatchStatus final {
    inline static thread_local DispatchStatus* active{};
    DispatchStatus* previous = active;
    bool postponed = false;
public:
    DispatchStatus() { active = this; }
    ~DispatchStatus() { active = previous; }
    DispatchStatus(const DispatchStatus&) = delete;
    DispatchStatus& operator=(const DispatchStatus&) = delete;
    static void skipped() { if (active) active->postponed = true; }
    bool deferred() const { return postponed; }
};
}
