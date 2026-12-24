#pragma once

#include <memory>
#include "dev_rpc.h"

namespace slyforge::dev {
// Opt-in Test World diagnostics. No engine objects cross the thread boundary.
inline bool requested = false;
class Server {
    struct Impl;
    History events;
    std::unique_ptr<Impl> impl;
public:
    Server();
    ~Server();
    bool start(bool edit = false, ReloadQueue::Loader reload = {}, std::string debugProject = {}, bool shader = false);
    History& history() { return events; }
    void pumpReload(const Snapshot&, const ReloadQueue::Apply&, const std::string& project);
    void pump(const Snapshot&, const std::function<bool(float)>& apply);
    void publish(Snapshot);
};
}
