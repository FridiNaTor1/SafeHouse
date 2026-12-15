#pragma once

struct ALO;
struct SW;

namespace sly3
{
void ConfigureModSeaTest(int shipOid, bool traffic, int patrolOid);
bool StartModTestWorld(SW* world);
bool FModTestWorld(const SW* world);
ALO* CreateModTestWorldFloor(SW* world);
}
