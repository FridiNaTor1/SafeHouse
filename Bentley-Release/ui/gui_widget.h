#pragma once
// The GUI system (EBOOT ui: 0x39d000-0x3ab000, Sanzaru's "H6I" scenes), the runtime half: textures, fonts, the widget
// tree built from a scene's <instances>, its <Scripts> (tweens), focus and navigation, and drawing through the GUI
// renderer (gui_render.h). The loading half (the scene XMBs, their preloaded assets in the original's file order) is
// game/gui.cpp. Notes: Bentley-Release/notes/GUI.md.
//
// A scene (Scripts/UI/<name>.xmb):
//   <H6I><assets> Texture / FontPage / Font </assets> <Scripts> script* </Scripts> <instances> Frame* </instances></H6I>
// instances: <Frame>, <label> (text), <Image> (a texture), <Tile> (a 9-slice box), <clone FROM="path"> (a copy of another widget, then the
// clone's own attributes and children). Widgets are found by dotted paths from a scene root ("FrontEnd.Menus.Main",
// "Common.3DElements.Pause.Menu"; FUN_0039faf4). Attributes (FUN_003a84a0): position (vec3), scale (vec3), color,
// visible, expand (fill the parent), Size (vec2), align (the widget's own reference point) / anchor (the parent's
// point it sits on): "T/M/B" x "L/C/R" letters in any order (bits 0-1 horizontal L0 C1 R2, bits 4-5 vertical T0 M1 B2),
// TakeFocus; labels: Font, string ($STR_ / $BUTTON_ tokens), Wrap, Leading, tracking; images: Texture.
// "3DElements" frames (attribute h_11272e87 = 1) are drawn in the level's 3D space at a 3D anchor
// (game/hud3d.cpp: the 3DTextObject locators of the HUD entities); their scale (~0.006) is world units per GUI pixel.
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../ape/xmb.h"
#include "gui_render.h"

