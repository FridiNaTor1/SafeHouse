#pragma once
#include "level_api.h"
#include <glm/vec3.hpp>
#include "../../tools/SlyForgeSDK/guest/include/sly/ship.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/plot.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/atlas.h"

struct CAMERA;
struct ALO;
struct LO;
namespace slyforge::commands::atlasApi {
bool inCabin(const LO*);
bool takeCrewRefresh(const SW*);
void deckInput(const LO*,float&,uint32_t&);
bool chooseCabinCrew(const LO*,int);
using Owner = const levelApi::Store*;
bool ownsMap(Owner owner);
int coastAt(float xCm, float yCm, float& influence);
Status prepare(Owner, const Session&, uint32_t, const void*, uint32_t, std::vector<uint8_t>&);
Status commit(Owner, const Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
Status inspect(Owner, const Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
void release(Owner);
void preload(Owner);
void tick(Owner);
void drawPlot();
void clearBerth(SW*);
void updateBerth(SW*);
void guideActor(SW*);
void finishBoarding(SW*);
void berthView(SW*,CAMERA&);
bool openPassage(const ALO*,const glm::vec3&,const glm::vec3&);
void filterRail(SW*,SCENE&,const std::vector<ALO*>&);
void append(SCENE&, SW*);
}
