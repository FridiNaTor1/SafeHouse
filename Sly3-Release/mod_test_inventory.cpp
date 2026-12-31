#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_inventory.h"
#include "mod_test_world.h"

#include "clock.h"
#include "gl.h"
#include "hud.h"
#include "mod_vehicle_menu.h"
#include "modloader.h"
#include "pcinput.h"
#include "porttext.h"
#include "region.h"
#include "scene.h"
#include "screenrt.h"
#include "sw.h"
#include "../platform/draw_packet.h"

#include <GLFW/glfw3.h>
#include "studio_input.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <cstdlib>

extern int g_frameJoy;

namespace sly3 {
namespace {
constexpr int columns = 4;
constexpr int pageSize = columns * 2;
bool fromScene(const TestInventoryItem& item) { return item.category == "Decor"; }

bool trace()
{
    static const bool enabled = std::getenv("SLY3_INVENTORY_TRACE") != nullptr;
    return enabled;
}

std::string lower(std::string text)
{
    for (char& ch : text)
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return text;
}

struct Inventory {
    const SW* world{};
    uint32_t serial{};
    TestInventoryInput input;
    std::vector<TestInventoryItem> items;
    std::vector<std::string> categories{"Alles"};
    std::vector<std::string> terms;
    std::vector<int> matches;
    int tab = 0, focus = 0;
    std::string query, message;
    std::string moveKeys = "WASD", heightKeys = "Q / E";
    bool layoutKnown = false;
    int undoKey = GLFW_KEY_Z;
    bool typing = false, error = false;
    float messageUntil = 0, hintUntil = 0;

    int frame = -1;
    std::bitset<GLFW_KEY_LAST + 1> keys;
    bool left = false, right = false, consumed = false, waitRelease = false;

    bool active(const SW* sw) const {
        return world && sw == world && FModTestFloor(sw) && sw->serial == serial;
    }
    void readLayout() {
        // Movement is physical. Show the keycaps that occupy those
        // positions, and keep undo on the local Z key (e.g. AZERTY).
        auto keycap = [&](int key) {
            const char* name = glfwGetKeyName(key,0);
            char ch = name && *name ? name[0] : char(key);
            if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
            if (ch == 'Z') undoKey = key;
            return ch >= 'A' && ch <= 'Z' ? ch : char(key);
        };
        for (char& ch : moveKeys) ch = keycap(ch);
        heightKeys[0] = keycap(GLFW_KEY_Q);
        heightKeys[4] = keycap(GLFW_KEY_E);
        keycap(GLFW_KEY_Y);
        layoutKnown = true;
    }
    void filter() {
        matches.clear();
        for (int i = 0; i < int(items.size()); ++i) {
            if (tab && (categories[tab] == "Oefenen" ? fromScene(items[i]) : items[i].category != categories[tab])) continue;
            if (!query.empty() && terms[i].find(query) == std::string::npos) continue;
            matches.push_back(i);
        }
        focus = 0;
        if (trace()) std::printf("inventory: filter tab=%d query=%s count=%zu\n", tab, query.c_str(), matches.size());
    }
    void initialize(SW* sw, const std::vector<TestInventoryItem>& catalog) {
        *this = {};
        world = sw;
        serial = sw->serial;
        hintUntil = g_clock.t + 7.f;
        items = catalog;
        for (const auto& item : items) {
            const auto source = fromScene(item) ? "spelobjecten " : "oefenen ";
            terms.push_back(source + lower(item.name + " " + item.category));
            if (std::find(categories.begin(), categories.end(), item.category) == categories.end())
                categories.push_back(item.category);
        }
        if (std::any_of(items.begin(),items.end(),fromScene)) categories.push_back("Oefenen");
        filter();
    }
    void pick() {
        if (matches.empty()) return;
        input.selected = matches[focus];
        input.fly = true;
        input.open = false;
        typing = false;
        message.clear();
        if (trace()) std::printf("inventory: select index=%d\n", input.selected);
    }
} menu;

// Draw and hit-test in the game's 640 x 448 canvas. The engine converts
// both the cursor and the HUD through the same letterboxed viewport.
struct Box {
    float x, y, w, h;
    bool hit(const TestInventoryMouse& mouse) const {
        return mouse.x >= x && mouse.y >= y && mouse.x < x+w && mouse.y < y+h;
    }
};
constexpr Box search{271, 44, 268, 32}, clear{508, 44, 31, 32}, close{550, 44, 34, 32};
constexpr Box choose{430, 317, 154, 36};
constexpr Box previousPage{430,371,36,32}, nextPage{548,371,36,32};
Box category(int tab) {
    const bool native = menu.categories.back() == "Oefenen";
    const float step = (native ? 500.f : 536.f) / float(menu.categories.size());
    const float extra = native && menu.categories[tab] == "Decor" ? 36.f : 0.f;
    const float offset = native && menu.categories[tab] == "Oefenen" ? 36.f : 0.f;
    return {56 + step * tab + offset, 90, step + extra - 8, 28};
}
Box card(int slot) { return {56.f + (slot % columns)*134, 129.f + (slot / columns)*94, 126, 85}; }

using Keys = std::bitset<GLFW_KEY_LAST + 1>;
void browse(GLFWwindow* window, const Keys& press, bool shift, bool ctrl,
            const TestInventoryMouse& mouse, bool click)
{
    const int count = int(menu.categories.size());
    int tab = menu.tab;
    if (press[GLFW_KEY_TAB]) tab = (tab + (shift ? count-1 : 1)) % count;
    if (click)
        for (int i = 0; i < count; ++i)
            if (category(i).hit(mouse)) tab = i;

    if (click) menu.typing = search.hit(mouse);
    if (press[GLFW_KEY_SLASH] || (ctrl && press[GLFW_KEY_F])) menu.typing = true;
    std::string query = menu.query;
    if ((click && clear.hit(mouse)) || press[GLFW_KEY_DELETE]) query.clear();
    if (press[GLFW_KEY_BACKSPACE] && !query.empty()) query.pop_back();
    if (!ctrl) {
        for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_Z && query.size() < 24; ++k) {
            if (!press[k] || k == GLFW_KEY_SLASH) continue;
            // Printable names follow the active layout (also on AZERTY).
            const char* name = window ? glfwGetKeyName(k, 0) : nullptr;
            char ch = name && *name ? name[0] : char(k);
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || (ch == ' ' && !query.empty())) {
                menu.typing = true;
                query += ch;
            }
        }
    }
    if (tab != menu.tab || query != menu.query) {
        menu.query = query;
        menu.tab = tab;
        menu.filter();
    }
    if (menu.matches.empty()) return;

