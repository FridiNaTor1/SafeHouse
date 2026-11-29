// Developer tools of Bentley-Release (no game state): --dump-level-xmbs LEVEL DIR writes the XMB resources of a
// level's packs (the Entities / Director / LevelParams / Gameplay documents the cooked pack carries) as XML-like text,
// with names from the extractor's name list. Used to read the minigames' data (notes/SYSTEMCRACKER.md).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "../ape/leveldef.h"
#include "../ape/xmb.h"
#include "director.h"
#if BENTLEY_AGL
#include "hackpack/hp_scene.h"
#include "hackpack/hp_xmb.h"
namespace agl { std::vector<uint8_t> CookedBytes(const ape::CookedTree& tree); }
#endif

namespace game {

namespace {
std::string nameOf(uint32_t h) {
#if BENTLEY_AGL
    return hp::XmbNames::builtIn().name(h);
#else
    char b[16];
    std::snprintf(b, sizeof b, "h_%08x", h);
    return b;
#endif
}

void dumpNode(const ape::XmbNode& n, std::string& out, int depth) {
    out.append(size_t(depth) * 2, ' ');
    out += '<' + nameOf(n.NameHash());
    for (uint32_t i = 0; i < n.AttrCount(); ++i) {
        uint32_t h = 0;
        ape::XmbType t{};
        const uint8_t* v = nullptr;
        if (!n.Attr(i, &h, &t, &v)) continue;
        char b[160];
        switch (t) {
        case ape::XmbType::String: {
            const char* s = n.GetString(h);
            std::snprintf(b, sizeof b, "%s", s ? s : "");
            break;
        }
        case ape::XmbType::Int: {
            int32_t x = 0;
            n.GetInt(h, &x, 0);
            std::snprintf(b, sizeof b, "%d", x);
            break;
        }
        case ape::XmbType::Float: {
            float x = 0;
            n.GetFloat(h, &x, 0);
            std::snprintf(b, sizeof b, "%.9g", x);
            break;
        }
        case ape::XmbType::Vec2: {
            float x[2] = {}, d[2] = {};
            n.GetVec2(h, x, d);
            std::snprintf(b, sizeof b, "(%.9g, %.9g)", x[0], x[1]);
            break;
        }
        case ape::XmbType::Vec3: {
            float x[3] = {}, d[3] = {};
            n.GetVec3(h, x, d);
            std::snprintf(b, sizeof b, "(%.9g, %.9g, %.9g)", x[0], x[1], x[2]);
            break;
        }
        case ape::XmbType::Colour: {
            uint8_t c[4] = {}, d[4] = {};
            n.GetColour(h, c, d);
            std::snprintf(b, sizeof b, "#%02x%02x%02x%02x", c[0], c[1], c[2], c[3]);
            break;
        }
        }
        out += ' ' + nameOf(h) + "=\"" + b + '"';
    }
    const char* text = n.Text();
    if (!n.ChildCount() && !(text && *text)) {
        out += "/>\n";
        return;
    }
    out += '>';
    if (text && *text) out += text;
    if (n.ChildCount()) {
        out += '\n';
        for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) dumpNode(c, out, depth + 1);
        out.append(size_t(depth) * 2, ' ');
    }
    out += "</" + nameOf(n.NameHash()) + ">\n";
}
} // namespace

int Dev_DumpLevelXmbs(const std::string& level, const std::string& outDir) {
    // a loose XMB of the archive instead of a level (a path: "Scripts/UI/Common.xmb")
    if (level.find('/') != std::string::npos) {
        ape::XmbDoc doc(level);
        if (!doc.Load()) return std::fprintf(stderr, "no file %s\n", level.c_str()), 2;
        std::string out = "<!-- " + level + " -->\n";
        for (uint32_t r = 0; r < doc.RootCount(); ++r) dumpNode(doc.Root(r), out, 0);
        std::filesystem::create_directories(outDir);
        std::ofstream(std::filesystem::path(outDir) / (std::filesystem::path(level).filename().string() + ".txt")) << out;
        return 0;
    }
    ape::ApeLevelDef_LoadLevelList("Scripts/Sly4HackPackLevels.xml");
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(level));
    if (!def) return std::fprintf(stderr, "no level %s\n", level.c_str()), 2;
    ape::ApeLevelDef_LoadLevelXml(*def);
    ape::ApeLevel lv;
    if (!ape::ApeLevel_Load(*def, lv)) return std::fprintf(stderr, "level %s did not load\n", level.c_str()), 2;
    const std::vector<LevelXmb> xmbs = Level_LoadXmbs(lv);
    int n = 0;
    for (const LevelXmb& x : xmbs) {
        std::string rel = x.path;
        for (char& c : rel)
            if (c == '\\') c = '/';
        std::filesystem::path p = std::filesystem::path(outDir) / (std::string(x.kind, 4) + "_" + std::to_string(n++) + "_" +
                                                                   std::filesystem::path(rel).filename().string() + ".txt");
        std::string out = "<!-- " + x.path + " -->\n";
        for (uint32_t r = 0; r < x.doc->RootCount(); ++r) dumpNode(x.doc->Root(r), out, 0);
        std::filesystem::create_directories(p.parent_path());
        std::ofstream(p) << out;
    }
    // the stage's Goals (a loose XMB of the level's folder: Scripts/Levels/<Mechanic>/<Level>/Goals.xml)
    for (const char* mech : {"SystemCracker", "SparkRunner", "AlterEgo"}) {
        ape::XmbDoc goals("Scripts/Levels/" + std::string(mech) + "/" + level + "/Goals.xml");
        if (!goals.Load()) continue;
        std::string out = "<!-- Goals.xml -->\n";
        for (uint32_t r = 0; r < goals.RootCount(); ++r) dumpNode(goals.Root(r), out, 0);
        std::ofstream(std::filesystem::path(outDir) / "GOAL_Goals.xmb.txt") << out;
        ++n;
    }
    std::printf("%d documents\n", n);
    return 0;
}