namespace gui {

struct GuiTexture;   // game/gui.h

// ---------------------------------------------------------------- textures (ui/gui_texture.cpp)
// the .san packs' GTF textures by file name (GUI/GUI_Common.san); loose TGAs otherwise
void Texture_AddPack(std::shared_ptr<const std::vector<uint8_t>> pack);
bool Texture_InPack(const std::string& path);
GuiTexture* Texture_Get(const std::string& path);   // decoded on first use (cached); never null (width 0 = missing)
TexHandle Texture_Handle(GuiTexture* t);            // uploaded on first use
void Texture_ReleaseAll();
size_t Texture_Count(size_t* uploaded);   // the decoded GUI textures (and how many are on the GPU) (--leak-check)
bool DecodeGtf(const uint8_t* gtf, size_t size, int* width, int* height, std::vector<uint8_t>& rgba);

// ---------------------------------------------------------------- fonts (ui/gui_font.cpp)
// A FontPage (FUN_003a05cc / C8e36d8::vf0c): a texture with up to 256 glyphs whose cells come from a glyph map BMP
// (8-bit, palette: blue baseline rows, green cell outlines), in reading order from `firstchar` (or the <map> list).
struct Glyph {
    uint16_t x = 0, y = 0;     // the cell's top left in the texture (pixels)
    uint8_t w = 0, h = 0;      // the cell's size
    int16_t above = 0;         // baseline - top (pixels)
    uint8_t frames = 1;        // an animated glyph: its frames side by side (the red cells after its green one)
};
struct FontPage {
    std::string name;
    GuiTexture* texture = nullptr;
    uint32_t firstChar = 0x20;
    std::vector<uint32_t> map;           // explicit character list (<map>), else firstChar + index
    std::vector<Glyph> glyphs;
    int lineHeight = 0;                  // the smallest distance between two baselines in the map
    bool noRgb = false;                  // NoRGB="1": the texture's colour is ignored (white x alpha): button glyphs
    const Glyph* Find(uint32_t ch) const;
};
struct FontPageRef {
    FontPage* page = nullptr;
    float scale = 1.0f, tracking = 0.0f;
};
struct Font {
    std::string name;
    float scale[2] = {1, 1};
    bool preload = true;   // PreLoad="1": the other pages are fitted to the first page's line height (FUN_003a1780)
    std::vector<FontPageRef> pages;
    // the page holding a character, nullptr if none
    const FontPageRef* PageFor(uint32_t ch, const Glyph** glyph) const;
    int LineHeight() const { return pages.empty() || !pages[0].page ? 64 : pages[0].page->lineHeight; }
};
FontPage* Font_LoadPage(const ape::XmbNode& node, std::map<std::string, GuiTexture*>& sceneTextures);
Font* Font_Find(const std::string& name);
Font* Font_Add(std::unique_ptr<Font> f);
FontPage* FontPage_Find(const std::string& name);
FontPage* FontPage_Add(std::unique_ptr<FontPage> p);

// strings: "$STR_X" / "$BUTTON_X" tokens resolved through the string table (recursively), UTF-8 -> code points
std::u32string ResolveText(const std::string& text);

// controller prompts: the button glyphs (U+1000.. of the FontButtons pages) drawn as the active controller's icons
// (ui/gui_prompts.cpp); false: draw the original glyph
struct PromptIcon {
    TexHandle texture = 0;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    float aspect = 1.0f;
};
bool Prompt_Icon(uint32_t ch, PromptIcon* out, bool mouseOrbit);
void Prompt_Update();   // once per frame: the last used device (pad family / keyboard)
// touch play (game/touch.cpp): the PS3's own glyphs (the prompts name the buttons the screen's controls show), and every
// text line with a button glyph drawn this frame recorded with its box in GUI space and the PS3 buttons it names
// (ape::PadButton bits), so a tap on a prompt presses its button
struct PromptHit {
    uint32_t buttons = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
void Prompt_SetTouch(bool on);
bool Prompt_Touch();
void Prompt_SetRecording(bool on);   // (off while the touch controls draw their own labels)
// the hits of the frame drawn last; Prompt_EndFrame makes this frame's the last one
const std::vector<PromptHit>& Prompt_Hits();
uint32_t Prompt_MouseButtons(uint32_t allowed);
void Prompt_EndFrame();
uint32_t Prompt_GlyphButtons(uint32_t ch);
std::string Prompt_Debug();   // (the counters, for the touch log)   // a FontButtons glyph's PS3 buttons, 0 none (sticks, the tilt)

// ---------------------------------------------------------------- widgets
enum class WidgetKind : uint8_t { Frame, Label, Image, Tile };

struct Affine {   // x' = a*x + c*y + tx, y' = b*x + d*y + ty
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    Affine operator*(const Affine& o) const {
        return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.tx + c * o.ty + tx,
                b * o.tx + d * o.ty + ty};
    }
    void Apply(float x, float y, float* ox, float* oy) const { *ox = a * x + c * y + tx, *oy = b * x + d * y + ty; }
    static Affine Translate(float x, float y) { return {1, 0, 0, 1, x, y}; }
    static Affine Scale(float x, float y) { return {x, 0, 0, y, 0, 0}; }
};

struct Script;
class Widget;
using MessageFn = std::function<void(Widget&, const std::string& msg)>;

class Widget {
public:
    std::string name;
    uint32_t nameHash = 0;
    WidgetKind kind = WidgetKind::Frame;
    Widget* parent = nullptr;
    std::vector<std::unique_ptr<Widget>> children;
    std::string scene;            // the scene it belongs to (its scripts)

    // properties (FUN_003a84a0's defaults)
    float position[3] = {0, 0, 0};
    float scale[3] = {1, 1, 1};
    float rotation = 0;           // degrees
    uint8_t color[4] = {255, 255, 255, 255};
    float size[2] = {0, 0};
    bool hasSize = false;
    bool visible = true, expand = false, takeFocus = false, is3D = false;
    uint8_t align = 0, anchor = 0;   // bits 0-1: L0 C1 R2; bits 4-5: T0 M1 B2
    // label
    Font* font = nullptr;
    std::string string;
    float wrap = 0, leading = 1.0f, tracking = 0;
    // image
    GuiTexture* texture = nullptr;
    // tile (a 9-slice box of Size: textureTL / TC / TR / ML / MC / MR / BL / BC / BR; a missing corner or edge is
    // its opposite's mirror)
    GuiTexture* tiles[9] = {};
    // animated button glyphs (AnimMode / AnimRate)
    std::string animMode;
    float animRate = 3.0f;        // frames per second (FUN_003a6ac8's default 3)
    float animTime = 0;           // the animated glyphs' clock: since the text was set, while visible (C8e3878::vf98)

