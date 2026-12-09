#pragma once
// PS3 trophy packs (TROPDIR/<NPCOMMID>/TROPHY.TRP) -> the install's trophies/ folder, shared by the Hackpack and Sly 4
// installers (notes: docs/TROPHIES.md). Nothing of a pack (texts, icons) is ever committed: the user's own copy is
// read at install time.
//
// TRP: big-endian header {u32 magic 0xDCA24D00, u32 version 1..3, u64 file size, u32 entry count, u32 entry size
// (0x40), u32 dev flag, u8 sha1[20] (versions 2+: SHA-1 of the whole file with this field zeroed; version 1: zeros)},
// then entries {char name[32], u64 offset, u64 size, u32 flags, pad}. Files: TROPCONF.SFM (the set: per trophy the id,
// hidden, ttype B/S/G/P and pid = the platinum it counts towards), TROP.SFM (the default language's names and details)
// and TROP_<nn>.SFM per PS3 system language, ICON0.PNG, TROP<nnn>.PNG. On the PS3 discs and PSN packages these files
// are plain XML / PNG (checked: NPWR04194 is a version 2 pack, NPWR03581 a version 1 pack, both unencrypted). Later
// packs (PS Vita, some late PS3 titles) carry *.ESFM files encrypted per title: those are refused with a clear message.
//
// RPCS3 keeps an installed set unpacked in dev_hdd0/home/<user>/trophy/<NPCOMMID>/ (the same files): read as well.
//
// The install's trophies/ folder (version 1):
//   trophies/trophies.json  {"version": 1, "npcommid", "trophyset_version", "languages": [codes], "title": {code: text},
//                            "icon": "ICON0.PNG", "trophies": [{"id", "grade": "bronze|silver|gold|platinum",
//                            "hidden", "pid" (-1: none), "icon": "icons/TROPnnn.PNG", "name": {code: text},
//                            "detail": {code: text}}]}
//   trophies/ICON0.PNG, trophies/icons/TROPnnn.PNG  (the pack's PNGs as they are)
// Language codes: "default" (TROP.SFM) and ja en fr es de it nl pt ru ko zh-Hant zh-Hans fi sv da no pl pt-BR en-GB tr
// (TROP_00 .. TROP_19).
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../platform/install.h"

