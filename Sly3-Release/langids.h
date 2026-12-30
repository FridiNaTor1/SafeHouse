#pragma once

// The ids in the languages folder (langstore.h) are USA text, line and movie ids; its parts say so with "ids": "USA"
// (language.json, Text.json). Folders filled from a European disc before the whole mapping (textids.h) existed have
// that disc's own numbers for nearly everything. They are renumbered in place, once: the audio files are renamed, never
// copied or deleted. An installation whose lines were moved into such a folder still names the old files in its
// manifest: its paths are translated as they are read.

#include <nlohmann/json_fwd.hpp>

#include <filesystem>
#include <string>

constexpr const char* SZ_LANGUAGE_IDS = "USA";   // the "ids" value

// A number in such a folder -> the European disc's id it stands for.
int IdEuropeOfOldFolder(int id);

// Renumbers the old folders of a languages folder (before the disc is opened). Interrupted, it goes on the next time.
void UpgradeLanguageFolders(const std::filesystem::path& root);

// "@languages/French/Dialog/Venice/2057.flac" of an old European manifest -> the file's present path.
std::string RelOfOldManifest(const std::string& rel, const std::filesystem::path& root);
// ... for every path of a European manifest that has no "languages_ids" (the import writes it with the new paths).
void TranslateOldManifest(nlohmann::json& manifest, const std::filesystem::path& root);
