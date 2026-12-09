#pragma once
// A request on a worker thread, polled from a game loop or the launcher's UI thread (shadownet/shadownet.h calls
// block). The thread is detached and shares its state, so a screen that goes away mid-request never waits for it.
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace shadownet {

template <class T>
class Task {
public:
    // Starts fn on a worker (a running task is abandoned: its result is dropped).
    void start(std::function<T()> fn) {
        auto state = std::make_shared<State>();
        m_state = state;
        std::thread([state, fn = std::move(fn)]() mutable {
            T value = fn();
            std::lock_guard g(state->mutex);
            state->value = std::move(value);
            state->done = true;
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
    std::shared_ptr<State> m_state;
};

} // namespace shadownet