namespace cane::trophypack {

inline constexpr int kFormatVersion = 1;
using Bytes = std::vector<uint8_t>;

struct Pack {
    std::map<std::string, Bytes> files;   // upper-case names: TROPCONF.SFM, TROP.SFM, TROP_02.SFM, ICON0.PNG, TROP000.PNG ...
    std::string origin;                   // where it came from (for logs)
};

namespace detail {
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
inline std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
inline bool safeName(const std::string& n) {
    return !n.empty() && n.size() < 32 && n.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.") == std::string::npos && n[0] != '.';
}
}  // namespace detail

// A whole TROPHY.TRP in memory (they are 0.5 .. 3 MB).
inline Pack readTrp(const Bytes& d, const std::string& origin = {}) {
    using namespace detail;
    if (d.size() < 0x40 || be32(d.data()) != 0xDCA24D00u) throw std::runtime_error("Not a PS3 trophy pack (TROPHY.TRP): " + origin);
    const uint32_t version = be32(d.data() + 4);
    const uint64_t size = be64(d.data() + 8);
    const uint32_t count = be32(d.data() + 16), entrySize = be32(d.data() + 20);
    if (version < 1 || version > 3) throw std::runtime_error("Unknown trophy pack version " + std::to_string(version) + ": " + origin);
    if (size != d.size()) throw std::runtime_error("The trophy pack is truncated or damaged: " + origin);
    if (entrySize < 0x34 || count == 0 || count > 1024 || 0x40 + uint64_t(count) * entrySize > d.size())
        throw std::runtime_error("The trophy pack's directory is damaged: " + origin);
    // versions 2+: the SHA-1 of the file with its own field zeroed
    if (std::any_of(d.begin() + 0x1c, d.begin() + 0x30, [](uint8_t b) { return b != 0; })) {
        Bytes z = d;
        std::fill(z.begin() + 0x1c, z.begin() + 0x30, uint8_t(0));
        static const char* hex = "0123456789abcdef";
        std::string want;
        for (int i = 0x1c; i < 0x30; ++i) want += hex[d[size_t(i)] >> 4], want += hex[d[size_t(i)] & 15];
        if (sha1Hex(z.data(), z.size()) != want) throw std::runtime_error("The trophy pack does not match its checksum: " + origin);
    }
    Pack p;
    p.origin = origin;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = d.data() + 0x40 + size_t(i) * entrySize;
        std::string name(reinterpret_cast<const char*>(e), strnlen(reinterpret_cast<const char*>(e), 32));
        name = upper(name);
        const uint64_t off = be64(e + 32), len = be64(e + 40);
        if (off > d.size() || len > d.size() - off) throw std::runtime_error("The trophy pack's entry " + name + " is out of range: " + origin);
        if (name.size() > 5 && name.substr(name.size() - 5) == ".ESFM")
            throw std::runtime_error("This trophy pack is encrypted (" + name + ", a PS Vita-style pack): it is not supported. " + origin);
        if (!safeName(name)) continue;
        p.files[name] = Bytes(d.begin() + std::ptrdiff_t(off), d.begin() + std::ptrdiff_t(off + len));
    }
    if (!p.files.count("TROPCONF.SFM") || !p.files.count("TROP.SFM")) throw std::runtime_error("The trophy pack has no TROPCONF.SFM / TROP.SFM: " + origin);
    return p;
}
inline Pack readTrpFile(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open " + utf8(file));
    f.seekg(0, std::ios::end);
    const auto n = f.tellg();
    if (n <= 0 || n > std::streamoff(64 << 20)) throw std::runtime_error("Not a trophy pack: " + utf8(file));
    Bytes d(static_cast<size_t>(n));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(d.data()), n);
    return readTrp(d, utf8(file));
}
// RPCS3's installed copy: dev_hdd0/home/<user>/trophy/<NPCOMMID>/ (TROPCONF.SFM, TROP*.SFM, *.PNG; TROPUSR.DAT and
// TROPSYS.DAT, RPCS3's own progress, are not read)
inline Pack readFolder(const fs::path& dir) {
    Pack p;
    p.origin = utf8(dir);
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string name = detail::upper(utf8(e.path().filename()));
        const bool sfm = name.size() > 4 && name.substr(name.size() - 4) == ".SFM", png = name.size() > 4 && name.substr(name.size() - 4) == ".PNG";
        if ((!sfm && !png) || !detail::safeName(name) || e.file_size(ec) > (8u << 20)) continue;
        std::ifstream f(e.path(), std::ios::binary);
        p.files[name] = Bytes((std::istreambuf_iterator<char>(f)), {});
    }
    if (!p.files.count("TROPCONF.SFM") || !p.files.count("TROP.SFM")) throw std::runtime_error("No trophy set in " + utf8(dir));
    return p;
}

// ---------------------------------------------------------------- the SFM (a small, fixed XML dialect)
namespace detail {
inline void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | (c >> 6)), out += char(0x80 | (c & 63));
    else if (c < 0x10000) out += char(0xE0 | (c >> 12)), out += char(0x80 | ((c >> 6) & 63)), out += char(0x80 | (c & 63));
    else out += char(0xF0 | (c >> 18)), out += char(0x80 | ((c >> 12) & 63)), out += char(0x80 | ((c >> 6) & 63)), out += char(0x80 | (c & 63));
}
inline std::string unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) {
            out += s[i];
            continue;
        }
        const std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            const uint32_t c = uint32_t(ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtoul(ent.c_str() + 2, nullptr, 16)
                                                                                           : std::strtoul(ent.c_str() + 1, nullptr, 10));
            if (c && c < 0x110000) appendUtf8(out, c);
        } else {
            out += s.substr(i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}
inline std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    return s.substr(b);
}
inline std::string attr(const std::string& tag, const std::string& name) {
    const std::string key = " " + name + "=\"";
    const size_t at = tag.find(key);
    if (at == std::string::npos) return {};
    const size_t end = tag.find('"', at + key.size());
    return end == std::string::npos ? std::string() : unescape(tag.substr(at + key.size(), end - at - key.size()));
}
// the text of the first <name>...</name> in [from, to)
inline std::string element(const std::string& x, const std::string& name, size_t from = 0, size_t to = std::string::npos) {
    const size_t a = x.find("<" + name + ">", from);
    if (a == std::string::npos || a >= to) return {};
    const size_t b = x.find("</" + name + ">", a);
    if (b == std::string::npos || b > to) return {};
    return trim(unescape(x.substr(a + name.size() + 2, b - a - name.size() - 2)));
}
struct SfmTrophy {
    int id = -1;
    bool hidden = false;
    char ttype = 'B';
    int pid = -1;
    std::string name, detail;
};
struct Sfm {
    std::string npcommid, setVersion, title;
    std::vector<SfmTrophy> trophies;
};
inline Sfm parseSfm(const Bytes& b) {
    std::string x(b.begin(), b.end());
    if (x.size() >= 3 && uint8_t(x[0]) == 0xEF && uint8_t(x[1]) == 0xBB && uint8_t(x[2]) == 0xBF) x.erase(0, 3);
    Sfm s;
    s.npcommid = element(x, "npcommid");
    s.setVersion = element(x, "trophyset-version");
    s.title = element(x, "title-name");
    for (size_t at = x.find("<trophy "); at != std::string::npos; at = x.find("<trophy ", at + 1)) {
        const size_t close = x.find('>', at);
        if (close == std::string::npos) break;
        const std::string tag = x.substr(at, close - at + 1);
        SfmTrophy t;
        const std::string id = attr(tag, "id");
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos) continue;
        t.id = std::atoi(id.c_str());
        t.hidden = attr(tag, "hidden") == "yes";
        const std::string tt = attr(tag, "ttype");
        t.ttype = tt.empty() ? 'B' : char(std::toupper(static_cast<unsigned char>(tt[0])));
        const std::string pid = attr(tag, "pid");
        t.pid = pid.empty() ? -1 : std::atoi(pid.c_str());
        if (tag.size() >= 2 && tag[tag.size() - 2] != '/') {
            const size_t end = x.find("</trophy>", close);
            t.name = element(x, "name", close, end);
            t.detail = element(x, "detail", close, end);
        }
        s.trophies.push_back(std::move(t));
    }
    return s;
}
inline const char* languageCode(int n) {
    static const char* codes[] = {"ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko", "zh-Hant", "zh-Hans", "fi", "sv", "da", "no", "pl", "pt-BR", "en-GB", "tr"};
    return n >= 0 && n < int(std::size(codes)) ? codes[n] : nullptr;
}
inline const char* grade(char t) {
    switch (t) {
    case 'P': return "platinum";
    case 'G': return "gold";
    case 'S': return "silver";
    default: return "bronze";
    }
}
}  // namespace detail

