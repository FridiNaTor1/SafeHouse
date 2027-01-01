// The GUI system's widget tree: building it from a scene's <instances> (FUN_003a84a0 and the per-kind builders),
// finding widgets by path (FUN_0039faf4), the scene scripts (FUN_003a9478 Interp, SET, delay, SendMsg), layout,
// drawing and menu navigation. See gui_widget.h and notes/GUI.md.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "../diagnostics.h"
#include "../pad_state.h"
#include "gui_host.h"
#include "gui_widget.h"

namespace gui {
namespace {
bool touchDebug() { return Host().touchDebug && Host().touchDebug(); }
}

// ---------------------------------------------------------------- scripts
struct Tween {
    Widget* target = nullptr;   // the command's target= child (else the script's widget)
    uint32_t property = 0;
    int ramp = 0;          // 0 linear, 1 sin, 2 log, 3 (unnamed: treated as linear)
    float duration = 0, t = 0;
    float from[4] = {0, 0, 0, 0}, to[4] = {0, 0, 0, 0};
    int count = 1;         // components
};
struct Script {
    std::string name;
    ape::XmbNode body;
    ape::XmbNode next;     // the next command
    float wait = 0;
    std::vector<Tween> tweens;
};
Widget::Widget() = default;
Widget::~Widget() = default;


namespace {
// ("group": a frame whose rows the game lays out, Sly 4's in-level pause menu: InGame.3DElements.Pause.Menu)
// ("ClipRegion": a frame that clips its children to its area, Sly 4's subtitles; h_bddd8ecd: a label that types its
// text out with a cursor, Sly 4's Common.Elements.BicomWithCursor: built as a frame and a label)
constexpr uint32_t kFrame = ape::HashName("Frame"), kLabel = ape::HashName("label"), kImage = ape::HashName("Image"),
                   kClone = ape::HashName("clone"), kTile = ape::HashName("Tile"), kGroup = ape::HashName("group"),
                   kClipRegion = ape::HashName("ClipRegion"), kCursorLabel = 0xbddd8ecdu;
// (the ClipRegion clips its children (the objective ticker, the subtitles); h_937b5f0a is the ticker's scrolling
// text, a label)
constexpr uint32_t kScrollText = 0x937b5f0au;
bool isWidget(uint32_t k) {
    return k == kFrame || k == kLabel || k == kImage || k == kClone || k == kTile || k == kGroup || k == kClipRegion ||
           k == kCursorLabel || k == kScrollText;
}
WidgetKind kindOf(uint32_t k) {
    return k == kLabel || k == kCursorLabel || k == kScrollText ? WidgetKind::Label : k == kImage ? WidgetKind::Image : k == kTile ? WidgetKind::Tile : WidgetKind::Frame;
}
constexpr uint32_t kVisible = ape::HashName("visible"), kColorA = ape::HashName("color_A"),
                   kColor = ape::HashName("color"), kScale = ape::HashName("scale"),
                   kPosition = ape::HashName("position"), kRotation = ape::HashName("rotation"),
                   kScaleX = ape::HashName("scale_X"), kScaleY = ape::HashName("scale_Y"), kScaleZ = ape::HashName("scale_Z"),
                   kPositionX = ape::HashName("position_X"), kPositionY = ape::HashName("position_Y"),
                   kPositionZ = ape::HashName("position_Z");
// a one-component property of a vector (the Letterbox scripts' scale_Y / position_Y): the vector and its index
float* component(Widget& w, uint32_t prop) {
    if (prop == kScaleX || prop == kScaleY || prop == kScaleZ) return &w.scale[prop == kScaleX ? 0 : prop == kScaleY ? 1 : 2];
    if (prop == kPositionX || prop == kPositionY || prop == kPositionZ)
        return &w.position[prop == kPositionX ? 0 : prop == kPositionY ? 1 : 2];
    if (prop == kRotation) return &w.rotation;
    return nullptr;
}

struct SceneData {
    std::map<uint32_t, ape::XmbNode> scripts;
    std::map<std::string, GuiTexture*> textures;   // asset name (lower case) -> texture
};
std::map<std::string, SceneData> g_scenes;
std::vector<std::unique_ptr<Widget>> g_roots;
Anchor3DFn g_anchor3D;

std::string lower(std::string s) {
    for (char& c : s) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}

uint8_t parseAlign(const char* s, uint8_t current) {
    uint32_t v = current;
    for (; s && *s; ++s) switch (*s) {
        case 'T': case 't': v &= ~0x30u; break;
        case 'M': case 'm': v = (v & ~0x30u) | 0x10; break;
        case 'B': case 'b': v = (v & ~0x30u) | 0x20; break;
        case 'L': case 'l': v &= ~3u; break;
        case 'C': case 'c': v = (v & ~3u) | 1; break;
        case 'R': case 'r': v = (v & ~3u) | 2; break;
        default: break;
    }
    return uint8_t(v);
}

// a texture of the scene, else GUI_Common's (its PreLoad textures are the game's for every scene: InGame's freeze
// screen bars name Common's CollectLozenge, InGame has no <assets> of its own)
GuiTexture* sceneTexture(SceneData& sd, const char* name) {
    const std::string key = lower(name);
    if (const auto it = sd.textures.find(key); it != sd.textures.end()) return it->second;
    if (const auto c = g_scenes.find("common"); c != g_scenes.end() && &c->second != &sd)
        if (const auto it = c->second.textures.find(key); it != c->second.textures.end()) return it->second;
    return nullptr;
}
void applyAttributes(Widget& w, const ape::XmbNode& n, SceneData& sd) {
    if (const char* name = n.GetString("Name")) w.name = name, w.nameHash = ape::HashName(name);
    n.GetVec3(ape::HashName("position"), w.position, w.position);
    n.GetVec3(kScale, w.scale, w.scale);
    n.GetFloat(ape::HashName("rotation"), &w.rotation, w.rotation);
    if (n.NameHash() == kGroup) n.GetFloat(ape::HashName("Spacing"), &w.rowSpacing, w.rowSpacing);
    n.GetColour(kColor, w.color, w.color);
    n.GetBool(kVisible, &w.visible, w.visible);
    n.GetBool(ape::HashName("expand"), &w.expand, w.expand);
    n.GetBool(ape::HashName("TakeFocus"), &w.takeFocus, w.takeFocus);
    n.GetBool(0x11272e87u, &w.is3D, w.is3D);
    if (n.GetVec2(ape::HashName("Size"), w.size, w.size) == 0) w.hasSize = true;
    w.align = parseAlign(n.GetString("align"), w.align);
    w.anchor = parseAlign(n.GetString("anchor"), w.anchor);
    if (const char* f = n.GetString("Font")) w.font = Font_Find(f);
    if (const char* s = n.GetString("string")) w.string = s;
    n.GetFloat(ape::HashName("Wrap"), &w.wrap, w.wrap);
    n.GetFloat(ape::HashName("Leading"), &w.leading, w.leading);
    n.GetFloat(ape::HashName("tracking"), &w.tracking, w.tracking);
    if (const char* t = n.GetString("Texture"))
        if (GuiTexture* tex = sceneTexture(sd, t)) w.texture = tex;
    static const char* const tileNames[9] = {"textureTL", "textureTC", "textureTR", "textureML", "textureMC",
                                             "textureMR", "textureBL", "textureBC", "textureBR"};
    for (int i = 0; i < 9; ++i)
        if (const char* t = n.GetString(tileNames[i])) {
            const auto it = sd.textures.find(lower(t));
            if (it != sd.textures.end()) w.tiles[i] = it->second;
        }
    if (const char* m = n.GetString("AnimMode")) w.animMode = m;
    n.GetFloat(ape::HashName("AnimRate"), &w.animRate, w.animRate);
    if (w.clip && n.GetVec2(0x76a60dc1u, w.size, w.size) == 0) w.hasSize = true;   // (the region's box)
    if (w.clip) w.is3D = false;   // (a ClipRegion's h_11272e87="1" is not the 3DElements flag: its text is under it)
    if (w.scroll) {
        n.GetFloat(0xfc87e57au, &w.scrollSpeed, w.scrollSpeed);
        n.GetFloat(0x77b9554du, &w.scrollDelay, w.scrollDelay);
        float loops = float(w.scrollLoops);
        n.GetFloat(0x911a2aa2u, &loops, loops);
        w.scrollLoops = int(loops);
    }
}

Widget* findChildPath(Widget* from, std::string_view path) {
    Widget* w = from;
    while (w && !path.empty()) {
        const size_t dot = path.find('.');
        w = w->Child(path.substr(0, dot));
        path = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
    }
    return w;
}

std::unique_ptr<Widget> build(const ape::XmbNode& n, Widget* parent, const std::string& scene, SceneData& sd);

void buildChildren(Widget& w, const ape::XmbNode& n, const std::string& scene, SceneData& sd) {
    for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) {
        const uint32_t k = c.NameHash();
        if (!isWidget(k)) continue;
        // the child is in the tree before its own children are built (clones of ".Common.Elements.X" from inside
        // Elements find X)
        if (auto child = build(c, &w, scene, sd)) {
            child->parent = &w;
            Widget* p = child.get();
            w.children.push_back(std::move(child));
            buildChildren(*p, c, scene, sd);
        }
    }
}

std::unique_ptr<Widget> build(const ape::XmbNode& n, Widget* parent, const std::string& scene, SceneData& sd) {
    std::unique_ptr<Widget> w;
    const uint32_t k = n.NameHash();
    if (k == kClone) {
        const char* from = n.GetString("FROM");
        Widget* src = nullptr;
        if (from && from[0] == '.') src = Gui_Find(from + 1);
        else if (from) {
            // relative: a sibling built before, else up the parents
            for (Widget* p = parent; p && !src; p = p->parent) src = findChildPath(p, from);
            if (!src) src = Gui_Find(from);
        }
        if (!src) {
            ape::Log("gui: clone source %s not found", from ? from : "?");
            return nullptr;
        }
        w = src->CloneTree();
    } else {
        w = std::make_unique<Widget>();
        w->kind = kindOf(k);
        w->clip = k == kClipRegion;
        w->scroll = k == kScrollText;
    }
    w->scene = scene;
    w->parent = parent;
    applyAttributes(*w, n, sd);
    return w;   // (its children: buildChildren, once it is in the tree)
}

// ---------------------------------------------------------------- text layout
// The original's metrics (a label's text is laid out by FUN_003a5bf0, measured per line by FUN_003a5408, drawn by
// FUN_003a5890 + FUN_003a4fc8; the label's size is C8e3878::vf8c):
// - a glyph is its cell's width x the page's scale (fitted to the first page's line height when the font is PreLoad)
//   x the font's scale; one GUI unit per texel;
// - the tracking counts in the space glyph's width (FUN_003a5700: the first page that has a space, else half the
//   first page's line height): after each glyph (label tracking + the page's), a space is (1 + tracking) of it;
// - a line's first baseline is 0.75 x the first page's line height below the text's top; the lines are Leading x
//   that line height apart; vertically the text block (lines x spacing) sits at its align point.
struct Line {
    std::u32string text;
    float width = 0;
};

constexpr float kGlyphScale = 1.0f;

// a character's page, glyph and texel scale (x); false: no page has it
bool glyphOf(const Font& f, uint32_t ch, const FontPageRef** ref, const Glyph** g, float* s) {
    const FontPageRef* r = f.PageFor(ch, g);
    if (!r || !*g) return false;
    float fit = 1.0f;
    if (f.preload && &f.pages[0] != r) {
        const int lh = r->page->lineHeight, lh0 = f.LineHeight();
        if (lh > 0 && lh0 > 0) fit = float(lh0) / float(lh);
    }
    *ref = r;
    *s = r->scale * fit * kGlyphScale;
    return true;
}

// the tracking unit (FUN_003a5700): the space glyph's width
float trackingUnit(const Font& f) {
    const FontPageRef* r;
    const Glyph* g;
    float s;
    if (glyphOf(f, U' ', &r, &g, &s)) return float(g->w) * s * f.scale[0];
    return float(f.LineHeight()) * f.scale[0] * 0.5f;
}

// a line's width as FUN_003a5408 measures it: tracking before every character but the first
float lineWidth(const Font& f, const Widget& w, const std::u32string& text) {
    const float unit = trackingUnit(f);
    float x = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const FontPageRef* r;
        const Glyph* g;
        float s;
        if (glyphOf(f, text[i], &r, &g, &s)) {
            if (i) x += unit * (w.tracking + r->tracking);
            x += float(g->w) * s * f.scale[0];
        } else {
            if (i) x += unit * w.tracking;
            x += unit;
        }
    }
    return x;
}

