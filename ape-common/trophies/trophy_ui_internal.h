#pragma once
// (between trophies.cpp and trophy_ui.cpp)
#include <string>
#include <vector>

namespace ape::trophies::detail {

void QueuePopup(int id);
void PopupFrame(float dt);
void ClearPopups();
void ReleaseUi();   // every texture the popup and the list made
void SetFonts(const std::vector<std::string>& names);
std::string SetIconFile();   // the set's ICON0.PNG in the install ("" without one)

// the UI's texts in the game's language (trophy_text.cpp)
enum class Txt { Unlocked, Trophies, Hidden, Locked, Bronze, Silver, Gold, Platinum, Synced, Syncing, Pending, SignedOut, Local,
                 Failed, NoData, Back, Count };
const char* Text(Txt t, const std::string& language);

} // namespace ape::trophies::detail