// The pack -> <dir> (trophies.json + the PNGs). expectedNpcommid: the game's set (a pack of another title is refused).
// Returns the manifest's "trophies" summary.
inline json convert(const Pack& p, const fs::path& dir, const std::string& expectedNpcommid) {
    using namespace detail;
    const Sfm conf = parseSfm(p.files.at("TROPCONF.SFM"));
    if (!expectedNpcommid.empty() && conf.npcommid != expectedNpcommid)
        throw std::runtime_error("The trophy pack is " + conf.npcommid + ", not this game's " + expectedNpcommid + " (" + p.origin + ")");
    if (conf.trophies.empty() || conf.trophies.size() > 256) throw std::runtime_error("The trophy pack lists no trophies: " + p.origin);
    std::map<std::string, Sfm> texts;   // language code -> names / details
    texts["default"] = parseSfm(p.files.at("TROP.SFM"));
    for (const auto& [name, bytes] : p.files) {
        if (name.size() == 11 && name.rfind("TROP_", 0) == 0 && name.substr(7) == ".SFM") {
            const char* code = languageCode(std::atoi(name.substr(5, 2).c_str()));
            if (code) texts[code] = parseSfm(bytes);
        }
    }
    fs::create_directories(dir / "icons");
    auto writeFile = [&](const fs::path& f, const Bytes& b) {
        std::ofstream o(f, std::ios::binary | std::ios::trunc);
        o.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
        if (!o.flush()) throw std::runtime_error("Cannot write " + utf8(f));
    };
    json out = {{"version", kFormatVersion}, {"npcommid", conf.npcommid}, {"trophyset_version", conf.setVersion}};
    json languages = json::array(), title = json::object();
    for (const auto& [code, sfm] : texts) {
        languages.push_back(code);
        if (!sfm.title.empty()) title[code] = sfm.title;
    }
    out["languages"] = languages;
    out["title"] = title;
    if (auto it = p.files.find("ICON0.PNG"); it != p.files.end()) {
        writeFile(dir / "ICON0.PNG", it->second);
        out["icon"] = "ICON0.PNG";
    }
    json list = json::array();
    for (const auto& t : conf.trophies) {
        char icon[16];
        std::snprintf(icon, sizeof icon, "TROP%03d.PNG", t.id);
        json j = {{"id", t.id}, {"grade", grade(t.ttype)}, {"hidden", t.hidden}, {"pid", t.pid}};
        if (auto it = p.files.find(icon); it != p.files.end()) {
            writeFile(dir / "icons" / icon, it->second);
            j["icon"] = std::string("icons/") + icon;
        }
        json names = json::object(), details = json::object();
        for (const auto& [code, sfm] : texts)
            for (const auto& s : sfm.trophies)
                if (s.id == t.id) {
                    if (!s.name.empty()) names[code] = s.name;
                    if (!s.detail.empty()) details[code] = s.detail;
                }
        j["name"] = names;
        j["detail"] = details;
        list.push_back(j);
    }
    out["trophies"] = list;
    writeJson(dir / "trophies.json", out);
    return {{"version", kFormatVersion}, {"npcommid", conf.npcommid}, {"count", conf.trophies.size()}, {"languages", languages}};
}

