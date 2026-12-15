#pragma once
#include "behavior_bridge.h"

struct FONTBRX;
struct SW;

namespace slyforge {
const behavior::StyleResult* currentStyle(std::string_view key);
const behavior::PanelResult* currentPanel(behavior::Kind kind, std::string_view key);
bool equippedPanelInput(int id, behavior::AbilityFrame& frame);
bool driverPanelInput(SW* world, std::string_view key, behavior::VehicleFrame& frame);

// Called on the normal game HUD path. Never executes guest code while drawing.
// True also covers an intentionally empty panel. Keep legacy gauges suppressed.
bool drawPanel(behavior::Kind kind, std::string_view key, const FONTBRX& font,
               const FONTBRX* icons = nullptr, int button = -1);
}
