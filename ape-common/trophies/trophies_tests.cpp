// ctest trophies: the trophy store (ape-common/trophies: unlock once, the platinum rule, the language fallback, the
// local file) and the installer's trophy pack converter (File Extractor/trophy_pack.h) on synthetic packs (no game
// data: the TRP is built here, with its checksum, a French text file, an entity, a hidden trophy and an icon).
#include <cstdio>
#include <fstream>

#include "../../File Extractor/trophy_pack.h"
#include "trophies.h"

namespace tp = cane::trophypack;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(x)                                                              \
    do {                                                                      \
        if (!(x)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

namespace {
void be32(tp::Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
}
void be64(tp::Bytes& b, size_t at, uint64_t v) {
    be32(b, at, uint32_t(v >> 32));
    be32(b, at + 4, uint32_t(v));
}
// a TRP of the given files (version 2: with the SHA-1)
tp::Bytes makeTrp(const std::vector<std::pair<std::string, std::string>>& files, int version = 2) {
    const size_t header = 0x40 + files.size() * 0x40;
    tp::Bytes b(header, 0);
    for (const auto& f : files) b.insert(b.end(), f.second.begin(), f.second.end()), b.resize((b.size() + 15) / 16 * 16, 0);
    be32(b, 0, 0xDCA24D00u);
    be32(b, 4, uint32_t(version));
    be64(b, 8, b.size());
    be32(b, 16, uint32_t(files.size()));
    be32(b, 20, 0x40);
    size_t off = header;
    for (size_t i = 0; i < files.size(); ++i) {
        const size_t e = 0x40 + i * 0x40;
        std::memcpy(&b[e], files[i].first.data(), files[i].first.size());
        be64(b, e + 32, off);
        be64(b, e + 40, files[i].second.size());
        be32(b, e + 48, files[i].first.find(".SFM") != std::string::npos ? 1 : 0);
        off += (files[i].second.size() + 15) / 16 * 16;
    }
    if (version >= 2) {
        const std::string h = cane::sha1Hex(b.data(), b.size());
        for (int i = 0; i < 20; ++i) b[0x1c + size_t(i)] = uint8_t(std::stoi(h.substr(size_t(i) * 2, 2), nullptr, 16));
    }
    return b;
}
const char* kConf = R"(<!--Sce-Np-Trophy-Signature: 00-->
<trophyconf version="1.1" policy="large">
 <npcommid>NPWR03581_00</npcommid>
 <trophyset-version>01.00</trophyset-version>
 <trophy id="000" hidden="no" ttype="P" pid="-1"/>
 <trophy id="001" hidden="no" ttype="B" pid="000"/>
 <trophy id="002" hidden="yes" ttype="G" pid="000"/>
</trophyconf>)";
const char* kEn = R"(<trophyconf version="1.1" policy="large">
 <npcommid>NPWR03581_00</npcommid>
 <title-name>Test Set</title-name>
 <trophy id="000" hidden="no" ttype="P" pid="-1"><name>All of them</name><detail>Get every trophy.</detail></trophy>
 <trophy id="001" hidden="no" ttype="B" pid="000"><name>Salt &amp; Pepper</name><detail>  Do the first thing. </detail></trophy>
 <trophy id="002" hidden="yes" ttype="G" pid="000"><name>Secret</name><detail>A secret.</detail></trophy>
</trophyconf>)";
const char* kFr = R"(<trophyconf version="1.1"><npcommid>NPWR03581_00</npcommid><title-name>Ensemble</title-name>
 <trophy id="001" hidden="no" ttype="B" pid="000"><name>Sel &#38; poivre &#x2014;</name><detail>Faire la premi&#232;re chose.</detail></trophy>
</trophyconf>)";
// (an icon's bytes: the converter copies them as they are)
const std::string kPng = "\x89PNG test icon";
}  // namespace

