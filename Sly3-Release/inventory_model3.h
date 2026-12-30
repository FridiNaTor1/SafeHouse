#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct ALO;
struct SW;

namespace sly3::inventory {

// An editor placement is an ordinary, movable ALO with one root and an
// otherwise empty glob set. The only payload is an installed-model reference.
// The game's group, scripts, physics and source files are never copied.
bool BuildRecord(int world, int group, int row, int oid, int newOid, const float point[3],
                 std::vector<uint8_t>& record, std::string& reason);
bool Resolved(const ALO& object, int world, int group, int row, int oid);
// Editor only. Call after a newer scene replaced this world's display.
void RetireEditorModels(SW& oldWorld);

} // namespace sly3::inventory