// the line breaks (FUN_003a5bf0): "\n" ends a line; with a Wrap, the line breaks at its last space once the pen reaches
// the Wrap (after the character that got there). The pen does not reset there: it keeps the width after that space
// (with the space), so the next break comes a little earlier, as in the original.
std::vector<Line> layoutLines(const Widget& w, const std::u32string& text) {
    std::vector<Line> lines(1);
    if (!w.font) return lines;
    const Font& f = *w.font;
    const float unit = trackingUnit(f);
    std::u32string out;
    float x = 0, xAtSpace = 0;
    long lastSpace = -1;
    int count = 0;
    for (char32_t c : text) {
        if (c == U'\n') {
            out.push_back(U'\n');
            x = 0, xAtSpace = 0, lastSpace = -1, count = 0;
            continue;
        }
        if (c == U' ' || c == U'\t' || c == U'\r') {
            lastSpace = long(out.size()), xAtSpace = x;
            out.push_back(U' ');
            ++count;
            x += unit;
            continue;
        }
        const FontPageRef* r;
        const Glyph* g;
        float s;
        if (glyphOf(f, c, &r, &g, &s)) {
            if (count) x += unit * (w.tracking + r->tracking);
            x += float(g->w) * s * f.scale[0];
        } else {
            if (count) x += unit * w.tracking;
            x += unit;
        }
        const float wrap = std::floor(w.wrap);
        if (wrap > 0 && x >= wrap && lastSpace >= 0) {
            out[size_t(lastSpace)] = U'\r';
            x -= xAtSpace, xAtSpace = 0, lastSpace = -1;
        }
        out.push_back(c);
        ++count;
    }
    for (char32_t c : out) {
        if (c == U'\n' || c == U'\r') lines.push_back(Line());
        else lines.back().text.push_back(c);
    }
    for (Line& l : lines) l.width = lineWidth(f, w, l.text);
    // (debug: BENTLEY_GUI_TEXTDEBUG=1 logs each layout: the text, its metrics, the non-ASCII glyphs' cells and frames)
    if (Host().textDebug && Host().textDebug()) {
        std::string t;
        for (char32_t c : text) {
            if (c < 128) t.push_back(char(c));
            else {
                char hex[16];
                std::snprintf(hex, sizeof hex, "<%X", unsigned(c));
                t += hex;
                const Glyph* cg = nullptr;
                if (const FontPageRef* cr = f.PageFor(c, &cg); cr && cg)
                    t += " " + cr->page->name + " " + std::to_string(cg->x) + "," + std::to_string(cg->y) + " " + std::to_string(cg->w) + "x" + std::to_string(cg->h) + " f" + std::to_string(cg->frames);
                t += ">";
            }
        }
        const Glyph* g = nullptr;
        const FontPageRef* r = f.PageFor('A', &g);
        ape::Log("text '%s' font %s unit %.2f lh %d tracking %.3f wrap %.0f lines %zu w0 %.1f A w %d h %d above %d pscale %.2f", t.c_str(), f.name.c_str(), unit,
                 f.LineHeight(), w.tracking, w.wrap, lines.size(), lines[0].width, g ? g->w : 0, g ? g->h : 0, g ? g->above : 0, r ? r->scale : 0.f);
    }
    return lines;
}