// the manifest "files" entries of the trophies folder (paths relative to the install)
inline json fileEntries(const fs::path& install) {
    json files = json::array();
    std::vector<fs::path> list;
    std::error_code ec;
    for (auto& e : fs::recursive_directory_iterator(install / "trophies", ec))
        if (e.is_regular_file(ec)) list.push_back(e.path());
    std::sort(list.begin(), list.end());
    for (const auto& f : list) {
        std::string rel = utf8(fs::relative(f, install));
        std::replace(rel.begin(), rel.end(), '\\', '/');
        files.push_back({{"path", rel}, {"size", fs::file_size(f)}, {"sha256", hashFile(f)}});
    }
    return files;
}
// the manifest's files without the trophies folder's, plus `trophies` (sorted by path)
inline void setManifestFiles(json& manifest, const json& trophyFiles) {
    json files = json::array();
    if (manifest.contains("files") && manifest["files"].is_array())
        for (const auto& f : manifest["files"])
            if (f.value("path", std::string{}).rfind("trophies/", 0) != 0) files.push_back(f);
    for (const auto& f : trophyFiles) files.push_back(f);
    manifest["files"] = files;
}

// Into an install that is being written (the installer's staging folder, before its manifest): <install>/trophies.
// Returns the "trophies" summary and the files for the manifest.
inline std::pair<json, json> writeInto(const fs::path& install, const Pack& p, const std::string& expectedNpcommid) {
    std::error_code ec;
    fs::remove_all(install / "trophies", ec);
    json summary = convert(p, install / "trophies", expectedNpcommid);
    return {summary, fileEntries(install)};
}

// An existing install gets (or replaces) its trophies folder in place: written beside it, swapped in, then the manifest
// (last: an interrupted run leaves the install as it was, at worst with a stray trophies.new folder).
inline json addToInstall(const fs::path& install, const Pack& p, const std::string& expectedNpcommid) {
    json manifest = readJson(install / "installation.json");
    const fs::path staging = install / "trophies.new", old = install / "trophies.old";
    std::error_code ec;
    fs::remove_all(staging, ec);
    fs::remove_all(old, ec);
    json summary = convert(p, staging, expectedNpcommid);
    if (fs::exists(install / "trophies", ec)) fs::rename(install / "trophies", old);
    fs::rename(staging, install / "trophies");
    fs::remove_all(old, ec);
    setManifestFiles(manifest, fileEntries(install));
    manifest["trophies"] = summary;
    writeJson(install / "installation.json", manifest);
    return summary;
}
inline bool installHasTrophies(const fs::path& install) {
    try {
        const json m = readJson(install / "installation.json");
        std::error_code ec;
        return m.contains("trophies") && m["trophies"].is_object() && m["trophies"].value("version", 0) >= kFormatVersion &&
               fs::is_regular_file(install / "trophies" / "trophies.json", ec);
    } catch (...) {
        return false;
    }
}

// RPCS3's copies of a set: the game folder's TROPDIR (a PSN title: dev_hdd0/game/<TITLE>/TROPDIR/<NP>/TROPHY.TRP) and
// the installed set (dev_hdd0/home/<user>/trophy/<NP>/), for every dev_hdd0 the extractor knows (hp_rpcs3.h's list,
// passed in by the caller). Returns the first readable pack.
inline std::optional<Pack> findInRpcs3(const std::vector<fs::path>& devHdd0s, const std::string& titleId, const std::string& npcommid) {
    std::error_code ec;
    for (const auto& dev : devHdd0s) {
        if (!titleId.empty()) {
            const fs::path trp = dev / "game" / titleId / "TROPDIR" / npcommid / "TROPHY.TRP";
            if (fs::is_regular_file(trp, ec)) try {
                    return readTrpFile(trp);
                } catch (const std::exception&) {
                }
        }
        for (const auto& user : fs::directory_iterator(dev / "home", ec)) {
            const fs::path d = user.path() / "trophy" / npcommid;
            if (fs::is_regular_file(d / "TROPCONF.SFM", ec)) try {
                    return readFolder(d);
                } catch (const std::exception&) {
                }
        }
    }
    return std::nullopt;
}

}  // namespace cane::trophypack
