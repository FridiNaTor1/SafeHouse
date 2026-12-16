#pragma once

#include "dispatch_status.h"

namespace slyforge {
// A missed callback supplies no thrust or authorization. Keep an existing
// held slot for one retry so a busy tick does not consume the button press.
class HeldAbility {
    bool pending = false;
public:
    template<class Check>
    bool keep(bool held, Check eligible) {
        DispatchStatus dispatch;
        const bool allowed = held && eligible();
        const bool retry = held && !allowed && dispatch.deferred() && !pending;
        pending = retry;
        return allowed || retry;
    }

    bool deferred() const { return pending; }
};
}