// the line spacing and the first baseline below the text's top (FUN_003a5890 / FUN_003a4fc8)
float lineSpacing(const Widget& w) { return float(w.font->LineHeight()) * w.font->scale[1] * w.leading * kGlyphScale; }
float firstBaseline(const Font& f) { return float(f.LineHeight()) * f.scale[1] * 0.75f * kGlyphScale; }

// the text block: the widest line; the lines x their spacing (FUN_003a5890 starts the text at -0.5 x that x the
// vertical align (0 / 1 / 2) from the label's point: our block's top, aligned like a widget of that size)
void labelBlock(const Widget& w, const std::vector<Line>& lines, float* width, float* height) {
    float mw = 0;
    for (const Line& l : lines) mw = std::max(mw, l.width);
    *width = mw;
    *height = w.font ? lineSpacing(w) * float(lines.size()) : 0;
}

// ---------------------------------------------------------------- drawing
float alignFactor(uint8_t bits, bool vertical) {
    const int v = vertical ? (bits >> 4 & 3) : (bits & 3);
    return v == 1 ? 0.5f : v == 2 ? 1.0f : 0.0f;
}

// the clip region being drawn (screen space; a ClipRegion's box): an axis-aligned quad is cut to it, its texture
// coordinates with it
struct ClipRect {
    bool on = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float unit = 0;   // screen pixels per unit of the region's own space (a scrolling text's speed)
};
ClipRect g_clipRect;

void emitQuad(TexHandle tex, const Affine& m, float x0, float y0, float x1, float y1, float u0, float v0, float u1,
              float v1, const uint8_t c[4]) {
    if (g_clipRect.on && m.b == 0 && m.c == 0 && m.a != 0 && m.d != 0) {
        // (in screen space: the quad's edges, then back into its own coordinates)
        float sx0, sy0, sx1, sy1;
        m.Apply(x0, y0, &sx0, &sy0);
        m.Apply(x1, y1, &sx1, &sy1);
        auto cut = [](float& a0, float& a1, float& t0, float& t1, float lo, float hi) {
            const bool flip = a1 < a0;
            float p0 = flip ? a1 : a0, p1 = flip ? a0 : a1;
            float q0 = flip ? t1 : t0, q1 = flip ? t0 : t1;
            if (p1 <= lo || p0 >= hi) return false;
            const float span = p1 - p0;
            if (span <= 0) return false;
            const float n0 = std::max(p0, lo), n1 = std::min(p1, hi);
            const float r0 = q0 + (q1 - q0) * (n0 - p0) / span, r1 = q0 + (q1 - q0) * (n1 - p0) / span;
            if (flip) a0 = n1, a1 = n0, t0 = r1, t1 = r0;
            else a0 = n0, a1 = n1, t0 = r0, t1 = r1;
            return true;
        };
        if (!cut(sx0, sx1, u0, u1, g_clipRect.x0, g_clipRect.x1) || !cut(sy0, sy1, v0, v1, g_clipRect.y0, g_clipRect.y1)) return;
        x0 = (sx0 - m.tx) / m.a, x1 = (sx1 - m.tx) / m.a, y0 = (sy0 - m.ty) / m.d, y1 = (sy1 - m.ty) / m.d;
    }
    GuiVertex q[4];
    const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1}, us[4] = {u0, u1, u0, u1}, vs[4] = {v0, v0, v1, v1};
    for (int i = 0; i < 4; ++i) {
        m.Apply(xs[i], ys[i], &q[i].x, &q[i].y);
        q[i].u = us[i], q[i].v = vs[i];
        std::memcpy(q[i].rgba, c, 4);
    }
    DrawQuad(tex, q);
}

// an animated glyph's frame (FUN_003ab804, every 1 / AnimRate s): AnimMode loop (the default), once, pingpong, reverse
// loop, reverse once; the reverse modes start at the last frame (FUN_003a4fc8)
int animFrame(const Widget& w, int frames) {
    if (frames < 2) return 0;
    const float period = w.animRate >= 1e-5f ? 1.0f / w.animRate : 3.4e38f;
    const long k = long(w.animTime / period);
    const std::string& m = w.animMode;
    if (m == "once") return int(std::min<long>(k, frames - 1));
    if (m == "pingpong") {
        const long p = k % (2 * (frames - 1));
        return int(p < frames ? p : 2 * (frames - 1) - p);
    }
    if (m == "revloop") return int((frames - 1) - k % frames);
    if (m == "revonce") return int(std::max<long>(frames - 1 - k, 0));
    return int(k % frames);
}

std::u32string labelText(const Widget& w, LabelPrompts& prompts) {
    std::u32string text = ResolveText(w.string);
    if (Host().labelPrompts) prompts = Host().labelPrompts(w.string, text);
    return text;
}

