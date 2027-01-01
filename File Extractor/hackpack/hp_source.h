#pragma once
// Bentley's Hackpack install sources: the PSN .pkg (+ the user's .rap), or an RPCS3 game folder
// (dev_hdd0/game/NPUA80882, found automatically) with the .rap RPCS3 keeps in dev_hdd0/home/<user>/exdata.
// Opens EBOOT.BIN -> ELF, finds the data EDAT's klicensee in it, and decides trial vs full from the license.
#include <cstdlib>
#include <iostream>

#include "../../ape-common/param_sfo.h"
#include "../../ape-common/psarc.h"
#include "hp_npdrm.h"
#include "hp_rpcs3.h"

namespace hp {

inline bool startsWithPkgMagic(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    char m[4]{};
    f.read(m, 4);
    return f && std::memcmp(m, "\x7FPKG", 4) == 0;
}
inline Bytes readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open " + p.string());
    return Bytes((std::istreambuf_iterator<char>(f)), {});
}
// ---------------------------------------------------------------- the opened source
struct Source_ {
    std::string kind;  // "pkg" | "rpcs3"
    fs::path path;     // the .pkg or the game folder
    std::string contentId;
    SourcePtr eboot, edat, sfo;
    std::shared_ptr<Pkg> pkg;
    std::map<std::string, std::string> param;  // PARAM.SFO
    // license
    fs::path rapPath;
    std::optional<Block> rif;  // the full-game license key from the .rap
    bool full = false;
    std::string licenseNote;
    // decrypted
    Bytes elf;
    Block klic{};
    SourcePtr data;  // the decrypted Sly4HackPack.psarc (random access over the EDAT)
};

struct OpenOptions {
    fs::path rap;          // explicit .rap (else searched beside the .pkg / in RPCS3's exdata)
    fs::path licenseEdat;  // explicit K license EDAT (else from an unlock .pkg / RPCS3's exdata)
    bool requireFull = false;
    std::function<void(const std::string&)> log;
};

// the .rap -> RIF key, checked against the full-game license EDAT when one is found
inline void resolveLicense(Source_& s, const KeyFile& keys, const OpenOptions& o, const std::vector<fs::path>& rapDirs,
                           const std::vector<SourcePtr>& licenseEdats) {
    const fs::path rap = o.rap.empty() ? findFullRap(rapDirs) : o.rap;
    if (rap.empty()) {
        s.full = false;
        s.licenseNote = "No license (.rap) for the full game was found: this is the trial.";
        return;
    }
    const Bytes r = readFile(rap);
    if (r.size() != 16) throw std::runtime_error("The license file is not a .rap (16 bytes): " + rap.string());
    s.rapPath = rap;
    s.rif = rapToRif(keys, r.data());
    for (const auto& e : licenseEdats) {
        uint8_t h[0xB0];
        if (e->size() < 0x100) continue;
        e->read(0, h, sizeof h);
        const auto npd = Npd::parse(h);
        if (!npd || npd->contentId != kFullContent) continue;
        if (!edatKeyMatches(keys, h, s.rif->data()))
            throw std::runtime_error("The license (" + rap.filename().string() + ") does not match the full-game unlock: is it the right .rap?");
        s.full = true;
        s.licenseNote = "Full game: license " + rap.filename().string() + " verified against the unlock key.";
        return;
    }
    if (o.requireFull)
        throw std::runtime_error("The USA full-game unlock is missing. Install the unlock package in RPCS3 or include it with your game package and license.");
    const bool named = lower(rap.filename().string()).find(lower(kFullContent)) != std::string::npos;
    s.full = named;
    s.licenseNote = named ? "Full game: license " + rap.filename().string() + " (not verified: no unlock key file found)"
                          : "The .rap is not the full-game license (" + std::string(kFullContent) + ".rap): this is the trial.";
}

inline void decryptGame(Source_& s, const KeyFile& keys, const OpenOptions& o) {
    if (o.log) o.log("Decrypting EBOOT.BIN");
    SelfInfo si;
    s.elf = selfToElf(keys, s.eboot->readAll(), &si, s.rif ? &*s.rif : nullptr);
    if (si.npd && si.npd->contentId.find(kTitleId) == std::string::npos)
        throw std::runtime_error("This is not Bentley's Hackpack (" + si.npd->contentId + ")");
    uint8_t h[0x80];
    s.edat->read(0, h, sizeof h);
    const auto npd = Npd::parse(h);
    if (!npd) throw std::runtime_error("Sly4HackPack.psarc.edat is not an EDAT");
    if (o.log) o.log("Looking for the data key");
    std::optional<Block> k;
    if (npd->license == 3) k = findKlicInElf(keys, *npd, s.elf);
    else if (s.rif) k = s.rif;
    if (!k) throw std::runtime_error("The data key was not found (unknown version of the game?)");
    s.klic = *k;
    s.data = std::make_shared<Edat>(s.edat, keys, s.klic);

}