int main(int argc, char** argv) {
    const fs::path scratch = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "trophy-tests";
    std::error_code ec;
    fs::remove_all(scratch, ec);
    fs::create_directories(scratch, ec);

    // ---- the store
    CHECK(ape::trophies::SelfTest(scratch / "store"));

    // ---- the pack: read, checksum, convert
    const std::vector<std::pair<std::string, std::string>> files = {
        {"TROPCONF.SFM", kConf}, {"TROP.SFM", kEn}, {"TROP_02.SFM", kFr}, {"ICON0.PNG", kPng}, {"TROP001.PNG", kPng}, {"TROPUSR.DAT", "x"}};
    const tp::Bytes trp = makeTrp(files);
    tp::Pack pack = tp::readTrp(trp, "test");
    CHECK(pack.files.size() == 6 && pack.files.count("TROP_02.SFM"));
    {
        tp::Bytes bad = trp;
        bad[0x200] ^= 1;
        bool threw = false;
        try {
            tp::readTrp(bad, "bad");
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);   // (the checksum)
        threw = false;
        try {
            tp::readTrp(makeTrp({{"TROPCONF.ESFM", "x"}, {"TROP.SFM", kEn}}, 3), "esfm");
        } catch (const std::exception& e) {
            threw = std::string(e.what()).find("encrypted") != std::string::npos;
        }
        CHECK(threw);   // (a PS Vita-style encrypted pack: refused with a reason)
        CHECK(tp::readTrp(makeTrp(files, 1), "v1").files.size() == 6);   // (version 1: no checksum)
    }
    const fs::path install = scratch / "install";
    fs::create_directories(install / "data", ec);
    std::ofstream(install / "data" / "index.hpi") << "index";
    cane::writeJson(install / "installation.json", {{"schema", 1}, {"game", "sly4"}, {"files", {{{"path", "data/index.hpi"}, {"size", 5}, {"sha256", "x"}}}}});
    CHECK(!tp::installHasTrophies(install));
    bool wrongSet = false;
    try {
        tp::addToInstall(install, pack, "NPWR04194_00");
    } catch (const std::exception&) {
        wrongSet = true;
    }
    CHECK(wrongSet && !fs::exists(install / "trophies"));
    const auto summary = tp::addToInstall(install, pack, "NPWR03581_00");
    CHECK(summary.value("count", 0) == 3 && tp::installHasTrophies(install));
    const auto manifest = cane::readJson(install / "installation.json");
    std::vector<std::string> paths;
    for (const auto& f : manifest["files"]) paths.push_back(f["path"]);
    CHECK((paths == std::vector<std::string>{"data/index.hpi", "trophies/ICON0.PNG", "trophies/icons/TROP001.PNG", "trophies/trophies.json"}));
    const auto j = cane::readJson(install / "trophies" / "trophies.json");
    CHECK(j["npcommid"] == "NPWR03581_00" && j["trophies"].size() == 3);
    CHECK(j["trophies"][0]["grade"] == "platinum" && j["trophies"][2]["grade"] == "gold" && j["trophies"][2]["hidden"] == true);
    CHECK(j["trophies"][1]["pid"] == 0 && j["trophies"][0]["pid"] == -1);
    CHECK(j["trophies"][1]["name"]["default"] == "Salt & Pepper" && j["trophies"][1]["detail"]["default"] == "Do the first thing.");
    CHECK(j["trophies"][1]["name"]["fr"] == "Sel & poivre \xe2\x80\x94" && j["trophies"][1]["detail"]["fr"] == "Faire la premi\xc3\xa8re chose.");
    CHECK(j["title"]["fr"] == "Ensemble" && j["trophies"][1]["icon"] == "icons/TROP001.PNG" && !j["trophies"][0].contains("icon"));
    // again (a repair): the same files, no duplicates in the manifest
    tp::addToInstall(install, pack, "NPWR03581_00");
    CHECK(cane::readJson(install / "installation.json")["files"].size() == 4);
    // RPCS3's unpacked copy reads the same
    const fs::path rp = scratch / "dev_hdd0" / "home" / "00000001" / "trophy" / "NPWR03581_00";
    fs::create_directories(rp, ec);
    for (const auto& [n, d] : files) std::ofstream(rp / n, std::ios::binary) << d;
    const auto found = tp::findInRpcs3({scratch / "nowhere", scratch / "dev_hdd0"}, "", "NPWR03581_00");
    CHECK(found && found->files.count("TROP_02.SFM") && !found->files.count("TROPUSR.DAT"));

    // ---- the runtime on that install: the names in the game's language
    std::string lang = "fr";
    ape::trophies::Config c;
    c.game = "sly4";
    c.dataDir = install;
    c.userDir = scratch / "user";
    c.language = [&] { return lang; };
    c.sync = false;
    ape::trophies::Init(c);
    CHECK(ape::trophies::HaveData() && ape::trophies::Count() == 3 && ape::trophies::Title() == "Ensemble");
    CHECK(ape::trophies::Name(*ape::trophies::Find(1)) == "Sel & poivre \xe2\x80\x94" && ape::trophies::Name(*ape::trophies::Find(2)) == "Secret");
    lang = "en-GB";
    CHECK(ape::trophies::Name(*ape::trophies::Find(1)) == "Salt & Pepper");
    CHECK(ape::trophies::Unlock(1) && !ape::trophies::Unlocked(0) && ape::trophies::Unlock(2) && ape::trophies::Unlocked(0));
    ape::trophies::Shutdown();

    fs::remove_all(scratch, ec);
    std::printf("trophies: %s\n", failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}