// a scrolling text's offset (its own units, leftwards), measured against the clip region it is drawn in (RPCS3, the
// hideout's ticker, build/ref/chars1 in a new line starts at the region's left edge and moves left at
// scrollSpeed of the region's units per second (2.0: 205 px/s at 720p); once its end has left at the left edge it comes in
// again at the right edge, scrollLoops more times (-1 for ever; then it rests at the start)
float scrollOffset(const Widget& w, const Affine& m, float textWidth) {
    if (w.scrollSpeed <= 0 || !g_clipRect.on || m.a == 0 || g_clipRect.unit <= 0) return 0;
    const float region = g_clipRect.x1 - g_clipRect.x0, width = textWidth * std::fabs(m.a);
    const float speed = w.scrollSpeed * g_clipRect.unit;   // (screen pixels per second)
    const float first = width / speed, period = (region + width) / speed;
    if (period <= 0) return 0;
    float left;
    if (w.scrollTime < first) {
        left = g_clipRect.x0 - speed * w.scrollTime;
    } else {
        const float t = w.scrollTime - first;
        if (w.scrollLoops >= 0 && t >= period * float(w.scrollLoops)) left = g_clipRect.x0;
        else left = g_clipRect.x1 - speed * std::fmod(t, period);
    }
    return (m.tx - left) / m.a;
}

void drawLabel(Widget& w, const Affine& m, const uint8_t colour[4]) {
    if (!w.font) return;
    LabelPrompts prompts;
    const std::u32string text = labelText(w, prompts);
    const std::vector<Line> lines = layoutLines(w, text);
    float bw = 0, bh = 0;
    labelBlock(w, lines, &bw, &bh);
    const Font& f = *w.font;
    const float unit = trackingUnit(f), spacing = lineSpacing(w);
    const float hAlign = alignFactor(w.align, false);
    float baseline = firstBaseline(f);
    const float scrolled = w.scroll ? scrollOffset(w, m, bw) : 0.0f;
    for (const Line& l : lines) {
        float x = (bw - l.width) * hAlign - scrolled;
        // (touch play: a line naming a button is a tap target for it, its glyphs' box; ui/gui_prompts.cpp Prompt_RecordHit)
        uint32_t buttons = 0;
        if (colour[3] > 24 && prompts.touchTargets && Host().glyphButtons && Host().recordPromptHit)
            for (char32_t ch : l.text) {
                if (ch >= 0x1000 && ch < 0x1500) buttons |= Host().glyphButtons(uint32_t(ch));
                static bool seen[0x500];
                if (touchDebug() && ch >= 0x1000 && ch < 0x1500 && !seen[ch - 0x1000]) seen[ch - 0x1000] = true, std::printf("glyph U+%04X\n", unsigned(ch));
            }
        // (one target per button glyph: the glyph and the words after it up to the next glyph, the words before the
        // first glyph its own: "Back O" is Circle; "X Yes O No" is Cross on "X Yes", Circle on "O No")
        std::vector<PromptHit> segs;
        PromptHit pending;   // (the words before the first glyph)
        pending.x0 = pending.y0 = 1e9f, pending.x1 = pending.y1 = -1e9f;
        uint32_t charButtons = 0;
        auto grow = [&](float px, float py) {
            float ox, oy;
            m.Apply(px, py, &ox, &oy);
            PromptHit& h = segs.empty() ? pending : segs.back();
            h.x0 = std::min(h.x0, ox), h.x1 = std::max(h.x1, ox), h.y0 = std::min(h.y0, oy), h.y1 = std::max(h.y1, oy);
        };
        for (char32_t ch : l.text) {
            const FontPageRef* r;
            const Glyph* g;
            float s = 1;
            if (ch == U' ' || !glyphOf(f, ch, &r, &g, &s)) {
                x += unit * (1.0f + w.tracking);   // (a space, or a character no page has)
                continue;
            }
            const float sx = s * f.scale[0], sy = s * f.scale[1];
            if (g->w > 2) {
                const float gx0 = x, gy0 = baseline - float(g->above) * sy;
                const float gx1 = gx0 + float(g->w) * sx, gy1 = gy0 + float(g->h) * sy;
                if (buttons) {
                    charButtons = ch >= 0x1000 && ch < 0x1500 ? Host().glyphButtons(uint32_t(ch)) : 0;
                    if (charButtons) {
                        PromptHit h = segs.empty() ? pending : PromptHit{};
                        if (!segs.empty()) h.x0 = h.y0 = 1e9f, h.x1 = h.y1 = -1e9f;
                        h.buttons = charButtons;
                        segs.push_back(h);
                    }
                    grow(gx0, gy0), grow(gx1, gy1), grow(gx0, gy1), grow(gx1, gy0);
                }
                PromptIcon icon;
                if (ch >= 0x1000 && ch < 0x1500 && Host().promptIcon && Host().promptIcon(ch, &icon, prompts.mouseOrbit)) {
                    // the active controller's icon in the glyph's box (square, centred)
                    const float side = std::min(gx1 - gx0, gy1 - gy0) * 1.1f;
                    const float cx = (gx0 + gx1) * 0.5f, cy = (gy0 + gy1) * 0.5f;
                    const float hw = side * 0.5f * icon.aspect, hh = side * 0.5f;
                    const uint8_t white[4] = {255, 255, 255, colour[3]};
                    emitQuad(icon.texture, m, cx - hw, cy - hh, cx + hw, cy + hh, icon.u0, icon.v0, icon.u1, icon.v1, white);
                } else if (r->page->texture) {
                    GuiTexture* t = r->page->texture;
                    const TexHandle th = Texture_Handle(t);
                    if (th && t->width && t->height) {
                        const float fx = float(g->x) + float(g->w) * float(animFrame(w, g->frames));
                        const float u0 = fx / float(t->width), v0 = float(g->y) / float(t->height);
                        const float u1 = (fx + float(g->w)) / float(t->width), v1 = float(g->y + g->h) / float(t->height);
                        uint8_t c[4] = {colour[0], colour[1], colour[2], colour[3]};
                        if (r->page->noRgb) c[0] = c[1] = c[2] = 255;
                        emitQuad(th, m, gx0, gy0, gx1, gy1, u0, v0, u1, v1, c);
                    }
                }
            }
            x += float(g->w) * sx + unit * (w.tracking + r->tracking);
        }
        for (const PromptHit& h : segs)
            if (h.x1 > h.x0) Host().recordPromptHit(h);
        baseline += spacing;
    }
}

void ownSize(const Widget& w, float pw, float ph, float* ow, float* oh) {
    *ow = *oh = 0;
    if (w.expand) *ow = pw, *oh = ph;
    if (w.hasSize) *ow = w.size[0], *oh = w.size[1];
    if (w.kind == WidgetKind::Label) Label_Measure(w, ow, oh);
    if (w.kind == WidgetKind::Image && !w.hasSize && !w.expand && w.texture) *ow = float(w.texture->width), *oh = float(w.texture->height);
}