    const int end = int(menu.matches.size()) - 1;
    const int horizontal = int(press[GLFW_KEY_RIGHT]) - int(press[GLFW_KEY_LEFT]);
    const int vertical = int(press[GLFW_KEY_DOWN]) - int(press[GLFW_KEY_UP]);
    const int page = int(press[GLFW_KEY_PAGE_DOWN] || (click && nextPage.hit(mouse)))
                   - int(press[GLFW_KEY_PAGE_UP] || (click && previousPage.hit(mouse)))
                   - (end >= pageSize ? std::clamp(mouse.wheel,-1,1) : 0);
    const int movement = horizontal + columns * vertical - (end < pageSize ? mouse.wheel : 0);
    if (page) {
        const int from = menu.focus / pageSize;
        const int to = std::clamp(from + page,0,end / pageSize);
        if (from != to) menu.focus = to * pageSize;
        menu.typing = false;
        if (trace()) std::printf("inventory: page=%d focus=%d\n",to+1,menu.focus);
    } else if (movement) {
        menu.focus = std::clamp(menu.focus + movement, 0, end);
        menu.typing = false;
    }
    if (!page && (click || (mouse.moved && !movement))) {
        const int start = menu.focus / pageSize * pageSize;
        for (int slot = 0; slot < pageSize && start + slot <= end; ++slot) {
            if (!card(slot).hit(mouse)) continue;
            menu.focus = start + slot;
            if (click) return menu.pick();
            break;
        }
    }
    if (press[GLFW_KEY_ENTER] || press[GLFW_KEY_KP_ENTER] || (click && choose.hit(mouse))) menu.pick();
}

bool otherMenu() { return FMouseMenuUp() || FModVehicleMenuOpen() || slyforge::ModLoader::uiModal(); }
}

bool FTestInventoryOpen()
{
    return menu.input.open && menu.active(g_psw) && !otherMenu();
}

bool FTestInventoryView()
{
    return (menu.input.open || menu.input.fly) && menu.active(g_psw) && !otherMenu();
}

bool FTestInventoryCapture()
{
    return (menu.input.open || menu.input.fly || (menu.frame == g_frameJoy && menu.consumed)) &&
           menu.active(g_psw) && !otherMenu();
}

