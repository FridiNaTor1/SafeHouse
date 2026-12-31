#pragma once
// The game's GUI system, the part the boot needs (EBOOT ui: 0x39d000-0x3ab000; Sanzaru's "H6I" scenes). A scene is an
// XMB under Scripts/UI (<H6I><assets/><Scripts/><instances/>) plus, for GUI_Common, a cooked .san pack holding its
// textures. The boot loads the string table, GUI_Common (pack + Scripts/UI/Common.xmb: the fonts' pages) and the
// FrontEnd scene's preloaded textures (the legal screens). Drawing the scenes (frames, clones, 3D text) is the next
// step of the UI work (notes/ENGINE.md).
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../ui/gui_widget.h"
#include "../ape/apefs.h"
#include "../ape/xmb.h"

namespace gui {

struct GuiScene {
    std::string name;                    // "UI_Common", "FrontEnd"
    std::unique_ptr<ape::XmbDoc> xml;
    std::map<uint32_t, GuiTexture> textures;   // by asset name hash
};

// the string table GUI/Strings_<Language>.str (SSTR): key hash -> UTF-8
bool Strings_Load(const char* language);
const char* Strings_Get(uint32_t keyHash);

// the GUI's services from this engine (its file layer, strings, prompts): again after a host game had its own
// (hackpack_guest.h)
void InstallGuiHost();
// FUN_00336798: Strings_<lang>.str, GUI/GUI_Common.san, Scripts/UI/Common.xml (fonts)
void GuiSys_LoadCommon(const char* language);
// a scene by name: Scripts/UI/<name>.xml, its preloaded textures
GuiScene* GuiSys_LoadScene(const char* name);
GuiScene* GuiSys_Find(const char* name);
GuiTexture* GuiSys_FindTexture(const char* scene, const char* assetName);

} // namespace gui
