#include "gui_render.h"

#include "../../agl/render2d_gui.h"

namespace gui {

namespace {
Render2dGui g_default;
}

void InstallBentleyGuiRenderer() { SetRenderer(&g_default); }

} // namespace gui