void PollTestInventory(GLFWwindow* window)
{
    if (!menu.active(g_psw) || menu.frame == g_frameJoy) return;
    menu.frame = g_frameJoy;
    auto& in = menu.input;
    in = {in.selected, in.open, in.fly};
    menu.consumed = in.open || in.fly;
    if (otherMenu()) return;
    if (window && (!slyforge::InputFocused(window) ||
                   glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE))
        window = nullptr; // A background window accepts only scripted input.

    if (window && !menu.layoutKnown) menu.readLayout();
    Keys held;
    auto read = [&](int k) { held[k] = TestInventoryKey(window, k); };
    read(GLFW_KEY_N);
    read(GLFW_KEY_F);
    read(GLFW_KEY_ESCAPE);
    read(menu.undoKey);
    for (int k : {GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT, GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL}) read(k);
    if (in.open) {
        for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_Z; ++k) read(k);
        for (int k = GLFW_KEY_ENTER; k <= GLFW_KEY_PAGE_DOWN; ++k) read(k);
        read(GLFW_KEY_KP_ENTER);
    } else if (in.fly) {
        for (int k : {GLFW_KEY_W, GLFW_KEY_A, GLFW_KEY_S, GLFW_KEY_D, GLFW_KEY_E, GLFW_KEY_Q,
                      GLFW_KEY_R, GLFW_KEY_ENTER, GLFW_KEY_KP_ENTER}) read(k);
    }
    const Keys press = held & ~menu.keys;
    menu.keys = held;
    const auto mouse = ReadTestInventoryMouse(window);
    const bool click = mouse.left && !menu.left;
    const bool cancel = press[GLFW_KEY_ESCAPE] || (mouse.right && !menu.right);
    menu.left = mouse.left;
    menu.right = mouse.right;
    const bool shift = held[GLFW_KEY_LEFT_SHIFT] || held[GLFW_KEY_RIGHT_SHIFT];
    const bool ctrl = held[GLFW_KEY_LEFT_CONTROL] || held[GLFW_KEY_RIGHT_CONTROL];
    if (menu.waitRelease) {
        // A held Esc or right click after closing mustn't pause or attack.
        menu.waitRelease = held[GLFW_KEY_ESCAPE] || held[GLFW_KEY_F] || held[GLFW_KEY_N] || mouse.left || mouse.right;
        if (menu.waitRelease) {
            menu.consumed = true;
            return;
        }
    }
    if (in.open) {
        if (cancel || (press[GLFW_KEY_N] && !menu.typing) || (click && close.hit(mouse))) {
            in.open = false;
            menu.waitRelease = !in.fly;
            menu.typing = false;
            if (trace()) std::printf("inventory: close\n");
        } else browse(window, press, shift, ctrl, mouse, click);
        return;
    }
    if (press[GLFW_KEY_N]) {
        in.open = true;
        menu.typing = false;
        if (trace()) std::printf("inventory: open\n");
        return;
    }
    if (press[GLFW_KEY_F] || (in.fly && cancel && in.selected < 0)) {
        in.fly = !in.fly;
        menu.waitRelease = !in.fly;
        if (!in.fly) menu.hintUntil = g_clock.t + 4.f;
        in.selected = -1;
        if (trace()) std::printf("inventory: %s\n", in.fly ? "fly" : "play");
        return;
    }
    if (ctrl && press[menu.undoKey]) {
        menu.consumed = in.undo = true;
        if (trace()) std::printf("inventory: undo\n");
        return;
    }
    if (!in.fly) return;
    if (cancel) {
        in.selected = -1;
        if (trace()) std::printf("inventory: cancel\n");
        return;
    }
    in.fast = shift;
    in.forward = int(held[GLFW_KEY_W]) - int(held[GLFW_KEY_S]);
    in.right = int(held[GLFW_KEY_D]) - int(held[GLFW_KEY_A]);
    in.up = int(held[GLFW_KEY_E]) - int(held[GLFW_KEY_Q]);
    in.lookX = mouse.dx;
    in.lookY = mouse.dy;
    in.wheel = float(mouse.wheel);
    in.rotate = held[GLFW_KEY_R] ? (shift ? -1.f : 1.f) : 0.f;
    in.place = in.selected >= 0 && (click || press[GLFW_KEY_ENTER] || press[GLFW_KEY_KP_ENTER]);
}

