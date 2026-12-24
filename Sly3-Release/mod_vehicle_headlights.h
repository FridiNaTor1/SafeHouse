#pragma once

struct SW;
struct SCENE;

namespace sly3
{
void UpdateModVehicleHeadlightInput(const SW* world);
void UpdateModVehicleHeadlightDraw(const SW* world);

class ModVehicleHeadlightDrawScope
{
public:
    ModVehicleHeadlightDrawScope(SCENE& scene, const SW* world);
    ~ModVehicleHeadlightDrawScope();
    ModVehicleHeadlightDrawScope(const ModVehicleHeadlightDrawScope&) = delete;
    ModVehicleHeadlightDrawScope& operator=(const ModVehicleHeadlightDrawScope&) = delete;
private:
    SCENE& m_scene;
    bool m_appended = false;
};
}