Affine localTransform(const Widget& w, float pw, float ph, float ow, float oh, bool anchored) {
    const float ax = anchored ? pw * alignFactor(w.anchor, false) : 0, ay = anchored ? ph * alignFactor(w.anchor, true) : 0;
    // (under a HUD text locator too the offset is in the parent's units: world units for a 3D frame's children, e.g.
    // HPMinigames' (0, -0.13) lifts "Press START button" to its lozenge's middle, the text hanging below its point)
    const float px = w.position[0], py = w.position[1];
    Affine t = Affine::Translate(ax + px, ay + py);
    if (w.rotation != 0) {
        const float r = w.rotation * 0.017453292f, c = std::cos(r), s = std::sin(r);
        t = t * Affine{c, s, -s, c, 0, 0};
    }
    return t * Affine::Scale(w.scale[0], w.scale[1]) * Affine::Translate(-ow * alignFactor(w.align, false), -oh * alignFactor(w.align, true));
}

void drawTree(Widget& w, const Affine& parent, float pw, float ph, const uint8_t inherited[4], bool anchored);

// a 9-slice box: corners at their texture's size, edges stretched, the centre filled
void drawTile(Widget& w, const uint8_t c[4]) {
    GuiTexture* const* t = w.tiles;
    auto pick = [&](int i, bool* flipH, bool* flipV) -> GuiTexture* {
        *flipH = *flipV = false;
        if (t[i]) return t[i];
        const int r = i / 3, col = i % 3;
        const int mirrorH = r * 3 + (2 - col), mirrorV = (2 - r) * 3 + col, both = (2 - r) * 3 + (2 - col);
        if (col != 1 && t[mirrorH]) return *flipH = true, t[mirrorH];
        if (r != 1 && t[mirrorV]) return *flipV = true, t[mirrorV];
        if (col != 1 && r != 1 && t[both]) return *flipH = *flipV = true, t[both];
        return nullptr;
    };
    bool fh, fv;
    GuiTexture* corner = pick(0, &fh, &fv);
    const float cw = corner ? std::min(float(corner->width), w.extent[0] * 0.5f) : 0;
    const float ch = corner ? std::min(float(corner->height), w.extent[1] * 0.5f) : 0;
    const float xs[4] = {0, cw, w.extent[0] - cw, w.extent[0]}, ys[4] = {0, ch, w.extent[1] - ch, w.extent[1]};
    for (int i = 0; i < 9; ++i) {
        GuiTexture* tex = pick(i, &fh, &fv);
        const TexHandle th = tex ? Texture_Handle(tex) : 0;
        if (!th) continue;
        const int r = i / 3, col = i % 3;
        emitQuad(th, w.world, xs[col], ys[r], xs[col + 1], ys[r + 1], fh ? 1.f : 0.f, fv ? 1.f : 0.f, fh ? 0.f : 1.f, fv ? 0.f : 1.f, c);
    }
}

void drawContent(Widget& w, const uint8_t c[4]) {
    if (w.kind == WidgetKind::Tile) {
        drawTile(w, c);
    } else if (w.kind == WidgetKind::Label) {
        drawLabel(w, w.world, c);
    } else if (w.kind == WidgetKind::Image && w.texture) {
        if (const TexHandle th = Texture_Handle(w.texture)) emitQuad(th, w.world, 0, 0, w.extent[0], w.extent[1], 0, 0, 1, 1, c);
    }
}

// a 3DElements subtree: each frame with an anchor is drawn at it; the others are searched further down
void draw3D(Widget& w, const uint8_t inherited[4]) {
    if (!w.visible) return;
    uint8_t c[4];
    for (int i = 0; i < 4; ++i) c[i] = uint8_t(unsigned(inherited[i]) * w.color[i] / 255);
    Affine toScreen;
    float alpha = 1;
    if (g_anchor3D && g_anchor3D(w, &toScreen, &alpha)) {
        uint8_t ca[4] = {c[0], c[1], c[2], uint8_t(float(c[3]) * std::clamp(alpha, 0.0f, 1.0f))};
        // the frame's own transform, about its anchor point (no parent box in 3D)
        float ow, oh;
        ownSize(w, 0, 0, &ow, &oh);
        w.world = toScreen * localTransform(w, 0, 0, ow, oh, false);
        w.extent[0] = ow, w.extent[1] = oh;
        drawContent(w, ca);
        for (auto& ch : w.children) drawTree(*ch, w.world, ow, oh, ca, true);
        return;
    }
    for (auto& ch : w.children) draw3D(*ch, c);
}

void drawTree(Widget& w, const Affine& parent, float pw, float ph, const uint8_t inherited[4], bool anchored) {
    if (!w.visible) return;
    uint8_t c[4];
    for (int i = 0; i < 4; ++i) c[i] = uint8_t(unsigned(inherited[i]) * w.color[i] / 255);
    if (w.is3D) {   // "3DElements": drawn at the HUD's 3D anchors
        for (auto& ch : w.children) draw3D(*ch, c);
        return;
    }
    float ow, oh;
    ownSize(w, pw, ph, &ow, &oh);
    w.world = parent * localTransform(w, pw, ph, ow, oh, anchored);
    w.extent[0] = ow, w.extent[1] = oh;
    drawContent(w, c);
    if (w.clip) {   // (the region's box on the screen, within any region it is in)
        const ClipRect outer = g_clipRect;
        float ax, ay, bx, by;
        w.world.Apply(0, 0, &ax, &ay);
        w.world.Apply(ow, oh, &bx, &by);
        ClipRect r{true, std::min(ax, bx), std::min(ay, by), std::max(ax, bx), std::max(ay, by),
                   std::sqrt(w.world.a * w.world.a + w.world.b * w.world.b) / std::max(std::fabs(w.scale[0]), 1e-6f)};
        if (outer.on) r.x0 = std::max(r.x0, outer.x0), r.y0 = std::max(r.y0, outer.y0), r.x1 = std::min(r.x1, outer.x1), r.y1 = std::min(r.y1, outer.y1);
        g_clipRect = r;
        for (auto& ch : w.children) drawTree(*ch, w.world, ow, oh, c, true);
        g_clipRect = outer;
        return;
    }
    for (auto& ch : w.children) drawTree(*ch, w.world, ow, oh, c, true);
}

// ---------------------------------------------------------------- tween values
int ramped(const Tween& t, float* out) {
    float k = t.duration > 0 ? std::clamp(t.t / t.duration, 0.0f, 1.0f) : 1.0f;
    if (t.ramp == 1) k = std::sin(k * 1.5707964f);
    else if (t.ramp == 2) k = std::log1p(k * 1.7182818f);
    for (int i = 0; i < t.count; ++i) out[i] = t.from[i] + (t.to[i] - t.from[i]) * k;
    return t.count;
}