const TestInventoryInput& UpdateTestInventory(SW* world, const std::vector<TestInventoryItem>& items)
{
    static const TestInventoryInput empty;
    if (!FModTestFloor(world) || items.empty()) return empty;
    if (!menu.active(world)) menu.initialize(world, items);
    if (menu.frame != g_frameJoy) PollTestInventory(nullptr);
    // A guest dialog or garage owns this tick. Suspend interactions with
    // placed objects without dropping the user's camera or selection.
    if (otherMenu()) {
        static const TestInventoryInput paused{.open=true};
        static const TestInventoryInput pausedFly{.open=true,.fly=true};
        return menu.input.fly ? pausedFly : paused;
    }
    return menu.input;
}

void TestInventoryFeedback(const char* message, bool error)
{
    menu.message = message;
    menu.error = error;
    menu.messageUntil = g_clock.t + 1.8f;
    if (trace()) std::printf("inventory: feedback error=%d text=%s\n", int(error), message);
}
namespace {
using Color = glm::vec4;
using Point = glm::vec2;
constexpr Color ink{13,21,38,128}, tile{34,48,74,128}, edge{59,77,103,128};
constexpr Color white{244,249,255,128}, muted{184,201,224,128}, mint{89,230,196,128}, gold{255,201,96,128};
// Sly 3 uses a strict greater-than test on both backends. Equal depths
// would leave the first polygon (e.g. the panel) over later details.
float depth;
float nextLayer() { return (depth += 8.f) / 16777216.f; }

void fill(Box b, Color color, float cut = 0)
{
    const float layer = nextLayer();
    if (!cut) {
        g_hud.FillScreenRect(b.x,b.y,b.x+b.w,b.y+b.h,color,layer);
        return;
    }
    const float l = b.x, t = b.y, r = l+b.w, d = t+b.h;
    const Point vertices[] = {
        {l+cut,t},{r-cut,t},{r,t+cut}, {l+cut,t},{r,t+cut},{l,t+cut},
        {l,d-cut},{r,d-cut},{r-cut,d}, {l,d-cut},{r-cut,d},{l+cut,d}
    };
    g_hud.FillScreenTris(vertices,12,color,layer);
    g_hud.FillScreenRect(l,t+cut,r,d-cut,color,layer);
}

void stroke(Point a, Point b, float width, Color color)
{
    g_hud.FillScreenLine(a,b,width,color,nextLayer());
}

void label(const FONTBRX& font, const std::string& value, Box b, float size, Color color, bool center = false)
{
    const auto text = StrToGameText(value);
    float width = 0;
    for (size_t i = 0, bytes = 1; i < text.size(); i += bytes)
        width += font.DxFromCh(ChDecode(text, i, &bytes)) * size / 51.2f;
    const float scale = width > b.w ? b.w / width : 1.f;
    const float x = b.x + (center ? b.w*.5f : 0.f);
    const float y = (b.y + b.h*.5f - 224.f) * 480.f / 448.f - size*.5f;
    g_hud.DrawTextBox(font,nullptr,text,x-320.f,y,size,scale,1,0,0,int(center),0,
        Color(color.r,color.g,color.b,0),Color(0,0,0,1),Color(0),16768000.f,false);
}

// Small, original vector versions of the objects. No file reads, GPU
// readback or dependence on the optional map editor's graphics backend.
void icon(int kind, float x, float y, float scale = 1)
{
    auto pt = [&](float dx,float dy) { return Point(x+dx*scale,y+dy*scale); };
    auto box = [&](float l,float t,float w,float h,Color c,float bevel=0) {
        fill({x+l*scale,y+t*scale,w*scale,h*scale},c,bevel*scale);
    };
    auto tri = [&](Point a,Point b,Point c,Color color) {
        const Point points[] = {a,b,c};
        g_hud.FillScreenTris(points,3,color,nextLayer());
    };
    auto line = [&](float a,float b,float c,float d,float w,Color color) {
        stroke(pt(a,b),pt(c,d),w*scale,color);
    };
    const Color steel{80,105,133,128}, light{143,173,196,128};
    if (kind == 0) {
        box(-21,-18,42,37,{113,62,40,128},3);
        for (int i=0; i<4; ++i) box(-19,-16+i*8,38,7,{189,113,61,128});
        box(-20,-17,40,3,{243,175,96,128});
        for (float dx : {-16.f,10.f}) {
            box(dx,-18,6,37,ink);
            box(dx+1,-16,4,4,steel);
            box(dx+1,13,4,4,steel);
        }
        box(-20,-5,40,3,ink);
        box(-5,-6,10,12,gold,1);
        box(-1,-3,2,6,ink);
    } else if (kind == 1) {
        box(-31,0,62,13,steel,2);
        for (float dx = -28; dx < 27; dx += 9) line(dx,11,dx+5,3,4,gold);
        const Point top[] = {pt(-31,0),pt(-21,-12),pt(21,-12),pt(-31,0),pt(21,-12),pt(31,0)};
        g_hud.FillScreenTris(top,6,light,nextLayer());
        line(-30,0,30,0,2,white);
        line(-22,-4,22,-4,1,steel);
        line(-19,-9,19,-9,1,steel);
    } else if (kind == 2) {
        const auto top = pt(0,-22), l = pt(-17,-2), r = pt(17,-2), b = pt(0,22), c = pt(3,3);
        tri(l,top,c,{168,255,252,128});
        tri(r,top,c,{91,230,249,128});
        tri(l,b,c,{31,181,212,128});
        tri(r,b,c,{22,110,176,128});
        line(-10,-8,-3,-16,2,white);
    } else if (kind == 3) {
        box(-27,-10,54,27,gold,8);
        box(-27,-15,54,28,{29,56,95,128},8);
        for (float dy : {-10.f,0.f}) {
            line(-11,dy+7,1,dy,4,mint);
            line(-1,dy,11,dy+7,4,mint);
        }
    } else {
        const Color body = kind == 4 ? Color(71,217,188,128) :
                           kind == 5 ? Color(240,106,69,128) : Color(163,117,237,128);
        const float h = kind == 6 ? 22.f : 18.f;
        for (float side : {-1.f,1.f}) {
            box(side*(h-5)-4,8,8,11,body,2);
            box(side*7-4,17,8,5,steel,1);
        }
        box(-10,6,20,11,body,2);
        box(-h,-13,2*h,21,body,4);
        box(-h+3,-8,2*h-6,11,ink,3);
        for (float side : {-1.f,1.f}) box(side*7-2,-6,4,6,white,1);
        if (kind == 4) {
            line(0,-12,0,-20,2,mint);
            box(-3,-23,6,6,gold,2);
        } else if (kind == 5) {
            box(-14,-18,28,8,{191,56,44,128},3);
            box(-20,-13,40,4,body,1);
        } else {
            for (float dx : {-10.f,0.f,10.f}) tri(pt(dx-5,-16),pt(dx,-23),pt(dx+5,-16),gold);
            box(-15,-16,30,4,gold);
        }
    }
}

// The menu can be the first frame drawn on a new floor. Project each
// static model directly from the live scene instead of depending on which
// objects the world camera has uploaded. Only eight small textures survive
// a frame. Materials are decoded by the game's own reader, never exported.
using Vec = glm::vec3;
constexpr int thumbWidth = 192, thumbHeight = 128;
struct Thumbnail {
    GLuint texture = 0;
    int index = -1;
    uint32_t serial = 0;
};
std::array<Thumbnail,pageSize> thumbs;

struct Surface {
    TEXSEL tex{};
    std::vector<uint8_t> pixels;
    void read(const SHD* shader) {
        tex = TexselFromShd(shader,0,0);
        std::string error;
        if (!tex.pbmp || !tex.pbmp->dx || !tex.pbmp->dy || tex.pbmp->dx > 2048 || tex.pbmp->dy > 2048 ||
            !FDecodeTexture(tex.pbmp,tex.pclut,pixels,error)) pixels.clear();
    }
    const uint8_t* sample(Point uv) const {
        auto pixel = [](float t,int size,bool clamp) {
            const float u = clamp ? std::clamp(t,0.f,1.f) : t-std::floor(t);
            return std::min(int(u*size),size-1);
        };
        const int u = pixel(uv.x,tex.pbmp->dx,tex.fClampS);
        const int v = pixel(uv.y,tex.pbmp->dy,tex.fClampT);
        return pixels.data() + (v*tex.pbmp->dx+u)*4;
    }
};

struct ThumbnailImage {
    std::vector<float> z = std::vector<float>(thumbWidth*thumbHeight,-1.e30f);
    std::vector<uint8_t> rgba = std::vector<uint8_t>(thumbWidth*thumbHeight*4);
    int covered = 0;
    void triangle(Vec a, Vec b, Vec c, const VTXGLOB& va, const VTXGLOB& vb, const VTXGLOB& vc,
                  const Surface& surface, bool game) {
        const auto cross2 = [](Point x,Point y) { return x.x*y.y - x.y*y.x; };
        const Point ab(b-a), ac(c-a);
        const float det = cross2(ab,ac);
        if (std::abs(det) < .001f) return;
        const Point lo = glm::max(Point(0),Point(glm::min(a,glm::min(b,c))));
        const Point hi = glm::min(Point(thumbWidth-1,thumbHeight-1),Point(glm::max(a,glm::max(b,c))));
        const auto color = [&](const VTXGLOB& vertex) {
            const unsigned v = vertex.rgbaA;
            return Vec(v&255, (v>>8)&255, (v>>16)&255);
        };
        const Vec ca = color(va), cb = color(vb), cc = color(vc);
        // A neutral preview light keeps props readable independently
        // of a dark corner, animated shader or night lighting in the level.
        const auto normal = glm::normalize(glm::cross(b-a,c-a));
        const float light = .81f + .32f*std::abs(glm::dot(normal,Vec(-.38f,.64f,.67f)));
        for (int y = int(lo.y); y <= hi.y; ++y) for (int x = int(lo.x); x <= hi.x; ++x) {
            const Point p = Point(x+.5f,y+.5f)-Point(a);
            const float u = cross2(p,ac)/det, v = cross2(ab,p)/det, w = 1-u-v;
            if (u < 0 || v < 0 || w < 0) continue;
            const int i = y*thumbWidth+x;
            const float depth = a.z*w+b.z*u+c.z*v;
            if (depth <= z[i]) continue;
            Vec rgb = ca*w + cb*u + cc*v;
            if (!surface.pixels.empty()) {
                const Point uv = va.uv*w + vb.uv*u + vc.uv*v;
                if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) continue;
                const auto* t = surface.sample(uv);
                if (t[3] < 16) continue;
                if (game) rgb = glm::mix(Vec(155),rgb,.24f);
                rgb *= Vec(t[0],t[1],t[2])/128.f;
            }
            if (game) rgb *= light;
            if (!rgba[4*i+3]) ++covered;
            z[i] = depth;
            for (int j=0; j<3; ++j) rgba[4*i+j] = uint8_t(std::clamp(rgb[j],0.f,255.f));
            rgba[4*i+3] = 255;
        }
    }

