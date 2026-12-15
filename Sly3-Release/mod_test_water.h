#pragma once

#include <memory>

struct ALO;
struct GLOBSET;

namespace sly3 {
std::shared_ptr<GLOBSET> BuildTestSea(ALO* floor);
void AppendTestDeckEffects(GLOBSET& model);
void AppendTestWake(GLOBSET& model, float halfLength, float halfBeam);
void AdvanceTestSea(float seconds);
}