// --dump-level-scene LEVEL FILE: the level pack's scene records (instances of every kind: GINS, EINS, PNTC, SPIS ...)
// with their world positions and header fields
int Dev_DumpLevelScene(const std::string& level, const std::string& file) {
#if BENTLEY_AGL
    ape::ApeLevelDef_LoadLevelList("Scripts/Sly4HackPackLevels.xml");
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(level));
    if (!def) return std::fprintf(stderr, "no level %s\n", level.c_str()), 2;
    ape::ApeLevelDef_LoadLevelXml(*def);
    ape::ApeLevel lv;
    if (!ape::ApeLevel_Load(*def, lv) || lv.packs.empty()) return std::fprintf(stderr, "level %s did not load\n", level.c_str()), 2;
    const hp::Cooked c = hp::Cooked::parse(agl::CookedBytes(*lv.packs.front()));
    const hp::Level L = hp::Level::load(c);
    FILE* f = std::fopen(file.c_str(), "w");
    if (!f) return 2;
    for (const hp::Instance& in : L.instances) {
        const hp::Transform w = L.world(in);
        std::fprintf(f, "%s %s parent=%d pos=(%.3f %.3f %.3f) z=(%.3f %.3f %.3f) def=%08x flags=%x", in.kind.c_str(), in.name.c_str(), in.parent, w.p[0], w.p[1],
                     w.p[2], w.z[0], w.z[1], w.z[2], in.defHash, in.flags);
        for (const auto& [k, v] : in.rec.fields) {
            if (k == "name" || k == "xBasis" || k == "zBasis" || k == "position" || k == "nameHash" || k == "defHash" || k == "flags") continue;
            if (!v.s.empty()) std::fprintf(f, " %s=%s", k.c_str(), v.s.c_str());
            else if (v.type == hp::FT::F32) std::fprintf(f, " %s=%g", k.c_str(), v.f[0]);
            else if (v.type == hp::FT::V3) std::fprintf(f, " %s=(%g %g %g)", k.c_str(), v.f[0], v.f[1], v.f[2]);
            else std::fprintf(f, " %s=%x", k.c_str(), v.u);
        }
        std::fputc('\n', f);
    }
    // the GeomDefs (their light group decides a draw's lights, RENDER.md "Lights") and the light definitions
    // (with their LODs: GLOD mesh hash : switchDist, and the GEOH fade fields the LOD choice reads, RENDER.md "LOD")
    for (const auto& [h, g] : L.geoms) {
        std::fprintf(f, "GEOMDEF %08x %s lightGroup=%x fade=(%g %g %g) lods=", h, g.name.c_str(), g.lightGroup, g.nearZFadeRange, g.nearZFadeDist,
                     g.minNearFadeAlpha);
        for (const auto& [mh, d] : g.lods) std::fprintf(f, " %08x:%g", mh, d);
        std::fputc('\n', f);
    }
    for (const auto& [h, r] : L.lights) {
        std::fprintf(f, "LIGHTDEF %08x", h);
        for (const auto& [k, v] : r.fields) {
            if (!v.s.empty()) std::fprintf(f, " %s=%s", k.c_str(), v.s.c_str());
            else if (v.type == hp::FT::F32) std::fprintf(f, " %s=%g", k.c_str(), v.f[0]);
            else std::fprintf(f, " %s=%x", k.c_str(), v.u);
        }
        std::fputc('\n', f);
    }
    for (const auto& [h, r] : L.points) {
        std::fprintf(f, "POINTDEF %08x", h);
        for (const auto& [k, v] : r.fields) {
            if (!v.s.empty()) std::fprintf(f, " %s=%s", k.c_str(), v.s.c_str());
            else if (v.type == hp::FT::F32) std::fprintf(f, " %s=%g", k.c_str(), v.f[0]);
            else std::fprintf(f, " %s=%x", k.c_str(), v.u);
        }
        std::fputc('\n', f);
    }
    std::fclose(f);
    std::printf("%zu instances\n", L.instances.size());
    return 0;
#else
    return 2;
#endif
}

} // namespace game