void currentValue(const Widget& w, uint32_t prop, float out[4], int* count) {
    *count = 1;
    if (prop == kColorA) out[0] = w.color[3];
    else if (prop == kColor) {
        for (int i = 0; i < 4; ++i) out[i] = w.color[i];
        *count = 4;
    } else if (prop == kScale) {
        for (int i = 0; i < 3; ++i) out[i] = w.scale[i];
        *count = 3;
    } else if (prop == kPosition) {
        for (int i = 0; i < 3; ++i) out[i] = w.position[i];
        *count = 3;
    } else if (prop == kVisible) out[0] = w.visible ? 1.0f : 0.0f;
    else if (const float* c = component(const_cast<Widget&>(w), prop)) out[0] = *c;
}

void setValue(Widget& w, uint32_t prop, const float* v) {
    if (prop == kColorA) w.color[3] = uint8_t(std::clamp(v[0], 0.0f, 255.0f));
    else if (prop == kColor) for (int i = 0; i < 4; ++i) w.color[i] = uint8_t(std::clamp(v[i], 0.0f, 255.0f));
    else if (prop == kScale) for (int i = 0; i < 3; ++i) w.scale[i] = v[i];
    else if (prop == kPosition) for (int i = 0; i < 3; ++i) w.position[i] = v[i];
    else if (prop == kVisible) w.visible = v[0] != 0;
    else if (float* c = component(w, prop)) *c = v[0];
}

// a value attribute in the property's shape
bool readValue(const ape::XmbNode& n, uint32_t attr, uint32_t prop, float out[4], int count) {
    if (prop == kColor) {
        uint8_t c[4];
        if (n.GetColour(attr, c, c) != 0) return false;
        for (int i = 0; i < 4; ++i) out[i] = c[i];
        return true;
    }
    if (count == 3) return n.GetVec3(attr, out, out) == 0;
    return n.GetFloat(attr, out, out[0]) == 0;
}

void sendMessage(Widget& w, const std::string& msg) {
    for (Widget* p = &w; p; p = p->parent)
        if (p->onMessage) return p->onMessage(w, msg);
}

// runs a script's commands until a delay; false when it has finished
bool step(Widget& w, Script& s, float dt) {
    for (Tween& t : s.tweens) {
        t.t += dt;
        float v[4];
        ramped(t, v);
        setValue(t.target ? *t.target : w, t.property, v);
    }
    s.tweens.erase(std::remove_if(s.tweens.begin(), s.tweens.end(), [](const Tween& t) { return t.t >= t.duration; }), s.tweens.end());
    if (s.wait > 0) {
        s.wait -= dt;
        if (s.wait > 0) return true;
    }
    static const uint32_t kSet = ape::HashName("SET"), kInterp = ape::HashName("Interp"), kDelay = ape::HashName("delay"),
                          kSend = ape::HashName("SendMsg"), kProperty = ape::HashName("Property"),
                          kValue = ape::HashName("Value"), kFrom = ape::HashName("FROM"), kTo = ape::HashName("To"),
                          kDuration = ape::HashName("duration"), kRamp = ape::HashName("Ramp"), kTime = ape::HashName("time"),
                          kMsg = ape::HashName("msg"), kTarget = ape::HashName("target");
    while (s.next) {
        const ape::XmbNode c = s.next;
        s.next = s.next.NextSibling();
        uint32_t prop = 0;
        c.GetU32(kProperty, &prop, 0);
        const uint32_t k = c.NameHash();
        // (target=: a child of the script's widget, by name; Letterbox_Init's Top / Bottom bars)
        Widget* target = &w;
        if (const char* name = c.GetString(kTarget); name && *name) {
            target = w.Find(name);
            if (!target) continue;
        }
        if (k == kSet) {
            float v[4];
            int count;
            currentValue(*target, prop, v, &count);
            if (readValue(c, kValue, prop, v, count)) setValue(*target, prop, v);
        } else if (k == kInterp) {
            Tween t;
            t.target = target == &w ? nullptr : target;
            t.property = prop;
            currentValue(*target, prop, t.from, &t.count);
            std::memcpy(t.to, t.from, sizeof t.to);
            readValue(c, kFrom, prop, t.from, t.count);
            readValue(c, kTo, prop, t.to, t.count);
            c.GetFloat(kDuration, &t.duration, 0);
            uint32_t ramp = 0;
            if (c.GetU32(kRamp, &ramp, 0) == 0) t.ramp = ramp == ape::HashName("sin") ? 1 : ramp == ape::HashName("log") ? 2 : 0;
            setValue(*target, prop, t.from);
            s.tweens.erase(std::remove_if(s.tweens.begin(), s.tweens.end(), [&](const Tween& o) {
                return o.property == prop && o.target == t.target;
            }), s.tweens.end());
            s.tweens.push_back(t);
        } else if (k == kDelay) {
            c.GetFloat(kTime, &s.wait, 0);
            if (s.wait > 0) return true;
        } else if (k == kSend) {
            if (const char* m = c.GetString(kMsg)) sendMessage(w, m);
        }
    }
    return !s.tweens.empty();
}

// (in3D: under a "3DElements" frame. Their animated glyphs run twice as fast as AnimRate says: RPCS3's arcade prompt
// "Orbit" cycles the stick's 6 frames in ~56 flips (hp-hub's anim1 run, every 4 flips), 2 x the default 3 per second; the
// second update of the HUD texts is not found (FUN_0028ca88 / FUN_0028d5f8 tick them with 0))
void updateTree(Widget& w, float dt, bool in3D = false) {
    in3D = in3D || w.is3D;
    if (w.kind == WidgetKind::Label && w.visible) w.animTime += in3D ? 2.0f * dt : dt;
    if (w.scroll && w.visible) w.scrollTime += dt;
    for (size_t i = 0; i < w.running.size();) {
        if (step(w, *w.running[i], dt)) ++i;
        else w.running.erase(w.running.begin() + ptrdiff_t(i));
    }
    for (auto& c : w.children) updateTree(*c, dt, in3D);
}
} // namespace

uint8_t detail_ParseAlign(const char* s) { return parseAlign(s, 0); }

// ---------------------------------------------------------------- Widget
Widget* Widget::Child(std::string_view childName) const {
    const uint32_t h = ape::HashName(childName);
    for (const auto& c : children)
        if (c->nameHash == h) return c.get();
    return nullptr;
}

Widget* Widget::Find(std::string_view dottedPath) { return findChildPath(this, dottedPath); }

std::unique_ptr<Widget> Widget::CloneTree() const {
    auto w = std::make_unique<Widget>();
    w->name = name, w->nameHash = nameHash, w->kind = kind, w->scene = scene;
    std::memcpy(w->position, position, sizeof position), std::memcpy(w->scale, scale, sizeof scale);
    w->rotation = rotation;
    w->rowSpacing = rowSpacing;
    std::memcpy(w->color, color, sizeof color), std::memcpy(w->size, size, sizeof size);
    std::memcpy(w->tiles, tiles, sizeof tiles);
    w->hasSize = hasSize, w->visible = visible, w->expand = expand, w->takeFocus = takeFocus, w->is3D = is3D;
    w->align = align, w->anchor = anchor, w->font = font, w->string = string, w->wrap = wrap, w->leading = leading;
    w->tracking = tracking, w->texture = texture, w->animMode = animMode, w->animRate = animRate;
    w->clip = clip, w->scroll = scroll, w->scrollSpeed = scrollSpeed, w->scrollDelay = scrollDelay, w->scrollLoops = scrollLoops;
    for (const auto& c : children) {
        auto cc = c->CloneTree();
        cc->parent = w.get();
        w->children.push_back(std::move(cc));
    }
    return w;
}