    bool render(const SCENEGLOBSET& model, bool game) {
        if (!model.pglobset) return false;
        const auto& groups = model.pglobset->aglob;
        auto project = [](Vec p) {
            const float forward = .90f*p.x - .436f*p.y;
            return Vec(.436f*p.x+.90f*p.y,.936f*p.z-.352f*forward,.352f*p.z+.936f*forward);
        };
        Vec lo(1.e20f), hi(-1.e20f);
        struct Part { const GLOB* mesh; std::vector<Vec> points; };
        std::vector<Part> parts;
        size_t remaining = 120000;
        for (size_t i=0; i<groups.size(); ++i) {
            const auto& group = groups[i];
            if (group.meshk != MESHK_Strips || !group.fDraw || (i < model.afVisible.size() && !model.afVisible[i])) continue;
            const int shared = group.iglobTemplate;
            const auto& mesh = group.avtx.empty() && shared >= 0 && size_t(shared) < groups.size() ? groups[shared] : group;
            if (mesh.aindex.empty() || mesh.avtx.empty()) continue;
            if (mesh.avtx.size()+mesh.aindex.size() > remaining) return false;
            remaining -= mesh.avtx.size()+mesh.aindex.size();
            const auto matrix = i < model.amatGlob.size() ? model.amatGlob[i] : glm::mat4(1);
            auto& part = parts.emplace_back();
            part.mesh = &mesh;
            part.points.reserve(mesh.avtx.size());
            for (const auto& vertex : mesh.avtx) {
                const auto p = project(Vec(matrix*Color(vertex.pos,1)));
                if (!glm::all(glm::lessThan(glm::abs(p),Vec(1.e8f)))) return false;
                part.points.push_back(p);
                lo = glm::min(lo,p);
                hi = glm::max(hi,p);
            }
        }
        const Vec size = hi-lo;
        if (size.x <= .001f || size.y <= .001f) return false;
        const float factor = std::min((thumbWidth-12)/size.x,(thumbHeight-10)/size.y);
        Surface surface;
        const SHD* last = nullptr;
        for (auto& part : parts) {
            for (Vec& p : part.points)
                p = (p-(hi+lo)*.5f)*factor + Vec(thumbWidth/2,thumbHeight/2,0);
            const auto& mesh = *part.mesh;
            for (const auto& sub : mesh.asubglob) {
                if (last != sub.pshd) surface.read(last = sub.pshd);
                const size_t end = size_t(sub.firstIndex)+sub.indexCount;
                if (end > mesh.aindex.size()) continue;
                for (size_t j=sub.firstIndex; j+2<end; j+=3) {
                    const auto a=mesh.aindex[j], b=mesh.aindex[j+1], c=mesh.aindex[j+2];
                    if (std::max({a,b,c}) >= part.points.size()) continue;
                    triangle(part.points[a],part.points[b],part.points[c],
                             mesh.avtx[a],mesh.avtx[b],mesh.avtx[c],surface,game);
                }
            }
        }
        return covered >= 24;
    }

