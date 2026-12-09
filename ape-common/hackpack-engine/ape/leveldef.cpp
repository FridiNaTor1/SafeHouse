#include "leveldef.h"

#include <cstring>

namespace ape {

namespace {

// one node of the handler tree (0x7c bytes: +4 callback, +8 recurse, +0xc children by hash, +0x74 parent)
struct HandlerNode {
    LevelHandler cb;
    bool recurse = false;
    std::string path;
    HandlerNode* parent = nullptr;
    std::map<uint32_t, std::unique_ptr<HandlerNode>> children;
};

HandlerNode g_handlerRoot;                 // 0xeba860
HandlerNode* g_context = nullptr;          // DAT_00d05efc: the handler whose children are being walked (null: root)
std::map<uint32_t, std::unique_ptr<ApeLevelDef>> g_levels;   // 0xeba94c
ApeLevelDef* g_current = nullptr;          // DAT_00eba8c8
std::string g_currentXml;                  // 0xeba8cc: the file being walked (error messages)

HandlerNode* findHandler(uint32_t hash) {
    HandlerNode& ctx = g_context ? *g_context : g_handlerRoot;
    const auto it = ctx.children.find(hash);
    return it == ctx.children.end() ? nullptr : it->second.get();
}

// FUN_003b5bb4: walks `node` and its following siblings; returns 0 as soon as a handler does. While a handler runs,
// the context is the handler itself (as DAT_00d05efc in the original), so a handler can walk its children in its
// parent's context (combinedSan).
int walk(XmbNode node) {
    HandlerNode* const saved = g_context;
    int result = 1;
    for (; node; node = node.NextSibling()) {
        g_context = saved;
        HandlerNode* h = findHandler(node.NameHash());
        if (h && h->cb) {
            g_context = h;
            result = h->cb(node);
            if (result != 0 && h->recurse) result = walk(node.FirstChild());
        }
        if (result == 0) break;
    }
    g_context = saved;
    return result;
}

// a handler's children walked in its PARENT's context (combinedSan: its SceneFile children are LevelData.Level.SceneFile)
int walkChildrenAsSiblings(const XmbNode& node) {
    HandlerNode* const saved = g_context;
    g_context = g_context ? g_context->parent : nullptr;
    if (g_context == &g_handlerRoot) g_context = nullptr;
    walk(node.FirstChild());
    g_context = saved;
    return 1;
}

ApeLevelDef* newLevel(const char* name) {
    auto def = std::make_unique<ApeLevelDef>();   // FUN_003b4fd0
    def->name = name;
    ApeLevelDef* p = def.get();
    g_levels[HashName(name)] = std::move(def);
    return p;
}

// ---------------------------------------------------------------- the handlers (LevelData_*_cb)
int Level_cb(const XmbNode& n) {   // 0x3b783c: the level list's <Level name path>
    TraceCall("Level_cb");
    const char* name = n.GetString("name");
    if (name) {
        g_current = newLevel(name);
        if (const char* path = n.GetString("path")) g_current->path = path;
    }
    return 1;
}

int LevelData_cb(const XmbNode&) { return 1; }   // 0x3b7468

int LevelData_Level_cb(const XmbNode& n) {   // 0x3b7618: <Level Name include>: the def by name (made if new)
    TraceCall("LevelData_Level_cb");
    if (const char* name = n.GetString("name")) {
        g_current = ApeLevelDef_Find(HashName(name));
        if (!g_current) g_current = newLevel(name);
    }
    if (const char* inc = n.GetString("include"))
        if (g_current) g_current->includes.push_back(HashName(inc));
    return 1;
}

// 0x3b7f14: <combinedSan Name="Levels/.../All_Combined.san" worldOffset>: the level's pack. The original checks that
// "<Name>.cooked" exists (0x427b2c: an open in "rb"), opens it once more, records it and walks its SceneFile children
// (which then only count: they are inside the pack).
int LevelData_Level_combinedSan_cb(const XmbNode& n) {
    if (!g_current) return 0;
    const char* name = n.GetString("name");
    if (!name) return 0;
    const std::string cooked = std::string(name) + ".cooked";
    TraceCall("ApeFile_Open", "%s rb", cooked.c_str());   // (0x427b2c's existence check)
    const bool exists = Fs().Exists(cooked);
    if (exists) {
        TraceCall("ApeFile_Open", "%s rb", cooked.c_str());
        LevelSceneFile f;
        f.path = cooked;
        f.combined = true;
        static const float zero[3] = {0, 0, 0};
        n.GetVec3(HashName("worldOffset"), f.worldOffset, zero);
        g_current->sceneFiles.push_back(f);
        ++g_current->combinedDepth;
        walkChildrenAsSiblings(n);
        --g_current->combinedDepth;
        return 1;
    }
    walkChildrenAsSiblings(n);
    return 1;
}

int LevelData_Level_SceneFile_cb(const XmbNode& n) {   // 0x3b8254
    if (!g_current) return 0;
    if (g_current->combinedDepth) return 1;   // part of the combined pack
    const char* name = n.GetString("name");
    if (!name) return 0;
    LevelSceneFile f;
    f.path = std::string(name) + ".cooked";   // (config flag 0xebd74b is set by main: the cooked name)
    g_current->sceneFiles.push_back(f);
    return 1;
}

// the remaining LevelData.Level.* handlers keep their element for the systems that will read it (render settings,
// audio, GUI, knowledge scripts): ported with those systems
LevelHandler keep(const char* path) {
    return [path](const XmbNode& n) {
        if (g_current) g_current->settings.push_back({n.NameHash(), path});
        return 1;
    };
}

} // namespace

void LevelDefXml_RegisterHandler(const char* dottedPath, LevelHandler cb, bool recurse) {
    HandlerNode* node = &g_handlerRoot;
    std::string part;
    std::string path(dottedPath);
    size_t start = 0;
    while (true) {
        const size_t dot = path.find('.', start);
        part = path.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        const uint32_t h = HashName(part);
        auto it = node->children.find(h);
        if (it == node->children.end()) {
            if (dot != std::string::npos) return;   // the original drops a handler whose parent is not registered
            auto child = std::make_unique<HandlerNode>();
            child->parent = node;
            child->path = path;
            it = node->children.emplace(h, std::move(child)).first;
        }
        node = it->second.get();
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    node->cb = std::move(cb);
    node->recurse = recurse;
}

void LevelDefXml_RegisterHandlers() {
    if (!g_handlerRoot.children.empty()) return;
    LevelDefXml_RegisterHandler("Level", Level_cb, true);
    LevelDefXml_RegisterHandler("LevelData", LevelData_cb, true);
    LevelDefXml_RegisterHandler("LevelData.Include", keep("LevelData.Include"), false);
    LevelDefXml_RegisterHandler("LevelData.Level", LevelData_Level_cb, true);
    LevelDefXml_RegisterHandler("LevelData.Level.Include", keep("LevelData.Level.Include"), false);
    for (const char* p : {"Stereo3D", "Camera", "Light", "Fog"})
        LevelDefXml_RegisterHandler((std::string("LevelData.Level.") + p).c_str(), keep(p), true);
    LevelDefXml_RegisterHandler("LevelData.Level.combinedSan", LevelData_Level_combinedSan_cb, false);
    LevelDefXml_RegisterHandler("LevelData.Level.SceneFile", LevelData_Level_SceneFile_cb, true);
    for (const char* p : {"DirectorFile", "AnimFile", "ZoneFile", "SoundFile", "Atmospherics", "Bloom", "Dof", "Desaturation",
                          "RadialBlur", "Blur", "WarpScreen", "Shadow"})
        LevelDefXml_RegisterHandler((std::string("LevelData.Level.") + p).c_str(), keep(p), true);
    for (const char* p : {"GeomTemplate", "AnimClipFile", "AsyncFileGroup"})
        LevelDefXml_RegisterHandler((std::string("LevelData.Level.") + p).c_str(), keep(p), false);
    for (const char* p : {"Audio", "Texture", "OcclPlane", "LOD", "BGMusic", "KnowledgeScriptFile", "SettingFile", "PreCacheFiles",
                          "LevelSettingName", "LevelSndGroupName", "GuiFile"})
        LevelDefXml_RegisterHandler((std::string("LevelData.Level.") + p).c_str(), keep(p), true);
}

int ApeLevelDef_LoadLevelList(const char* path) {
    TraceCall("ApeLevelDef_LoadLevelList", "%s", path);
    LevelDefXml_RegisterHandlers();
    XmbDoc doc(path);
    g_context = nullptr;
    if (!doc.Load()) {
        Log("Fail to load up the level xml file (%s)!", path);
        return 1;
    }
    g_currentXml = path;
    const XmbNode cfg = doc.FindRoot("AssetBuilderConfig");
    const XmbNode levels = cfg ? cfg.FirstChild("Levels") : XmbNode();
    const XmbNode first = levels ? levels.FirstChild("Level") : XmbNode();
    return first ? walk(first) : 0;
}

bool ApeLevelDef_LoadLevelXml(ApeLevelDef& def) {
    TraceCall("ApeLevelDef_LoadLevelXml", "%s", def.path.c_str());
    const std::string file = "Scripts/Levels/" + def.path + "/Levels.xmb";
    g_current = &def;
    if (def.loaded) return true;
    int done = 0;   // the original sets the flag when the walk succeeded, and when the file could not be read
    XmbDoc doc(file);
    g_context = nullptr;
    if (!doc.Load()) {
        Log("Fail to load up the level xml file (%s)!", file.c_str());
        done = 1;
    } else {
        g_currentXml = file;
        if (const XmbNode data = doc.FindRoot("LevelData")) done = walk(data);
    }
    if (done) def.loaded = true;
    return def.loaded;
}

bool ApeLevel_Load(ApeLevelDef& def, ApeLevel& out) {
    out.def = &def;
    out.packs.clear();
    bool ok = true;
    for (const LevelSceneFile& f : def.sceneFiles) {
        TraceCall("ApeFile_Open", "%s rb", f.path.c_str());
        auto tree = Fs().OpenCooked(f.path);
        if (!tree) {
            Log("level %s: missing %s", def.name.c_str(), f.path.c_str());
            ok = false;
            continue;
        }
        out.packs.push_back(std::move(tree));
    }
    return ok;
}

size_t ApeLevelDef_Count() { return g_levels.size(); }
ApeLevelDef* ApeLevelDef_At(size_t i) {
    if (i >= g_levels.size()) return nullptr;
    auto it = g_levels.begin();
    std::advance(it, i);
    return it->second.get();
}
ApeLevelDef* ApeLevelDef_Find(uint32_t nameHash) {
    const auto it = g_levels.find(nameHash);
    return it == g_levels.end() ? nullptr : it->second.get();
}
ApeLevelDef* ApeLevelDef_Current() { return g_current; }

} // namespace ape
