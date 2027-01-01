#pragma once
// LOADTICK("what"): a step of a world's loading is done. The Wii U times it and keeps the picture alive meanwhile;
// nothing elsewhere.
#ifdef __WIIU__
#include "wiiu/wiiu_runtime.h"
#define LOADTICK(sz) CaneWiiU::LoadTick(sz)
#else
#define LOADTICK(sz) ((void)0)
#endif
