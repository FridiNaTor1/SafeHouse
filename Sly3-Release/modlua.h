#pragma once

#include <string>
#include <utility>
#include <vector>

namespace sly3mod {

// Each pair contains an enabled package id and its validated Lua entry path.
void LoadScripts(const std::vector<std::pair<std::string, std::string>>& sources);
void WorldReady(int record, const std::string& code, const char* region);
void DrawHudMessages();

} // namespace sly3mod
