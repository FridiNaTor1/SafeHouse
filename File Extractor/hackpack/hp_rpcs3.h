#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace hp {

namespace fs = std::filesystem;

inline constexpr const char* kTitleId = "NPUA80882";
inline constexpr const char* kGameContent = "UP9000-NPUA80882_00-UBENTLEYSH000001";
inline constexpr const char* kFullContent = "UP9000-NPUA80882_00-KBENTLEYSH000001";  // the full-game license
inline constexpr const char* kDataEdat = "USRDIR/Sly4HackPack.psarc.edat";

inline std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

// the European release: known by its title id only, so the install can say what it found (not supported: its files,
// content ids and license names have not been checked)
inline constexpr const char* kEuropeanTitleId = "NPEA00427";
inline constexpr auto kEuropeanGame = "This is the European version of Bentley's Hackpack (NPEA00427). "
                                      "Only the USA version (NPUA80882) is supported.";

// ---------------------------------------------------------------- RPCS3 folders
inline std::vector<fs::path> rpcs3Dev0Candidates() {
    std::vector<fs::path> out;
    auto env = [](const char* k) -> fs::path {
        const char* v = std::getenv(k);
        return v && *v ? fs::path(v) : fs::path();
    };
    if (auto p = env("RPCS3_DEV_HDD0"); !p.empty()) out.push_back(p);
#if defined(_WIN32)
    for (auto base : {env("APPDATA"), env("LOCALAPPDATA"), env("USERPROFILE")})
        if (!base.empty()) out.push_back(base / "rpcs3" / "dev_hdd0");
    if (auto u = env("USERPROFILE"); !u.empty()) out.push_back(u / "Emulation" / "storage" / "rpcs3" / "dev_hdd0");
    for (const char* d : {"C:/rpcs3", "C:/Program Files/RPCS3", "C:/Emulators/rpcs3"}) out.push_back(fs::path(d) / "dev_hdd0");
#elif defined(__APPLE__)
    if (auto h = env("HOME"); !h.empty()) out.push_back(h / "Library" / "Application Support" / "rpcs3" / "dev_hdd0");
#else
    const fs::path home = env("HOME");
    fs::path config = env("XDG_CONFIG_HOME");
    if (config.empty() && !home.empty()) config = home / ".config";
    if (!config.empty()) out.push_back(config / "rpcs3" / "dev_hdd0");
    if (!home.empty()) {
        out.push_back(home / "Emulation" / "storage" / "rpcs3" / "dev_hdd0");  // EmuDeck
        out.push_back(home / ".var" / "app" / "net.rpcs3.RPCS3" / "config" / "rpcs3" / "dev_hdd0");  // Flatpak
        // EmuDeck on an SD card
        std::error_code ec;
        for (const char* media : {"/run/media"})
            for (auto& d : fs::directory_iterator(media, ec))
                for (auto& sub : {d.path(), d.path() / "deck"}) out.push_back(sub / "Emulation" / "storage" / "rpcs3" / "dev_hdd0");
    }
#endif
    return out;
}
// the game folder (…/dev_hdd0/game/NPUA80882) of the first RPCS3 install that has the Hackpack
inline std::optional<fs::path> findRpcs3GameFolder() {
    std::error_code ec;
    for (const auto& d : rpcs3Dev0Candidates()) {
        const fs::path g = d / "game" / kTitleId;
        if (fs::is_regular_file(g / "USRDIR" / "EBOOT.BIN", ec) && fs::is_regular_file(g / kDataEdat, ec)) return g;
    }
    return std::nullopt;
}

// the European release in an RPCS3 install (for the message only)
inline bool findEuropeanRpcs3Game() {
    std::error_code ec;
    for (const auto& d : rpcs3Dev0Candidates())
        if (fs::is_regular_file(d / "game" / kEuropeanTitleId / "USRDIR" / "EBOOT.BIN", ec)) return true;
    return false;
}

inline std::vector<fs::path> listFiles(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file(ec)) out.push_back(e.path());
    std::sort(out.begin(), out.end());
    return out;
}

inline std::vector<fs::path> rpcs3RapFolders(const fs::path& game) {
    std::vector<fs::path> folders;
    std::error_code ec;
    const fs::path hdd = game.parent_path().parent_path();
    for (const auto& user : fs::directory_iterator(hdd / "home", ec)) {
        fs::path exdata = user.path() / "exdata";
        if (fs::is_directory(exdata, ec)) folders.push_back(std::move(exdata));
    }
    folders.push_back(game);
    folders.push_back(game.parent_path());
    return folders;
}

inline fs::path findFullRap(const std::vector<fs::path>& folders) {
    const std::string filename = lower(std::string(kFullContent) + ".rap");
    fs::path result;
    for (const auto& folder : folders)
        for (const auto& file : listFiles(folder))
            if (lower(file.filename().string()) == filename) result = file;
    return result;
}

inline std::string missingFullRap() {
    return "The USA full-game license (" + std::string(kFullContent) +
           ".rap) is required. Add your license in RPCS3 or provide it with the packages.";
}

inline constexpr auto kNoRpcs3Game = "No USA Bentley's Hackpack (NPUA80882) installation was found in RPCS3. "
                                     "Choose the folder or ZIP with the game .pkg, unlock .pkg and full-game .rap.";

}  // namespace hp