    // runtime
    bool focused = false;
    Affine world;                 // the last layout's transform (GUI pixels -> screen)
    float extent[2] = {0, 0};     // the last layout's own size (frame: Size / parent's; label: its text block)
    std::vector<std::unique_ptr<Script>> running;
    MessageFn onMessage;

    Widget();
    ~Widget();                    // (out of line: Script is complete in gui_widget.cpp; widgets made by game code)
    Widget* Child(std::string_view childName) const;
    Widget* Find(std::string_view dottedPath);           // relative to this widget
    void SetString(const std::string& s) {
        if (s != string) animTime = 0;
        string = s;
    }
    void SetVisible(bool v) { visible = v; }
    void SetAlpha(uint8_t a) { color[3] = a; }
    // a named script of the widget's scene (or GUI_Common's): starts it (replacing a running one of the same name)
    bool RunScript(const std::string& scriptName);
    bool ScriptRunning() const { return !running.empty(); }
    std::unique_ptr<Widget> CloneTree() const;
};

// a scene's root widgets ("FrontEnd", "Common", "BinkSubtitles") and its scripts
struct SceneScripts;
void Scene_Build(const std::string& sceneName, const ape::XmbDoc& xml);
void Scene_Clear();
Widget* Gui_Find(std::string_view dottedPath, Widget* relativeTo = nullptr);   // FUN_0039faf4
// a copy of `tmpl` added under `parent` as `name` (the language menu's items: Menu.Item -> Menu.Items.ItemNN); the copy
Widget* Gui_CloneChild(const Widget& tmpl, Widget* parent, const std::string& name);
void Gui_ClearChildren(Widget* w);
size_t Gui_WidgetCount();   // every widget of the built scenes (--leak-check)

// per frame: scripts and tweens (dt seconds)
void Gui_Update(float dt);

// ---------------------------------------------------------------- layout and drawing
// the 3D anchors: a 3DElements frame is drawn where its anchor puts it (game/hud3d.cpp gives the transform of a frame's
// GUI pixels to the screen); frames without one are not drawn
using Anchor3DFn = std::function<bool(const Widget& frame, Affine* toScreen, float* alpha)>;
void Gui_SetAnchor3D(Anchor3DFn fn);

// draws a widget subtree (the 2D frames in the 1280x720 space; 3DElements through their anchors)
void Gui_Draw(Widget* root, float alpha = 1.0f);
// the text block of a label: size in GUI pixels before the widget's scale (for layout / hit tests)
void Label_Measure(const Widget& w, float* width, float* height);
// a screen point inside a widget's last laid-out box (mouse)
bool Widget_Hit(const Widget& w, float sx, float sy);

// ---------------------------------------------------------------- focus and navigation (menus)
// A menu: the focusable items (TakeFocus) under a frame, in their vertical order; up / down move the focus (with the
// UI.KeyRepeat timing), the focused item runs Default_FocusIn, the others Default_FocusOut, the brackets (SelectL /
// SelectR) show on the focused one. The mouse focuses the item under it; a click accepts.
struct MenuNav {
    std::vector<Widget*> items;
    int focus = 0;
    float repeat = 0;
    int held = 0;   // direction held (-1 up, +1 down)
    bool wrap = false;   // up on the first row -> the last, down on the last -> the first (the minigames' pause menu)
    void Build(Widget* frame);
    void SetFocus(int i, bool instant = false);
    // returns: 0 nothing, 1 accept (cross / enter / click), 2 back (circle / escape)
    int Update(float dt, uint32_t padHeld, uint32_t padPressed);
    int step(int dir) const;   // the row dir away (wrapping or not)
    static void (*moveSound)();   // played when Update moves the focus (the game sets it: .PauseMenu_Scroll)
};

// internals for the selftest (ui/gui_selftest.cpp)
bool detail_ParseGlyphMap(const uint8_t* d, size_t n, FontPage& page);
std::vector<uint32_t> detail_ParseMap(const char* s);
uint8_t detail_ParseAlign(const char* s);
int GuiSelftest();   // the GUI's parsers on synthetic data; returns the number of failures

} // namespace gui
