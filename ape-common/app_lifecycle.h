#pragma once

namespace ape {

enum AppState : int { App_Starting = 0, App_Running = 1, App_SystemMenu = 2, App_Exit = 4 };

// When multiple events are posted before a check, the highest priority wins.
enum class AppEvent { None, Resume, OpenSystemMenu, Exit };

class AppLifecycle {
public:
    AppState State() const { return m_state; }
    void SetState(AppState state) { m_state = state; }

    void PostEvent(AppEvent event);
    // Menu and resume events are consumed. Returns false once exit is applied.
    bool ApplyEvents();

private:
    AppState m_state = App_Starting;
    AppEvent m_pending = AppEvent::None;
};

} // namespace ape
