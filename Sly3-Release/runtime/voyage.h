#pragma once
#include <string_view>

struct SW;

namespace slyforge::voyage {
// Enabled only by a v4 atlas on a dedicated sea trial with its own profile.
inline bool practice=false;
bool begin(std::string_view owner);
bool exploring();
void visit(int chapter);
void cancelVisit();
void clear();
bool active();
bool crewAvailable(int oid);
int episodeFor(std::string_view code);
int nextEpisode();
bool open(int episode);
bool save();
void leavingHub();
void restoreAtSea();
void enteredHub();
bool nativeStart(int episode);
bool changeEpisode(SW* world, int chapter, int hub, bool& nativeEntry);
}