    GLuint upload() const {
        const GLuint tex = GlNewTexture(thumbWidth,thumbHeight,GL_LINEAR,true);
        if (!tex) return 0;
        if (const auto* packets = PpacketsTex()) {
            packets->uploadTexture(tex,0,0,0,0,thumbWidth,thumbHeight,rgba.data());
            packets->generateMipmaps(tex);
        } else {
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,thumbWidth,thumbHeight,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        return tex;
    }
};

void previewIcon(int slot, int index, float x, float y, float scale = 1.f)
{
    const auto& item = menu.items[index];
    auto& thumb = thumbs[slot];
    if (thumb.index != index || thumb.serial != menu.serial) {
        GlDeleteTexture(thumb.texture);
        thumb = {0,index,menu.serial};
        if (item.preview) {
            ThumbnailImage image;
            if (image.render(*item.preview,fromScene(item))) thumb.texture = image.upload();
            if (trace()) std::printf("inventory: preview index=%d pixels=%d rendered=%d\n",index,image.covered,int(thumb.texture!=0));
        }
    }
    if (!thumb.texture) return icon(fromScene(item) ? 0 : item.icon,x,y,scale);
    const float h = scale*26, w = h*1.5f*(480.f/448.f);
    g_hud.DrawTexQuad(thumb.texture,x-w,y-h,x+w,y+h,0,0,1,1,Color(128),nextLayer());
}

void cross(Box box, Color color)
{
    const Point p(box.x+box.w*.5f,box.y+box.h*.5f);
    stroke(p-Point(5,5),p+Point(5,5),2,color);
    stroke(p-Point(5,-5),p+Point(5,-5),2,color);
}

void drawCatalog(const FONTBRX& font)
{
    const Color shade{5,10,22,82};
    g_hud.Pillarbox(shade,nextLayer());
    fill({0,0,640,448},shade);
    fill({37,31,568,388},{4,10,21,73},12);
    fill({36,26,568,388},ink,12);
    fill({36,26,568,5},mint,2);
    label(font,"Inventaris",{56,41,151,35},27,white);
    fill({214,46,43,27},tile,5);
    label(font,std::to_string(menu.matches.size()),{216,45,39,27},16,mint,true);
    fill(search,menu.typing ? mint : edge,6);
    fill({273,46,264,28},tile,4);
    g_hud.DrawRing(288,59,6,4,1,muted,nextLayer());
    stroke({292,63},{297,68},2,muted);
    label(font,menu.query.empty() ? (menu.typing ? "Typ om te zoeken" : "Zoek op naam of categorie") : menu.query,
          {306,43,199,32},16,menu.query.empty() ? muted : white);
    if (!menu.query.empty()) cross(clear,muted);
    fill(close,tile,6);
    cross(close,white);

    for (int i = 0; i < int(menu.categories.size()); ++i) {
        const Box box = category(i);
        const bool game = menu.categories[i]=="Decor";
        const Color accent = game ? gold : mint;
        fill(box,i == menu.tab ? accent : game ? Color(61,56,60,128) : tile,5);
        label(font,game ? "Spelobjecten" : menu.categories[i],{box.x+5,box.y-1,box.w-10,box.h},15,
              i == menu.tab ? ink : game ? gold : muted,true);
    }
    const int count = int(menu.matches.size());
    const int start = menu.focus / pageSize * pageSize;
    for (int slot = 0; slot < pageSize; ++slot) {
        const int i = start+slot;
        const Box box = card(slot);
        if (i >= count) continue;
        const auto& item = menu.items[menu.matches[i]];
        const bool current = i == menu.focus;
        fill(box,current ? gold : edge,7);
        fill({box.x+2,box.y+2,box.w-4,box.h-4},current ? Color(61,56,60,128) : tile,5);
        if (fromScene(item)) {
            const Point corner[] = {{box.x+6,box.y+6},{box.x+17,box.y+6},{box.x+6,box.y+17}};
            g_hud.FillScreenTris(corner,3,gold,nextLayer());
        }
        previewIcon(slot,menu.matches[i],box.x+box.w*.5f,box.y+30);
        label(font,item.name,{box.x+6,box.y+53,box.w-12,25},17,current ? gold : white,true);
    }
    if (count) {
        const auto& current = menu.items[menu.matches[menu.focus]];
        const std::string source = fromScene(current) ? "Spelobject" : "Oefening";
        label(font,current.name + "   /   " + source,{56,312,358,21},17,gold);
        label(font,current.detail,{56,333,358,20},15,muted);
        fill(choose,mint,6);
        label(font,"In de hand",{438,315,138,36},18,ink,true);
    } else {
        label(font,"Geen resultaten",{56,179,528,33},24,white,true);
        label(font,"Pas je zoekterm aan of kies een andere categorie.",{60,217,520,26},17,muted,true);
    }
    fill({56,365,528,1},edge);
    label(font,"Tab   Categorie",{56,374,108,24},14,muted);
    label(font,"Klik of Enter   Kiezen",{175,374,145,24},14,muted);
    label(font,"Esc   Sluiten",{329,374,90,24},14,muted);
    if (count > pageSize) {
        const int page = start / pageSize + 1, total = (count + pageSize - 1) / pageSize;
        for (const int dir : {-1,1}) {
            const Box arrow = dir < 0 ? previousPage : nextPage;
            const bool enabled = dir < 0 ? page > 1 : page < total;
            fill(arrow,enabled ? tile : ink,5);
            const Color tint = enabled ? mint : edge;
            for (const int side : {-1,1})
                stroke({arrow.x+18-3*dir,arrow.y+16+6*side},{arrow.x+18+4*dir,arrow.y+16},2.4f,tint);
        }
        label(font,std::to_string(page)+" / "+std::to_string(total),{468,373,78,25},16,white,true);
    } else label(font,"Pijlen   Bladeren",{434,374,150,24},14,muted,true);
}
}

