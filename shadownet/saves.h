#pragma once
// Cross-Saves on the local side (shadownet.h): where each game keeps its save slots, the
// rule for a download (into a free slot, never over a save; with all 30 slots used: over Save 1 after a warning),
// and the summary side files the games write so the launcher can describe a slot without the game's code.
//
//   sly1      <user-dir>/Saves/slot<N>.sav               N = 1..30 (its slot menus' 5 pages of 6)
//   sly2/sly3 <user-dir>/Saves/save<N>                   N = 1..30 (their 10 pages of 3)
//   hackpack  <user-dir>/Saves/SAVE_<nn>/save.dat        nn = 00..29 (shown as Save File #nn+1)
//   sly4      <user-dir>/Saves/SAVE_<nn>/save.dat        nn = 00..29 (Sly4-Release/game/save.h; Save File #nn+1)
// One cloud save = one slot file's bytes. Side file: <slot file>.shadownet.json {"summary", "progress", "saved_at"}.
// A downloaded save replaces nothing without a backup: an existing file (the 30-slots case) is kept as
// <slot file>.shadownet-backup first.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

namespace shadownet::saves {
namespace fs = std::filesystem;
using json = nlohmann::json;

inline constexpr int kMaxSlots = 30;
// (every game has 30 now: Sly 1's slot menus in pages of six, Sly1-Release save.h SAVE_SLOT_COUNT)
inline int slotCount(const std::string&) { return kMaxSlots; }

inline bool supported(const std::string& game) { return game == "sly1" || game == "sly2" || game == "sly3" || game == "hackpack" || game == "sly4"; }

// index: 0-based
inline fs::path slotFile(const std::string& game, const fs::path& userDir, int index) {
    if (game == "sly1") return userDir / "Saves" / ("slot" + std::to_string(index + 1) + ".sav");
    if (game == "sly2" || game == "sly3") return userDir / "Saves" / ("save" + std::to_string(index + 1));
    if (game == "hackpack" || game == "sly4") {
        char n[16];
        std::snprintf(n, sizeof n, "SAVE_%02d", index);
        return userDir / "Saves" / n / "save.dat";
    }
    return {};
}
inline fs::path sideFile(const fs::path& slot) { return fs::path(slot.string() + ".shadownet.json"); }

struct Slot {
    int index = 0;
    fs::path file;
    int64_t modified = 0;   // UNIX seconds
    uintmax_t size = 0;
    std::string summary;    // from the side file ("" when the game has not written one)
    json progress = json::object();
};

inline int64_t unixTime(fs::file_time_type t) {
    using namespace std::chrono;
    const auto sys = time_point_cast<system_clock::duration>(t - fs::file_time_type::clock::now() + system_clock::now());
    return duration_cast<seconds>(sys.time_since_epoch()).count();
}

inline std::vector<Slot> list(const std::string& game, const fs::path& userDir) {
    std::vector<Slot> out;
    if (!supported(game) || userDir.empty()) return out;
    for (int i = 0; i < slotCount(game); ++i) {
        const fs::path f = slotFile(game, userDir, i);
        std::error_code ec;
        if (!fs::is_regular_file(f, ec)) continue;
        Slot s;
        s.index = i;
        s.file = f;
        s.size = fs::file_size(f, ec);
        s.modified = unixTime(fs::last_write_time(f, ec));
        std::ifstream side(sideFile(f), std::ios::binary);
        if (side) {
            const json j = json::parse(side, nullptr, false);
            if (j.is_object()) {
                if (j.contains("progress") && j["progress"].is_object()) s.progress = j["progress"];
                // (a summary without progress is not the game's: the launcher made it for the upload from the save's
                // name and time, which the list shows by itself)
                if (!s.progress.empty()) s.summary = j.value("summary", "");
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

// The first free slot (-1: all 30 are used: the download then goes over Save 1, after the warning).
inline int freeSlot(const std::string& game, const fs::path& userDir) {
    for (int i = 0; i < slotCount(game); ++i) {
        std::error_code ec;
        const fs::path f = slotFile(game, userDir, i);
        // (Hackpack / Sly 4: a slot folder without its file is taken too: the game made it)
        const fs::path probe = game == "hackpack" || game == "sly4" ? f.parent_path() : f;
        if (!fs::exists(probe, ec)) return i;
    }
    return -1;
}

inline bool readFile(const fs::path& f, std::string& out) {
    std::ifstream in(f, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return true;
}

// The side file the games write next to a slot after saving (best effort).
inline void writeSide(const fs::path& slot, const std::string& summary, const json& progress, int64_t savedAt) {
    std::ofstream f(sideFile(slot), std::ios::binary | std::ios::trunc);
    f << json({{"summary", summary}, {"progress", progress.is_object() ? progress : json::object()}, {"saved_at", savedAt}}).dump();
}

// Writes a downloaded save into slot `index` (atomically; an existing file kept as .shadownet-backup first), with
// its cloud summary as the side file. error: a short English reason.
inline bool writeSlot(const std::string& game, const fs::path& userDir, int index, const std::string& data, const std::string& summary,
                      const json& progress, int64_t savedAt, std::string& error) {
    const fs::path f = slotFile(game, userDir, index);
    if (f.empty()) {
        error = "This game has no local saves yet";
        return false;
    }
    std::error_code ec;
    fs::create_directories(f.parent_path(), ec);
    if (fs::exists(f, ec)) {
        fs::copy_file(f, fs::path(f.string() + ".shadownet-backup"), fs::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "Cannot keep a backup of the save it replaces";
            return false;
        }
    }
    const fs::path tmp = fs::path(f.string() + ".shadownet-tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!out.flush()) {
            error = "Cannot write the save (is the disk full?)";
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, f, ec);
    if (ec) {
        error = "Cannot write the save";
        fs::remove(tmp, ec);
        return false;
    }
    // (Sly 2's mod side file belongs to the save it replaced)
    fs::remove(fs::path(f.string() + ".mods.json"), ec);
    writeSide(f, summary, progress, savedAt);
    return true;
}

// "Save 3" / Hackpack and Sly 4 "Save File #3"
inline std::string slotName(const std::string& game, int index) {
    return (game == "hackpack" || game == "sly4" ? "Save File #" : "Save ") + std::to_string(index + 1);
}

} // namespace shadownet::saves
