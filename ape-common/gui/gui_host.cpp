#include "gui_host.h"

namespace gui {
namespace {
GuiHost g_host;
}

void SetHost(const GuiHost& host) { g_host = host; }
const GuiHost& Host() { return g_host; }

std::vector<uint8_t> ReadResource(std::string_view path) {
    if (g_host.readResource) return g_host.readResource(path);
    return {};
}

} // namespace gui