bool Widget::RunScript(const std::string& scriptName) {
    const uint32_t h = ape::HashName(scriptName);
    const ape::XmbNode* body = nullptr;
    for (const char* s : {scene.c_str(), "Common"}) {
        const auto it = g_scenes.find(lower(s));
        if (it == g_scenes.end()) continue;
        const auto sc = it->second.scripts.find(h);
        if (sc != it->second.scripts.end()) {
            body = &sc->second;
            break;
        }
    }
    if (!body) return false;
    StopScript(scriptName);
    auto s = std::make_unique<Script>();
    s->name = scriptName, s->body = *body, s->next = body->FirstChild();
    Script* p = s.get();
    running.push_back(std::move(s));
    if (!step(*this, *p, 0)) running.pop_back();   // (all immediate)
    return true;
}

void Widget::StopScript(std::string_view scriptName) {
    std::erase_if(running, [&](const auto& script) { return script->name == scriptName; });
}

// ---------------------------------------------------------------- scenes
void Scene_Build(const std::string& sceneName, const ape::XmblDocument& xml) {
    SceneData& sd = g_scenes[lower(sceneName)];
    const ape::XmbNode root = xml.FindRoot("H6I");
    if (!root) return;
    constexpr uint32_t kTexture = ape::HashName("Texture"), kFontPage = ape::HashName("FontPage"), kFont = ape::HashName("Font");
    if (const ape::XmbNode assets = root.FirstChild("assets")) {
        for (ape::XmbNode n = assets.FirstChild(); n; n = n.NextSibling()) {
            const char* name = n.GetString("Name");
            if (!name) continue;
            if (n.NameHash() == kTexture) {
                if (const char* file = n.GetString("filename")) {
                    std::string path = file;
                    const size_t ext = path.find("$EXT_TEXTURE");
                    if (ext != std::string::npos) path.replace(ext, 12, "tga");
                    sd.textures[lower(name)] = Texture_Get(path);
                }
            } else if (n.NameHash() == kFontPage) {
                Font_LoadPage(n, sd.textures);
            } else if (n.NameHash() == kFont && !Font_Find(name)) {
                auto f = std::make_unique<Font>();
                f->name = name;
                float s[2] = {1, 1};
                n.GetVec2(ape::HashName("scale"), f->scale, s);
                n.GetBool(ape::HashName("PreLoad"), &f->preload, false);
                for (ape::XmbNode p = n.FirstChild("page"); p; p = p.NextSibling("page")) {
                    FontPageRef r;
                    if (const char* pn = p.GetString("Name")) r.page = FontPage_Find(pn);
                    p.GetFloat(ape::HashName("scale"), &r.scale, 1.0f);
                    p.GetFloat(ape::HashName("tracking"), &r.tracking, 0.0f);
                    if (r.page) f->pages.push_back(r);
                }
                Font_Add(std::move(f));
            }
        }
    }
    if (const ape::XmbNode scripts = root.FirstChild("Scripts"))
        for (ape::XmbNode s = scripts.FirstChild("script"); s; s = s.NextSibling("script"))
            if (const char* n = s.GetString("Name")) sd.scripts[ape::HashName(n)] = s;
    if (const ape::XmbNode inst = root.FirstChild("instances"))
        for (ape::XmbNode n = inst.FirstChild(); n; n = n.NextSibling()) {
            const uint32_t k = n.NameHash();
            if (!isWidget(k)) continue;
            if (k == kClone) {
                if (auto w = build(n, nullptr, sceneName, sd)) {
                    Widget* root = w.get();
                    g_roots.push_back(std::move(w));
                    buildChildren(*root, n, sceneName, sd);
                }
                continue;
            }
            // a root is findable while its children are built (".Common.Elements.X" clones inside "Common")
            auto w = std::make_unique<Widget>();
            w->kind = kindOf(k);
            w->scene = sceneName;
            applyAttributes(*w, n, sd);
            Widget* root = w.get();
            g_roots.push_back(std::move(w));
            buildChildren(*root, n, sceneName, sd);
        }
}

void Scene_Clear() {
    g_roots.clear();
    g_scenes.clear();
}

Widget* Gui_Find(std::string_view path, Widget* relativeTo) {
    if (relativeTo) return relativeTo->Find(path);
    const size_t dot = path.find('.');
    const uint32_t h = ape::HashName(path.substr(0, dot));
    for (auto& r : g_roots)
        if (r->nameHash == h) return dot == std::string_view::npos ? r.get() : r->Find(path.substr(dot + 1));
    return nullptr;
}

void Gui_Update(float dt) {
    for (auto& r : g_roots) updateTree(*r, dt);
}

namespace {
size_t countTree(const Widget& w) {
    size_t n = 1;
    for (const auto& c : w.children) n += countTree(*c);
    return n;
}
}  // namespace
size_t Gui_WidgetCount() {
    size_t n = 0;
    for (const auto& r : g_roots) n += countTree(*r);
    return n;
}

void Gui_SetAnchor3D(Anchor3DFn fn) { g_anchor3D = std::move(fn); }

void Gui_Draw(Widget* root, float alpha) {
    if (!root) return;
    const uint8_t c[4] = {255, 255, 255, uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255.0f)};
    // a root: the 1280x720 screen; a widget deeper down: drawn in its parent's last layout
    if (!root->parent) drawTree(*root, Affine(), 1280, 720, c, true);
    else if (root->parent->is3D) draw3D(*root, c);
    else drawTree(*root, root->parent->world, root->parent->extent[0], root->parent->extent[1], c, true);
}

void Label_Measure(const Widget& w, float* width, float* height) {
    *width = *height = 0;
    if (!w.font) return;
    LabelPrompts prompts;
    labelBlock(w, layoutLines(w, labelText(w, prompts)), width, height);
}

bool Glyph_Draw(const Font& f, uint32_t ch, float x, float y, float side, uint8_t alpha) {
    const FontPageRef* r;
    const Glyph* g;
    float s;
    if (!glyphOf(f, ch, &r, &g, &s) || !r->page->texture || g->w < 1 || g->h < 1) return false;
    const GuiTexture* t = r->page->texture;
    const TexHandle th = Texture_Handle(r->page->texture);
    if (!th || !t->width || !t->height) return false;
    const float k = side * 0.5f / float(std::max(g->w, g->h)), hw = float(g->w) * k, hh = float(g->h) * k;
    const uint8_t c[4] = {255, 255, 255, alpha};
    DrawRect(th, x - hw, y - hh, x + hw, y + hh, c, float(g->x) / float(t->width), float(g->y) / float(t->height),
             float(g->x + g->w) / float(t->width), float(g->y + g->h) / float(t->height));
    return true;
}

