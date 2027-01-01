#pragma once
// The game's skeleton maps: the level's HKMF resources (Actors/Rioichi/Rioichi_SlyToRioichi.hkx, installed
// as HKN1 with the codec-6 little-endian packfile as its tail) hold Havok hkaSkeletonMapper objects. The AnimSets name
// them (Rioichi_AnimSet_Default h_a80f1e14="SKELMAP_SlyToRioichi", <Anim map=...>): another character's clips (Sly's)
// played on this skeleton (Rioichi's, every ancestor's, the costumes'). Read here into SkeletonMapper records; the world
// maps a pose through one (world::World::skeletonMapper) instead of matching bones by name.
#include <cstdint>
#include <string>
#include <vector>

#include "bytes.h"
#include "world/world.h"

namespace cane::sly4 {

// HKMF bytes (HKN1 or a packfile) -> the mappers in it (A: the clips' skeleton, B: the one they play on); `log` for errors
std::vector<world::SkeletonMapper> ReadSkeletonMappers(const hp::Bytes& data, std::string* error = nullptr);

}  // namespace cane::sly4
