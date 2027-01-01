#pragma once
// Sly 4's streamed files (/Streaming/<group>.ftd: a character's animations, an IGC's clips and sound streams;
// ftd.h reads the directory). Their Havok animations join a loaded level's animation library.
#include "cooked.h"

#include <cstddef>
#include <span>
#include <string>

namespace cane::sly4 {

struct StreamedAnims {
    size_t added = 0, present = 0, failed = 0;
};

// the FTD's .anim.hkx entries, converted to the native form and appended to the cooked level as HKAF chunks of its
// "Havok Anim" profile (named as the level's own: the file name without ".anim.hkx"); the level must not be
// indexed yet (World::Load indexes it)
StreamedAnims addStreamedAnimations(hp::Cooked& cooked, std::span<const uint8_t> ftd);

}  // namespace cane::sly4