bool Widget_Hit(const Widget& w, float sx, float sy) {
    const Affine& m = w.world;
    const float det = m.a * m.d - m.b * m.c;
    if (std::fabs(det) < 1e-9f) return false;
    const float x = sx - m.tx, y = sy - m.ty;
    const float lx = (m.d * x - m.c * y) / det, ly = (-m.b * x + m.a * y) / det;
    return lx >= 0 && ly >= 0 && lx <= w.extent[0] && ly <= w.extent[1];
}

// ---------------------------------------------------------------- menus
namespace {
void collectFocus(Widget* w, std::vector<Widget*>& out) {
    for (auto& c : w->children) {
        if (!c->visible) continue;
        if (c->takeFocus) out.push_back(c.get());
        else collectFocus(c.get(), out);
    }
}
void showBrackets(Widget* w, bool on) {
    for (const char* n : {"SelectL", "SelectR"})
        if (Widget* b = w->Child(n)) b->visible = on;
}
} // namespace

Widget* Gui_CloneChild(const Widget& tmpl, Widget* parent, const std::string& name) {
    if (!parent) return nullptr;
    std::unique_ptr<Widget> w = tmpl.CloneTree();
    w->name = name;
    w->nameHash = ape::HashName(name);
    w->parent = parent;
    parent->children.push_back(std::move(w));
    return parent->children.back().get();
}

void Gui_ClearChildren(Widget* w) {
    if (w) w->children.clear();
}

void MenuNav::Build(Widget* frame) {
    items.clear();
    if (frame) {
        if (frame->rowSpacing > 0) {
            const int count = int(std::count_if(frame->children.begin(), frame->children.end(),
                                                [](const auto& row) { return row->visible; }));
            float y = -0.5f * frame->rowSpacing * float(std::max(0, count - 1));
            for (auto& row : frame->children) {
                if (!row->visible) continue;
                row->position[1] = y;
                y += frame->rowSpacing;
            }
        }
        collectFocus(frame, items);
    }
    std::stable_sort(items.begin(), items.end(), [](Widget* a, Widget* b) { return a->position[1] < b->position[1]; });
    focus = std::clamp(focus, 0, std::max(0, int(items.size()) - 1));
    SetFocus(focus, true);
}

void MenuNav::SetFocus(int i, bool instant) {
    if (items.empty()) return;
    i = std::clamp(i, 0, int(items.size()) - 1);
    for (int k = 0; k < int(items.size()); ++k) {
        Widget* w = items[size_t(k)];
        const bool on = k == i;
        if (w->focused == on && !instant) continue;
        w->focused = on;
        showBrackets(w, on);
        if (instant) {
            static const uint8_t white[4] = {255, 255, 255, 255}, yellow[4] = {0xeb, 0xc1, 0x13, 0xff};
            const uint8_t a = w->color[3];
            std::memcpy(w->color, on ? white : yellow, 4);
            w->color[3] = a;
        } else {
            w->RunScript(on ? "Default_FocusIn" : "Default_FocusOut");
        }
    }
    focus = i;
}

int MenuNav::step(int dir) const {
    const int n = int(items.size());
    return wrap && n > 0 ? ((focus + dir) % n + n) % n : focus + dir;
}

void (*MenuNav::moveSound)() = nullptr;

int MenuNav::Update(float dt, uint32_t held, uint32_t pressed) {
    if (items.empty()) return 0;
    const auto timing = Host().keyRepeat ? Host().keyRepeat() : std::array<float, 2>{};
    const int was = focus;
    const int dir = (held & ape::Pad_Up) ? -1 : (held & ape::Pad_Down) ? 1 : 0;
    if (dir == 0) {
        this->held = 0;
    } else if (dir != this->held) {
        this->held = dir, repeat = timing[1];
        SetFocus(step(dir));
    } else if ((repeat -= dt) <= 0) {
        repeat = timing[0];
        SetFocus(step(dir));
    }
    const ape::MouseState m = Host().mouse ? Host().mouse() : ape::MouseState{};
    for (int remaining = m.scroll; remaining; remaining += remaining > 0 ? -1 : 1)
        SetFocus(step(remaining > 0 ? -1 : 1));
    // (the HUD menus' cursor move: the GUI's event 4 -> GameApp's .PauseMenu_Scroll, FUN_00346770; only when the focus
    // really moved: not against the end of a list that doesn't wrap)
    if (focus != was && moveSound) moveSound();
    if (Host().mouseButtons) pressed |= Host().mouseButtons(ape::Pad_Cross | ape::Pad_Circle);
    if (pressed & (ape::Pad_Cross | ape::Pad_Start)) return 1;
    if (pressed & ape::Pad_Circle) return 2;
    // the mouse: hover focuses, a click accepts
    if (touchDebug() && (m.moved || m.clicked))
        for (const Widget* it : items)
            std::printf("nav item %s at %.0f,%.0f a %.2f d %.2f ext %.0fx%.0f; mouse %.0f,%.0f%s\n", it->name.c_str(), it->world.tx, it->world.ty,
                        it->world.a, it->world.d, it->extent[0], it->extent[1], m.x, m.y, m.clicked ? " click" : "");
    if (m.inside && (m.clicked || (m.moved && !m.scroll))) {
        int hit = -1;
        for (int k = 0; k < int(items.size()) && hit < 0; ++k)
            if (Widget_Hit(*items[size_t(k)], m.x, m.y)) hit = k;
        if (hit < 0 && Host().touch && Host().touch()) {
            // (touch play: a fingertip is wider than a row's text: the nearest row within a finger's reach, the text's
            // box grown by 26 px each way in screen space)
            float best = 1e9f;
            for (int k = 0; k < int(items.size()); ++k) {
                const Widget& it = *items[size_t(k)];
                if (it.extent[0] <= 0 || it.extent[1] <= 0) continue;
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                for (float lx : {0.0f, it.extent[0]})
                    for (float ly : {0.0f, it.extent[1]}) {
                        float ox, oy;
                        it.world.Apply(lx, ly, &ox, &oy);
                        x0 = std::min(x0, ox), x1 = std::max(x1, ox), y0 = std::min(y0, oy), y1 = std::max(y1, oy);
                    }
                const float dx = std::max({x0 - m.x, 0.0f, m.x - x1}), dy = std::max({y0 - m.y, 0.0f, m.y - y1});
                const float d = std::hypot(dx, dy);
                if (dx <= 26 && dy <= 26 && d < best) best = d, hit = k;
            }
        }
        if (hit >= 0) {
            if (hit != focus) {
                SetFocus(hit);
                if (moveSound) moveSound();
            }
            if (m.clicked) return 1;
        }
    }
    if (m.rightClicked) return 2;
    return 0;
}

} // namespace gui