void DrawTestInventory(const SW* world)
{
    if (!menu.world) return;
    const bool active = menu.active(world);
    if (!active || (!menu.input.open && menu.input.selected < 0))
        for (auto& thumb : thumbs)
            if (thumb.texture) { GlDeleteTexture(thumb.texture); thumb = {}; }
    if (!active || otherMenu()) return;
    const auto* font = PfontHud();
    if (!font) return;
    depth = 16763500.f;
    if (menu.input.open) return drawCatalog(*font);
    const auto& in = menu.input;
    if (!menu.message.empty() && menu.messageUntil > g_clock.t) {
        fill({173,48,294,28},ink,6);
        label(*font,menu.message,{182,47,276,28},16,menu.error ? gold : mint,true);
    }
    if (!in.fly) {
        if (g_clock.t >= menu.hintUntil) return;
        fill({188,395,264,30},{13,21,38,114},7);
        label(*font,"N   Inventaris",{200,394,112,30},15,mint,true);
        label(*font,"F   Vliegen",{328,394,100,30},15,white,true);
        return;
    }
    const bool held = in.selected >= 0;
    fill({54,held ? 361.f : 389.f,532,held ? 68.f : 40.f},{13,21,38,122},7);
    if (held) {
        const auto& item = menu.items[in.selected];
        previewIcon(menu.focus%pageSize,in.selected,82,379,.46f);
        label(*font,item.name,{103,366,104,24},16,gold);
        label(*font,"Klik   Plaats",{213,366,87,24},14,white);
        label(*font,"Wiel   Afstand",{309,366,98,24},14,white);
        label(*font,"R   Draai",{413,366,70,24},14,white);
        label(*font,"Esc   Loslaten",{487,366,90,24},14,white);
        fill({67,394,506,1},edge);
        for (Point axis : {Point(1,0),Point(-1,0),Point(0,1),Point(0,-1)}) {
            const Point center(320,224);
            stroke(center+axis*3.f,center+axis*9.f,3,ink);
            stroke(center+axis*3.f,center+axis*9.f,1.5f,white);
        }
    }
    label(*font,"N   Inventaris",{67,396,98,25},14,mint);
    label(*font,"F   Spelen",{173,396,80,25},14,mint);
    label(*font,menu.moveKeys+"   Vlieg",{255,396,91,25},14,muted);
    label(*font,menu.heightKeys+"   Hoogte",{351,396,91,25},14,muted);
    label(*font,"Ctrl+Z   Ongedaan",{450,396,123,25},14,muted);
}
}
#endif
