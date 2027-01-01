#pragma once
// A request on a worker thread, polled from a game loop or the launcher's UI thread (shadownet/shadownet.h calls
// block). The thread is detached and shares its state, so a screen that goes away mid-request never waits for it. Only
// the end of the program does (finishTasks).
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "shadownet/spy.h"
#ifdef __SWITCH__
#include "platform/switch/runtime.h"   // (AtGameEnd)
#endif

namespace shadownet {

// What the end of the program does with a task that still runs
enum class AtEnd {
    Refuse,   // its requests fail at once: it is asked again next time, or was only for a screen
    Finish,   // it gets kFinishMs first: the player's upload of a save
};
inline constexpr int kFinishMs = 8000, kLastMs = 300;

namespace detail {
struct RunningTasks {
    std::mutex mutex;
    std::condition_variable ended;
    int all = 0, toFinish = 0;
    bool wait(std::unique_lock<std::mutex>& lock, const int& count, int ms) {
        return ended.wait_for(lock, std::chrono::milliseconds(ms), [&] { return count == 0; });
    }
};
inline RunningTasks& runningTasks() {
    static RunningTasks* const r = new RunningTasks;   // (never destroyed: a worker may outlive everything else)
    return *r;
}
} // namespace detail

// The end of the program, before anything goes that a worker may use: first what is to finish, for a short time, and a
// moment for all others (a server that answers has done so by then); then every request is refused and the workers end
// (each has noted by then what waits for the next time: a score, a trophy). A server that never answers holds the end up
// for kFinishMs, and only when a save was on its way.
inline void finishTasks() {
    detail::RunningTasks& r = detail::runningTasks();
    std::unique_lock lock(r.mutex);
    r.wait(lock, r.toFinish, kFinishMs);
    r.wait(lock, r.all, kLastMs);
    lock.unlock();
    spy::refuse(true);
    lock.lock();
    r.wait(lock, r.all, 1000);
}

namespace detail {
// Runs finishTasks when the program ends by itself. Made by the first task, thus after what the tasks use (a game's
// Client is a static of its own) and gone before it.
struct TasksEnd {
#ifdef __SWITCH__
    // (there the game's end, before the program's. Registered here and not by the launcher: every game is an object of
    // its own with its own runningTasks, cmake/Switch.cmake)
    TasksEnd() { CaneSwitch::AtGameEnd(finishTasks); }
#endif
    ~TasksEnd() { finishTasks(); }
};
} // namespace detail

template <class T>
class Task {
public:
    // Starts fn on a worker (a running task is abandoned: its result is dropped).
    void start(std::function<T()> fn, AtEnd atEnd = AtEnd::Refuse) {
        static const detail::TasksEnd end;
        auto state = std::make_shared<State>();
        m_state = state;
        const int finish = atEnd == AtEnd::Finish ? 1 : 0;
        count(1, finish);
        std::thread([state, finish, fn = std::move(fn)]() mutable {
            {
                T value = fn();
                std::lock_guard g(state->mutex);
                state->value = std::move(value);
                state->done = true;
            }
            fn = nullptr;
            state.reset();
            count(-1, -finish);
        }).detach();
    }
    bool idle() const { return !m_state; }
    bool running() const {
        if (!m_state) return false;
        std::lock_guard g(m_state->mutex);
        return !m_state->done;
    }
    bool ready() const {
        if (!m_state) return false;
        std::lock_guard g(m_state->mutex);
        return m_state->done;
    }
    // The result once ready() (the task is idle again afterwards).
    T take() {
        T out{};
        if (!m_state) return out;
        {
            std::lock_guard g(m_state->mutex);
            out = std::move(m_state->value);
        }
        m_state.reset();
        return out;
    }
    void cancel() { m_state.reset(); }

private:
    struct State {
        std::mutex mutex;
        bool done = false;
        T value{};
    };
    static void count(int all, int finish) {
        detail::RunningTasks& r = detail::runningTasks();
        std::lock_guard g(r.mutex);
        r.all += all, r.toFinish += finish;
        r.ended.notify_all();
    }
    std::shared_ptr<State> m_state;
};

} // namespace shadownet
