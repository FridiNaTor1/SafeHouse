#pragma once

struct ALO;
struct SW;

namespace sly3
{
void ConfigureModSeaTest(int shipOid, bool traffic, int patrolOid);
bool StartModTestWorld(SW* world);
bool FModTestWorld(const SW* world);
inline constexpr int kModTestFloorHalfSize = 24000;
bool FModTestFloor(const SW* world);
ALO* CreateModTestWorldFloor(SW* world);
}
