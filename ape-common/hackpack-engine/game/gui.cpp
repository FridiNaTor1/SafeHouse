#include "gui.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/tune.h"
#include "../ui/gui_render.h"
#include "../../gui/gui_host.h"
#include "../../gui/string_table.h"
#include "controller_family.h"

namespace gui {

namespace {
StringTable g_strings;
std::map<std::string, std::unique_ptr<GuiScene>> g_scenes;
// the texture names inside the loaded .san packs (TEXR/TXRH): a scene texture found there is not read from a file
std::map<std::string, uint32_t> g_packTextures;   // lower-case file name -> the pack's index
std::set<std::string> g_loadedMaps;               // the font pages' glyph maps already read

void dumpFontPage(const FontPage& page, std::span<const uint8_t> bytes) {
    if (const char* dd = std::getenv("BENTLEY_FONT_DUMPDIR")) {
        std::FILE* o = std::fopen((std::string(dd) + "/" + page.name + ".bmp").c_str(), "wb");
        if (o) std::fwrite(bytes.data(), 1, bytes.size(), o), std::fclose(o);
        if (page.texture && !page.texture->rgba.empty()) {
            std::FILE* t = std::fopen((std::string(dd) + "/" + page.name + ".pam").c_str(), "wb");
            if (t) {
                std::fprintf(t, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", page.texture->width, page.texture->height);
                std::fwrite(page.texture->rgba.data(), 1, page.texture->rgba.size(), t), std::fclose(t);
            }
        }
    }
}

LabelPrompts labelPrompts(std::string_view source, std::u32string& text) {
    const bool moveStick = source == "$STR_MOVE $LSTICK_CIRCLE_ANIM" || source == "$LSTICK_CIRCLE_ANIM $STR_MOVE";
    if (moveStick && !Prompt_Touch()) {
        const auto& cfg = ape::Config();
        if (cane::input::promptFamily(cfg.promptStyle, cfg.alwaysOriginalPsPrompts) == cane::input::Family::Keyboard) {
            const size_t stick = text.find(U'\u1304');
            if (stick != std::u32string::npos) text.replace(stick, 1, U"\u1001 \u1003 \u1002 \u1004");
        }
    }
    return {!moveStick, source.find("$STR_ORBIT") != std::string_view::npos};
}

void installGuiHost() {
    InstallBentleyGuiRenderer();
    SetHost({
        .readResource = [](std::string_view path) {
            if (const auto f = ape::Fs().Open(path, "rb")) return f->Data();
            return ape::Bytes{};
        },
        .lookupString = Strings_Get,
        .labelPrompts = labelPrompts,
        .glyphButtons = Prompt_GlyphButtons,
        .promptIcon = Prompt_Icon,
        .recordPromptHit = Prompt_RecordHit,
        .mouse = [] { return ape::Mouse(); },
        .mouseButtons = Prompt_MouseButtons,
        .touch = Prompt_Touch,
        .keyRepeat = [] {
            static ape::TuneRef timing("UI.KeyRepeat.Mode1");
            return std::array<float, 2>{timing->v[0], timing->v[1]};
        },
        .touchDebug = [] {
            static const bool on = std::getenv("BENTLEY_TOUCH_DEBUG") != nullptr;
            return on;
        },
        .textDebug = [] { return std::getenv("BENTLEY_GUI_TEXTDEBUG") != nullptr; },
        .dumpFontPage = dumpFontPage,
    });
}

uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

std::string lower(std::string s) {
    for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}
std::string fileName(const std::string& path) {
    const size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? path : path.substr(s + 1);
}

// a .san pack's chunk tree (tag + LE size counting itself + payload): collect the TXRH names
void scanPack(const uint8_t* p, size_t n, uint32_t pack, int depth = 0) {
    size_t o = 0;
    while (o + 8 <= n) {
        const uint32_t size = le32(p + o + 4);
        if (size < 4 || o + 4 + size > n) return;
        const uint8_t* payload = p + o + 8;
        const size_t len = size - 4;
        if (!std::memcmp(p + o, "TXRH", 4) && len > 12) {
            // the header: 12 bytes (a hash, the format), then the texture's file name (a 32-byte field, NUL-terminated)
            size_t k = 12;
            while (k < len && k < 12 + 256 && payload[k] >= 0x20) ++k;
            if (k > 12) g_packTextures[lower(std::string(reinterpret_cast<const char*>(payload + 12), k - 12))] = pack;
        } else if (depth < 8 && (!std::memcmp(p + o, "FORM", 4) || !std::memcmp(p + o, "PROF", 4) || !std::memcmp(p + o, "TEXR", 4))) {
            scanPack(payload, len, pack, depth + 1);
        }
        o += 4 + size;
    }
}

// a Font's pages: each page's glyph map (.bmp), read whole (ApeFile_LoadWhole: tried as a zip, then a file)
void loadFont(const ape::XmbNode& font, const std::map<uint32_t, ape::XmbNode>& pages) {
    for (ape::XmbNode page = font.FirstChild("page"); page; page = page.NextSibling("page")) {
        const char* pageName = page.GetString("Name");
        const auto it = pageName ? pages.find(ape::HashName(pageName)) : pages.end();
        if (it == pages.end()) continue;
        const char* map = it->second.GetString("mapfilename");
        if (map && g_loadedMaps.insert(lower(map)).second) ape::ApeFile_LoadWhole(map);   // a shared page loads once
    }
}

// the fonts the instances use (<label Font="...">) that were not preloaded, in the instances' order
void loadReferencedFonts(const ape::XmbNode& n, const std::map<uint32_t, ape::XmbNode>& fonts,
                         const std::map<uint32_t, ape::XmbNode>& pages) {
    for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) {
        if (const char* f = c.GetString("Font")) {
            const auto it = fonts.find(ape::HashName(f));
            if (it != fonts.end()) loadFont(it->second, pages);
        }
        loadReferencedFonts(c, fonts, pages);
    }
}

// the scene's <assets>: textures with PreLoad (from a pack, else the file), the preloaded fonts' pages; then the
// fonts the scene's instances use
void loadAssets(GuiScene& scene) {
    const ape::XmbNode root = scene.xml->FindRoot("H6I");
    const ape::XmbNode assets = root ? root.FirstChild("assets") : ape::XmbNode();
    if (!assets) return;
    constexpr uint32_t kTexture = ape::HashName("Texture"), kFont = ape::HashName("Font"), kFontPage = ape::HashName("FontPage");
    constexpr uint32_t kName = ape::HashName("Name"), kPreLoad = ape::HashName("PreLoad");
    std::map<uint32_t, ape::XmbNode> pages, fonts;
    for (ape::XmbNode n = assets.FirstChild(); n; n = n.NextSibling()) {
        const char* name = n.GetString(kName);
        if (!name) continue;
        if (n.NameHash() == kFontPage) pages[ape::HashName(name)] = n;
        if (n.NameHash() == kFont) fonts[ape::HashName(name)] = n;
    }
    // in the order of the assets: a preloaded Texture, a preloaded Font's pages (in the Font's order)
    for (ape::XmbNode n = assets.FirstChild(); n; n = n.NextSibling()) {
        bool preload = false;
        n.GetBool(kPreLoad, &preload, false);
        if (n.NameHash() == kTexture && preload) {
            const char* name = n.GetString(kName);
            const char* file = n.GetString("filename");
            if (!name || !file) continue;
            std::string path = file;
            const size_t ext = path.find("$EXT_TEXTURE");
            if (ext != std::string::npos) path.replace(ext, 12, "tga");   // the PS3 build's texture extension
            GuiTexture t;
            t.name = name, t.file = path;
            // (the pack's name field holds 31 characters: longer names match on their first 31)
            if (!g_packTextures.count(lower(fileName(path)).substr(0, 31))) {
                if (auto f = ape::ApeFile_LoadWhole(path)) DecodeTga(f->Data().data(), f->Size(), &t.width, &t.height, t.rgba);
            }
            scene.textures[ape::HashName(name)] = std::move(t);
        } else if (n.NameHash() == kFont && preload) {
            loadFont(n, pages);
        }
    }
    if (const ape::XmbNode instances = root.FirstChild("instances")) loadReferencedFonts(instances, fonts, pages);
}
} // namespace

bool Strings_Load(const char* language) {
    const std::string path = std::string("GUI/Strings_") + language + ".str";
    auto f = ape::ApeFile_Open(path, "rb");
    return f && g_strings.Load(f->Data());
}
const char* Strings_Get(uint32_t keyHash) {
    return g_strings.Find(keyHash);
}

void InstallGuiHost() { installGuiHost(); }

void GuiSys_LoadCommon(const char* language) {
    installGuiHost();
    Strings_Load(language);
    // the common pack (its textures: the fonts' pages, buttons, cursors); its GTF textures stay for the GUI
    if (auto pack = ape::ApeFile_Open("GUI/GUI_Common.san", "rb")) {
        scanPack(pack->Data().data(), pack->Size(), 0);
        Texture_AddPack(std::make_shared<const std::vector<uint8_t>>(pack->Data()));
    }
    GuiSys_LoadScene("Common");
}

GuiScene* GuiSys_LoadScene(const char* name) {
    auto scene = std::make_unique<GuiScene>();
    scene->name = name;
    scene->xml = std::make_unique<ape::XmbDoc>(std::string("Scripts/UI/") + name + ".xml");
    if (!scene->xml->Load()) return nullptr;
    loadAssets(*scene);
    // the scene's widgets (ui/gui_widget.cpp): fonts, scripts, the <instances> tree
    Scene_Build(name, *scene->xml);
    GuiScene* p = scene.get();
    g_scenes[lower(name)] = std::move(scene);
    return p;
}

GuiScene* GuiSys_Find(const char* name) {
    const auto it = g_scenes.find(lower(name));
    return it == g_scenes.end() ? nullptr : it->second.get();
}

GuiTexture* GuiSys_FindTexture(const char* scene, const char* assetName) {
    GuiScene* s = GuiSys_Find(scene);
    if (!s) return nullptr;
    const auto it = s->textures.find(ape::HashName(assetName));
    return it == s->textures.end() ? nullptr : &it->second;
}

} // namespace gui
