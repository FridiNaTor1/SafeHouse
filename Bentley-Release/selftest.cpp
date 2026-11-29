// --engine-selftest (ctest bentley-engine): the engine core on synthetic data, no game files: the name hash, the XMB
// runtime's getters and their return codes on a hand-built XMBL, the tuning registry and Tuning_LoadXml's rules, the
// level-def handler tree and walk.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "agl/agl.h"
#include "game/save.h"
#include "ape/leveldef.h"
#include "ape/tune.h"
#include "ape/xmb.h"
#include "ui/gui_widget.h"
#if BENTLEY_AGL
#include "agl/agl_internal.h"
#endif

namespace {

int g_fail = 0;
void check(bool ok, const char* what) {
    if (!ok) std::fprintf(stderr, "engine selftest: %s\n", what), ++g_fail;
}

// a little-endian XMB writer (the install's XMBL; Bentley-Release/notes/FORMATS.md)
struct Writer {
    std::vector<uint8_t> b;
    uint32_t pos() const { return uint32_t(b.size()); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void u16(uint16_t v) { b.push_back(uint8_t(v)), b.push_back(uint8_t(v >> 8)); }
    void put32(uint32_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void str(const char* s) {
        b.insert(b.end(), s, s + std::strlen(s) + 1);
        while (b.size() % 4) b.push_back(0);
    }
    struct Attr { const char* name; ape::XmbType type; uint32_t words[3]; const char* s; };
    // a node with attributes (sorted here) and children (offsets patched by the caller); returns its offset
    uint32_t node(const char* name, uint32_t parent, std::vector<Attr> attrs, uint16_t children, uint32_t* childTable) {
        std::sort(attrs.begin(), attrs.end(), [](const Attr& a, const Attr& c) { return ape::HashName(a.name) < ape::HashName(c.name); });
        const uint32_t at = pos();
        u32(ape::HashName(name)), u32(0), u32(parent), u16(children), u16(uint16_t(attrs.size()));
        const uint32_t ct = pos();
        u32(0);
        const uint32_t atab = pos();
        u32(0);
        std::vector<uint32_t> typeWords((attrs.size() + 7) / 8, 0);
        for (size_t i = 0; i < attrs.size(); ++i) typeWords[i / 8] |= uint32_t(attrs[i].type) << (4 * (i % 8));
        for (uint32_t w : typeWords) u32(w);
        put32(ct, pos());
        *childTable = pos();
        for (int i = 0; i < children; ++i) u32(0);
        put32(atab, pos());
        const uint32_t pairs = pos();
        for (size_t i = 0; i < attrs.size(); ++i) u32(ape::HashName(attrs[i].name)), u32(0);
        for (size_t i = 0; i < attrs.size(); ++i) {
            put32(pairs + 8 * uint32_t(i) + 4, pos());
            const Attr& a = attrs[i];
            if (a.type == ape::XmbType::String) u32(ape::HashName(a.s)), str(a.s);
            else {
                const int n = a.type == ape::XmbType::Vec2 ? 2 : a.type == ape::XmbType::Vec3 ? 3 : 1;
                for (int k = 0; k < n; ++k) u32(a.words[k]);
            }
        }
        return at;
    }
};

uint32_t fbits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

} // namespace

int EngineSelftest() {
    // the hash (hp-decomp's checks)
    check(ape::HashName("Name") == 0x0024728bu, "hash Name");
    check(ape::HashName("Small") == 0x04b59ce7u, "hash Small");
    check(ape::HashName("GenericSpawnParams") == 0xcf1d3a8au, "hash GenericSpawnParams");
    check(ape::HashName("name") == ape::HashName("NAME"), "hash case");

    // <Tuning><var Name="Game.Type" Value="-1"/><var Name="Game.LoadingScreen.ZoomScale" Value="0.5"/>
    //   <var Name="Game.LevelName" Value="FrontEnd"/></Tuning>
    Writer w;
    w.b = {'X', 'M', 'B', 'L'};
    w.u32(0x00040000), w.b.insert(w.b.end(), {'P', 'S', '3', ' '}), w.u32(0);
    w.u16(1), w.u16(0), w.u32(0);
    uint32_t rootChildren = 0, dummy = 0;
    const uint32_t root = w.node("Tuning", 0, {}, 3, &rootChildren);
    w.put32(0x14, root);
    const uint32_t v1 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.Type"}, {"Value", ape::XmbType::Int, {uint32_t(-1)}, nullptr}}, 0, &dummy);
    const uint32_t v2 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.LoadingScreen.ZoomScale"}, {"Value", ape::XmbType::Float, {fbits(0.5f)}, nullptr}}, 0, &dummy);
    const uint32_t v3 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.LevelName"}, {"Value", ape::XmbType::String, {}, "FrontEnd"}}, 0, &dummy);
    w.put32(rootChildren, v1), w.put32(rootChildren + 4, v2), w.put32(rootChildren + 8, v3);
    w.put32(0xC, w.pos());

    ape::XmbDoc doc("synthetic.xml");
    check(doc.LoadFromBytes(w.b), "XMBL load");
    const ape::XmbNode t = doc.FindRoot("Tuning");
    check(bool(t) && t.ChildCount() == 3, "root / children");
    const ape::XmbNode a = t.FirstChild("var");
    const ape::XmbNode b = a.NextSibling("var");
    check(b.Offset() == v2 && b.NextSibling("var").Offset() == v3 && !b.NextSibling("var").NextSibling("var"), "siblings");
    int32_t i = 0;
    float f = 0;
    uint32_t u = 0;
    check(a.GetInt(ape::HashName("Value"), &i, 7) == 0 && i == -1, "GetInt int");
    check(b.GetInt(ape::HashName("Value"), &i, 7) == 0 && i == 0, "GetInt float truncates");
    check(a.GetFloat(ape::HashName("Value"), &f, 2.0f) == 0 && f == -1.0f, "GetFloat int");
    check(a.GetFloat(ape::HashName("Missing"), &f, 2.0f) == 1 && f == 2.0f, "GetFloat missing -> 1");
    check(a.GetU32(ape::HashName("Name"), &u, 0) == 0 && u == ape::HashName("Game.Type"), "GetU32 string -> hash");
    float vec[2];
    const float zero2[2] = {0, 0};
    check(b.GetVec2(ape::HashName("Value"), vec, zero2) == 2, "GetVec2 wrong type -> 2");
    check(std::strcmp(a.GetString("Name"), "Game.Type") == 0, "GetString");
    check(a.GetString("Value") == nullptr, "GetString non-string");

    // the tuning registry and the loader on this document
    auto& reg = ape::Tune_Registry();
    check(reg.size() == 1735, "registry size");
    ape::TuneVar* zoom = ape::Tune_Find("Game.LoadingScreen.ZoomScale");
    check(zoom && zoom->type == ape::TuneType::Float && zoom->f == 0.85f, "ZoomScale default");
    ape::TuneVar* enable = ape::Tune_Find("Game.LoadingScreen.Enable");
    check(enable && enable->type == ape::TuneType::Bool && enable->b, "LoadingScreen.Enable default");

    // the level-def handler tree: a registered path resolves, an unregistered parent drops the handler
    ape::LevelDefXml_RegisterHandlers();
    int called = 0;
    ape::LevelDefXml_RegisterHandler("Nowhere.Child", [&](const ape::XmbNode&) { return ++called, 1; }, false);
    check(called == 0, "handler registry");

#if BENTLEY_AGL
    {
        // spawning and removing a skinned entity over and over keeps one bone palette per slot (hp-alterego: the
        // recycled slot took its template's boneRow, SetBones appended a palette per spawn, the bone buffer the frame
        // uploads grew without end: a stage's thousand NanoBots filled the GPU's GTT)
        agl::Level L;
        agl::InstanceState templ;
        templ.name = "template";
        L.instances.push_back(templ);   // the template
        L.instances.push_back(templ);   // its clone's slot
        std::vector<float> rows(20 * 12, 1.0f);
        check(agl::SetBones(L, 1, rows.data(), 20), "SetBones first palette");
        const size_t baseline = L.bones.size();
        for (int k = 0; k < 1000; ++k) {
            agl::ReuseInstance(L, 1, L.instances[0]);   // removed, spawned again in the same slot
            agl::SetBones(L, 1, rows.data(), 20);
        }
        check(L.bones.size() == baseline, "bone palettes flat over 1000 respawns");
    }
#endif
    g_fail += gui::GuiSelftest();
    // the progression save's layout (game/save.h)
    check(game::save::SelfTest(), "save layout");
    // the light flicker (RENDER.md "Light flicker")
    g_fail += agl::LightFlickerSelftest();
    std::printf("engine selftest: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
