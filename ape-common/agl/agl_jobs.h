#pragma once
// A frame's CPU work that needs no OpenGL. On the Switch its two spare cores do it while the game thread records the
// draws; elsewhere it runs where it is asked for. (The parts every platform splits up: agl_parallel.h.)
#if defined(CANE_DEKO3D)
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "job_pool.h"
#endif

namespace agl {
#if defined(CANE_DEKO3D)
inline constexpr bool kSpareCores = true;
#else
inline constexpr bool kSpareCores = false;
#endif
}  // namespace agl

namespace agl::jobs {
#if defined(CANE_DEKO3D)
inline cane::JobPool& Pool() {
    static cane::JobPool pool(2);
    return pool;
}
// work(0) .. work(lanes - 1) of a Lanes call, each taken once by whoever asks next.
struct LaneWork {
    std::atomic<int> next{0}, left{0};
    const std::function<void(int)>* work = nullptr;   // valid while a lane is left
    int lanes = 0;
    bool More() const { return next.load() < lanes; }
    void Run();
};
struct Shared {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::shared_ptr<LaneWork>> open;
};
inline Shared& TheShared() {
    static Shared s;
    return s;
}
inline void LaneWork::Run() {
    for (int lane; (lane = next.fetch_add(1)) < lanes;) {
        (*work)(lane);
        if (left.fetch_sub(1) == 1) {
            std::lock_guard lock(TheShared().mutex);
            TheShared().changed.notify_all();
        }
    }
}
// Waits until done(), which is asked with the lock held, and helps with open lanes meanwhile.
template <class F> void WaitUntil(F&& done) {
    Shared& s = TheShared();
    std::unique_lock lock(s.mutex);
    while (!done()) {
        std::shared_ptr<LaneWork> help;
        for (const auto& w : s.open)
            if (w->More()) help = w;
        if (!help) {
            s.changed.wait(lock);
            continue;
        }
        lock.unlock();
        help->Run();
        help.reset();
        lock.lock();
    }
}
// One job at a time; Wait before reading its results.
class Async {
public:
    void Start(std::function<void()> job) {
        Wait();
        {
            std::lock_guard lock(TheShared().mutex);
            m_busy = true;
        }
        // (Done ends the wait too when the pool drops the job at the game's end)
        Pool().Push([done = std::make_shared<Done>(m_busy), job = std::move(job)] { job(); });
    }
    void Wait() {
        WaitUntil([this] { return !m_busy; });
    }

private:
    struct Done {
        bool& busy;
        explicit Done(bool& b) : busy(b) {}
        ~Done() {
            std::lock_guard lock(TheShared().mutex);
            busy = false;
            TheShared().changed.notify_all();
        }
    };
    bool m_busy = false;
};
// work(0) .. work(lanes - 1), each once, on this thread and whichever others are free; returns when all are done.
inline void Lanes(int lanes, const std::function<void(int)>& work) {
    if (lanes < 2) {
        if (lanes == 1) work(0);
        return;
    }
    Shared& s = TheShared();
    auto mine = std::make_shared<LaneWork>();
    mine->left = lanes, mine->work = &work, mine->lanes = lanes;
    {
        std::lock_guard lock(s.mutex);
        s.open.push_back(mine);
        s.changed.notify_all();
    }
    for (int i = 0; i < 2; ++i) Pool().Push([mine] { mine->Run(); });
    mine->Run();
    std::unique_lock lock(s.mutex);
    s.changed.wait(lock, [&] { return mine->left.load() == 0; });
    std::erase(s.open, mine);
}
#else
class Async {
public:
    template <class F> void Start(F&& job) { job(); }
    void Wait() {}
};
template <class F> void Lanes(int lanes, const F& work) {
    for (int lane = 0; lane < lanes; ++lane) work(lane);
}
#endif
}  // namespace agl::jobs
