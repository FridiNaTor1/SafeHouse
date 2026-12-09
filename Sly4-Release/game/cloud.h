#pragma once
// ShadowNet Cross-Saves in Sly 4 (shadownet/, server/shadownet/API.md "Cross-Saves"), with the Hackpack's rules
// (ape-common/hackpack-engine/game/cloud.h): on the Load Game page, Triangle uploads the selected save (a cloud save it would
// replace is shown first and needs a yes), Select opens the cloud save and downloads it into the first free slot (all
// 30 slots used: over Save File #1, after a warning; a backup of the replaced save is kept). The PS3's own Cross-Save
// (PS Vita) row stays hidden. Every request runs on a worker; the page polls. Nothing here needs the network to play.
#include <string>

namespace cane::sly4::cloud {

// "" when Cross-Saves can be used, else why not (sign in, verify, official builds only)
std::string Unavailable();

enum class Op { None, Meta, Upload, Download };
struct Meta {
    bool exists = false;
    int revision = 0;
    std::string summary, date;
};
struct Result {
    Op op = Op::None;
    bool ok = false;
    bool conflict = false;   // the cloud save changed since the player saw it (meta: the new one)
    std::string message;
    Meta meta;
    int slot = -1;           // a download's slot
};
void FetchMeta();
void Upload(int slot, int replaceRevision);   // replaceRevision: the cloud revision the player agreed to replace (0: none)
void Download();                              // into DownloadSlot()
int DownloadSlot();                           // the first free slot (-1: all 30 used: Save File #1)
bool Busy();
bool Poll(Result& out);                       // true once when the request finished

}  // namespace cane::sly4::cloud
