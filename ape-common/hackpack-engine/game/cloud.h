#pragma once
// ShadowNet in Bentley's Hackpack (shadownet/): the Load screen's Cross-Saves (game/frontend.cpp:
// Triangle uploads the selected save, Select opens the cloud save and downloads it into a free slot), the online stage
// boards hackpack.<Arcade>.<level> that replace the PSN boards (game/arcade.cpp). The original's PSN notice at the start
// is left out: the game says nothing about being offline by itself.
// Every request runs on a worker; the screens poll. Nothing here blocks play or needs the network.
#include <cstdint>
#include <string>
#include <vector>

namespace game::cloud {

// "" when Cross-Saves and handing in scores work, else the reason in the game's language (sign in)
std::string Unavailable();
bool Ready();

// ---- Cross-Saves (one request at a time)
enum class Op { None, Meta, Upload, Download };
struct Meta {
    bool exists = false;
    int revision = 0;
    std::string summary, date, version, platform;
};
struct Result {
    Op op = Op::None;
    bool ok = false;
    bool conflict = false;    // the upload's cloud save changed meanwhile (meta has the new one)
    std::string message;      // the outcome in the game's language
    Meta meta;
    int slot = -1;            // a download's slot
};
void FetchMeta();
void Upload(int slot, int replaceRevision);   // replaceRevision: the revision the player saw (0: none)
void Download();                              // into the first free slot (all 30 used: slot 0, after the warning)
int DownloadSlot();                           // where a download goes now (-1: all 30 slots used)
bool Busy();
Op Running();
void Cancel();                                // the running request's answer is dropped
bool Poll(Result& out);                       // true once when the running request finished

// ---- the online stage boards
void HandInWaitingScores();   // (at the start) what had no answer the last time, on a worker; nothing waits: no request
void SubmitScore(const std::string& arcade, const std::string& level, uint32_t score);   // fire and forget
struct Row {
    int rank = 0;
    std::string name;
    uint32_t score = 0;
    bool me = false;
};
enum class View { Global, Friends, Around };   // the best, the player and their friends, the ranks around the player
void FetchBoard(const std::string& arcade, const std::string& level, View view);
// up to 100 rows of the fetched board; loading: still waiting; message: why it is empty (no connection, signed out)
const std::vector<Row>& BoardRows(bool* loading, std::string* message);

} // namespace game::cloud
