#pragma once
// Level definitions (ApeLevelDef: EBOOT 0x3b4fd0-0x3b9b00). The level list (Scripts/Sly4HackPackLevels.xmb) makes one
// ApeLevelDef per <Level Name path>; each level's Scripts/Levels/<path>/Levels.xmb is then walked by the
// ApeLevelDefXMLLoader: a tree of element handlers keyed by dotted element paths ("LevelData.Level.combinedSan"),
// registered by LevelDefXml_RegisterHandlers 0x3b69e0. A handler returns 0 to stop the walk; when it returns non-zero
// and its "recurse" flag is set, the element's children are walked with the handler as their context.
//
// The level defs live in a binary tree keyed by Xmb_HashName(Name) (0xeba94c); the game iterates them by index
// (0x3b6d74 count, 0x3b6f00 i-th), i.e. in hash order: a std::map here.
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "xmb.h"

namespace ape {

struct LevelSceneFile {   // the 0x20-byte records at ApeLevelDef+0x128
    std::string path;     // "<name>.cooked" for a combinedSan, the .san name for a SceneFile
    float worldOffset[3] = {0, 0, 0};
    bool combined = false;
};

struct LevelSetting {     // the post / camera / light blocks (LevelData.Level.Camera, Bloom, Dof, ...): kept as nodes
    uint32_t element = 0; // the element's name hash
    std::string name;     // the handler's dotted path
};

// ApeLevelDef (0x490 bytes, ctor 0x3b4fd0)
struct ApeLevelDef {
    std::string name;                 // +0x000 (0x80)
    std::string path;                 // +0x080 (0x80) "AlterEgo/AlterEgoA"
    std::vector<uint32_t> includes;   // +0x100 hashes of LevelData.Level include="..."
    std::vector<LevelSceneFile> sceneFiles;   // +0x128
    std::vector<LevelSetting> settings;
    bool loaded = false;              // +0x22c: Levels.xmb read (or failed: set either way)
    int combinedDepth = 0;            // +0x248..0x24c: inside a combinedSan (its SceneFiles are part of the pack)
};

using LevelHandler = std::function<int(const XmbNode&)>;

// LevelDefXml_RegisterHandler 0x3b64bc: "A.B.C" -> handler node C under B under A
void LevelDefXml_RegisterHandler(const char* dottedPath, LevelHandler cb, bool recurse);
void LevelDefXml_RegisterHandlers();   // 0x3b69e0: the 38 LevelData.* handlers

// ApeLevelDef_LoadLevelList 0x3b6100: "Scripts/Sly4HackPackLevels.xml" (the .xmb); 0 on success, 1 on failure
int ApeLevelDef_LoadLevelList(const char* path);
// ApeLevelDef_LoadLevelXml 0x3b5fa4: Scripts/Levels/<path>/Levels.xmb into the def; returns the def's loaded flag
bool ApeLevelDef_LoadLevelXml(ApeLevelDef& def);

// a level being played: its definition and its packs (the cooked scene files, from our install's level packs: the
// chunk trees, leaves read on demand). The loading itself (FIOS async reads on the PS3, ApeLevelDef::AsyncFileCB
// 0x3b9618) is synchronous here.
struct ApeLevel {
    ApeLevelDef* def = nullptr;
    std::vector<std::unique_ptr<CookedTree>> packs;
};
bool ApeLevel_Load(ApeLevelDef& def, ApeLevel& out);

size_t ApeLevelDef_Count();                 // 0x3b6d74
ApeLevelDef* ApeLevelDef_At(size_t i);      // 0x3b6f00 (hash order)
ApeLevelDef* ApeLevelDef_Find(uint32_t nameHash);
ApeLevelDef* ApeLevelDef_Current();         // DAT_00eba8c8: the def the loaders fill

} // namespace ape