// path: a .pkg, a folder holding the .pkg (+ .rap, + the unlock .pkg), an RPCS3 game folder, a dev_hdd0 folder, an
// RPCS3 folder, or empty (find RPCS3's).
inline Source_ openSource(fs::path path, const KeyFile& keys, const OpenOptions& o = {}) {
    Source_ s;
    std::error_code ec;
    if (path.empty()) {
        auto g = findRpcs3GameFolder();
        if (!g) throw std::runtime_error(findEuropeanRpcs3Game() ? kEuropeanGame : kNoRpcs3Game);
        path = *g;
    }
    // a folder of packages
    std::vector<fs::path> pkgs;
    if (fs::is_directory(path, ec) && !fs::exists(path / "USRDIR", ec) && !fs::exists(path / "game", ec) && !fs::exists(path / "dev_hdd0", ec)) {
        for (const auto& f : listFiles(path))
            if (lower(f.extension().string()) == ".pkg" && startsWithPkgMagic(f)) pkgs.push_back(f);
    } else if (fs::is_regular_file(path, ec) && startsWithPkgMagic(path)) {
        pkgs.push_back(path);
        for (const auto& f : listFiles(path.parent_path()))
            if (f != path && lower(f.extension().string()) == ".pkg" && startsWithPkgMagic(f)) pkgs.push_back(f);
    }
    if (!pkgs.empty()) {
        std::vector<SourcePtr> licenseEdats;
        bool european = false;
        for (const auto& p : pkgs) {
            auto pkg = std::make_shared<Pkg>(std::make_shared<FileSource>(p), keys);
            if (pkg->contentId() == kGameContent && !s.pkg) {
                s.pkg = pkg, s.path = p;
            } else if (pkg->contentId().find(kEuropeanTitleId) != std::string::npos) {
                european = true;
            } else if (pkg->contentId() == kFullContent) {
                for (const auto& it : pkg->items())
                    if (!it.directory() && lower(it.name).size() > 5 && lower(it.name).rfind(".edat") == lower(it.name).size() - 5)
                        licenseEdats.push_back(pkg->open(it));
            }
        }
        if (!s.pkg && european) throw std::runtime_error(kEuropeanGame);
        if (!s.pkg) throw std::runtime_error("None of the packages is the USA version of Bentley's Hackpack (" + std::string(kGameContent) + ")");
        s.kind = "pkg";
        s.contentId = s.pkg->contentId();
        auto item = [&](const std::string& n) {
            const auto* i = s.pkg->find(n);
            if (!i) throw std::runtime_error("The package has no " + n);
            return s.pkg->open(*i);
        };
        s.eboot = item("USRDIR/EBOOT.BIN"), s.edat = item(kDataEdat), s.sfo = item("PARAM.SFO");
        if (!o.licenseEdat.empty()) licenseEdats.push_back(std::make_shared<FileSource>(o.licenseEdat));
        resolveLicense(s, keys, o, {s.path.parent_path()}, licenseEdats);
    } else {
        fs::path g = path;
        if (fs::exists(g / "dev_hdd0", ec)) g /= "dev_hdd0";
        if (fs::exists(g / "game", ec)) {
            if (!fs::exists(g / "game" / kTitleId, ec) && fs::exists(g / "game" / kEuropeanTitleId, ec)) throw std::runtime_error(kEuropeanGame);
            g = g / "game" / kTitleId;
        }
        if (!fs::is_regular_file(g / "USRDIR" / "EBOOT.BIN", ec))
            throw std::runtime_error("Not a Bentley's Hackpack game folder (no USRDIR/EBOOT.BIN): " + path.string());
        if (!fs::is_regular_file(g / kDataEdat, ec)) throw std::runtime_error("The game folder has no " + std::string(kDataEdat));
        s.kind = "rpcs3";
        s.path = g;
        s.eboot = std::make_shared<FileSource>(g / "USRDIR" / "EBOOT.BIN");
        s.edat = std::make_shared<FileSource>(g / kDataEdat);
        s.sfo = std::make_shared<FileSource>(g / "PARAM.SFO");
        if (parseSfo(s.sfo->readAll())["TITLE_ID"] == kEuropeanTitleId) throw std::runtime_error(kEuropeanGame);
        // RPCS3 keeps licenses in dev_hdd0/home/<user>/exdata (the .rap and the unlock's .edat)
        const auto rapDirs = rpcs3RapFolders(g);
        std::vector<SourcePtr> licenseEdats;
        for (const auto& dir : rapDirs)
            for (const auto& f : listFiles(dir))
                if (lower(f.extension().string()) == ".edat" && lower(f.filename().string()).find(lower(kFullContent)) != std::string::npos)
                    licenseEdats.push_back(std::make_shared<FileSource>(f));
        if (!o.licenseEdat.empty()) licenseEdats.push_back(std::make_shared<FileSource>(o.licenseEdat));
        resolveLicense(s, keys, o, rapDirs, licenseEdats);
    }
    if (o.requireFull && !s.full) throw std::runtime_error(missingFullRap());
    s.param = parseSfo(s.sfo->readAll());
    if (s.param.count("TITLE_ID") && s.param["TITLE_ID"] != kTitleId)
        throw std::runtime_error("This is not Bentley's Hackpack (title " + s.param["TITLE_ID"] + ")");
    if (s.contentId.empty() && s.param.count("CONTENT_ID")) s.contentId = s.param["CONTENT_ID"];
    decryptGame(s, keys, o);
    return s;
}

}  // namespace hp
