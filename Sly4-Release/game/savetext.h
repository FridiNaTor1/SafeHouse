#pragma once
// The port's own texts around the saves (the Load Game page, Cross-Saves), English like the installed US copy; the
// game's own strings are used where it has them (game/frontend.cpp: STR_LOAD_GAME, STR_SAVE_DETAILS, STR_YES ...).
// The wording follows the Hackpack's (ape-common/hackpack-engine/game/qol.cpp).
namespace cane::sly4::text {

inline constexpr const char* kDeleteSave = "Delete";
inline constexpr const char* kDeleteConfirm = "Delete this save file?";
inline constexpr const char* kUnreadable = "This save file cannot be used because the data is corrupted.";
inline constexpr const char* kSaveFailed = "Could not update the save files.";
inline constexpr const char* kSlotsFull = "All 30 save slots are in use: a new game replaces %s, the oldest save. Continue?";
inline constexpr const char* kPlayTime = "Play time";
inline constexpr const char* kUploadToCloud = "Upload to cloud";
inline constexpr const char* kCrossSaves = "Cross-Saves";
inline constexpr const char* kCloudWait = "Contacting ShadowNet...";
inline constexpr const char* kCloudUploadAsk = "Upload %s to the cloud?";
inline constexpr const char* kCloudReplace = "This replaces your cloud save:";
inline constexpr const char* kCloudNoSave = "There is no cloud save yet.";
inline constexpr const char* kCloudDownloadAsk = "Download it into %s?";
inline constexpr const char* kCloudSlotsFull = "All 30 save slots are in use: this overwrites %s unless you delete another save first.";
inline constexpr const char* kCloudUploaded = "Uploaded to the cloud.";
inline constexpr const char* kCloudDownloaded = "Downloaded into %s.";
inline constexpr const char* kCloudNetwork = "Cannot reach ShadowNet.";
inline constexpr const char* kCloudFailed = "ShadowNet refused the request.";
inline constexpr const char* kCloudSignIn = "Sign in to ShadowNet through the SafeHouse launcher.";
inline constexpr const char* kCloudVerify = "Verify your email address in the SafeHouse launcher first.";
inline constexpr const char* kCloudOfficial = "ShadowNet is only available in official SafeHouse builds.";

}  // namespace cane::sly4::text
