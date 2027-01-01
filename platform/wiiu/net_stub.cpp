// Wii U builds: ShadowNet's parts of the game without a network (Sly2-Release/cloudsave.h and speedrun.h; the Makefile
// leaves cloudsave.cpp and speedrun.cpp out). The data access pages have no Cross-Saves, and there is no launcher that
// starts a speedrun. The trophies do nothing without their module (trophies.h, CANE_TROPHIES).
#include "../../Sly2-Release/cloudsave.h"
#include "../../Sly2-Release/speedrun.h"

namespace cloudsave
{
uint32_t BtnUpload() { return 0; }
const char* SzUploadGlyph() { return ""; }
std::string StrHint() { return {}; }
void Start(int, int) {}
bool FOpen() { return false; }
bool FUpdate(bool, bool, bool) { return false; }
std::string StrMessage() { return {}; }
std::string StrPrompt() { return {}; }
int NPrompt() { return 0; }
}  // namespace cloudsave

void SpeedrunInit() {}
bool FSpeedrun() { return false; }
void SpeedrunNewGame() {}
void SpeedrunExitMovie(const uint8_t*) {}
void SpeedrunFrame() {}
void DrawSpeedrun(int, int) {}
std::vector<std::string> AstrModsActive() { return {}; }
