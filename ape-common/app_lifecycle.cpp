#include "app_lifecycle.h"

#include <utility>

namespace ape {

void AppLifecycle::PostEvent(AppEvent event) {
    if (event > m_pending) m_pending = event;
}

bool AppLifecycle::ApplyEvents() {
    if (m_pending == AppEvent::Exit || m_state == App_Exit) {
        m_state = App_Exit;
        m_pending = AppEvent::Exit;
        return false;
    }

    const auto event = std::exchange(m_pending, AppEvent::None);
    if (event == AppEvent::OpenSystemMenu) m_state = App_SystemMenu;
    else if (event == AppEvent::Resume) m_state = App_Running;
    return true;
}

} // namespace ape
