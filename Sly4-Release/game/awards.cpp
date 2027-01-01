// Sly 4's trophies (game/awards.h, docs/TROPHIES.md).
#include "awards.h"

#include "data.h"
#include "name_hash.h"
#include "mouse_input.h"
#include "trophies/trophies.h"

#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>
#include <map>

namespace cane::sly4::awards {
namespace {

struct State {
    bool init = false;
    std::map<uint32_t, int> byName;   // Awards.xmb: the name's hash -> Number (the trophy id)
    int maxMasks = 50, treasureAward = 20;
    bool leftPrev = false, rightPrev = false;
    float mx = -1, my = -1;
};
State g;

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(ape::HashName(name));
    return v ? v : "";
}

ape::MouseState readMouse(GLFWwindow* w) {
    ape::MouseState m;
    if (!w) return m;
    double x = 0, y = 0;
    glfwGetCursorPos(w, &x, &y);
    int ww = 0, wh = 0;
    glfwGetWindowSize(w, &ww, &wh);
    if (ww <= 0 || wh <= 0) return m;
    const ape::GuiMousePosition p = ape::MapGuiMousePosition(x, y, ww, wh, ww, wh);
    const bool left = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool right = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    m.x = p.x, m.y = p.y, m.inside = p.inside;
    m.moved = p.x != g.mx || p.y != g.my;
    m.clicked = left && !g.leftPrev, m.rightClicked = right && !g.rightPrev, m.leftHeld = left;
    g.leftPrev = left, g.rightPrev = right, g.mx = p.x, g.my = p.y;
    return m;
}
}  // namespace

void Init(const Assets& assets, const std::filesystem::path& dataDir, const std::filesystem::path& userDir, int maxMasks, int treasureAward) {
    g = {};
    g.maxMasks = maxMasks, g.treasureAward = treasureAward;
    try {
        const auto doc = readXmb(assets, "Scripts/Awards.xmb");
        for (auto a = doc.FindRoot("Awards").FirstChild("Award"); a; a = a.NextSibling("Award")) {
            const std::string name = attr(a, "Name");
            int number = -1;
            a.GetInt(ape::HashName("Number"), &number, -1);   // (an int in the installed XMB)
            if (!name.empty() && number >= 0) g.byName[ape::HashName(name)] = number;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "awards: Scripts/Awards.xmb: %s\n", e.what());
    }
    if (userDir.empty()) return;   // (no user folder: tests that never award)
    ape::trophies::Config c;
    c.game = "sly4";
    c.dataDir = dataDir;
    c.userDir = userDir;
    c.language = [] { return std::string("en"); };   // (the port's text is English for now: game/gameapp.cpp)
    c.fonts = {"FontDetail", "FontBicom", "FontPage"};
    ape::trophies::Init(c);
    g.init = true;
}

void Shutdown() {
    if (g.init) ape::trophies::Shutdown();
    g.init = false;
}

bool GiveNumber(int number) { return g.init && ape::trophies::Unlock(number); }
bool Give(uint32_t nameHash) {
    const auto it = g.byName.find(nameHash);
    if (it == g.byName.end()) {
        std::fprintf(stderr, "awards: no award %08x in Scripts/Awards.xmb\n", nameHash);
        return false;
    }
    return GiveNumber(it->second);
}
bool Give(const std::string& name) {
    const bool got = Give(ape::HashName(name));
    if (got) std::printf("awards: %s\n", name.c_str()), std::fflush(stdout);
    return got;
}

void ThiefNetBought(int bought, int total) {
    if (bought > 0) Give("ThiefNetBuyFirst");
    if (total > 0 && bought >= total) Give("ThiefNetBuyAll");
}
void MasksCollected(int collected) {
    if (collected > 0) Give("MaskFirst");
    if (g.maxMasks > 0 && collected >= g.maxMasks) Give("MaskAll");
}
void TreasuresStolen(int stolen) {
    if (g.treasureAward > 0 && stolen >= g.treasureAward) Give("Treasures");
}
void Frame(float dt) {
    if (g.init) ape::trophies::Frame(dt);
}
void Draw() {
    if (!g.init) return;
    ape::trophies::List_Draw();
    ape::trophies::DrawPopup();
}
void OpenList() {
    if (g.init) ape::trophies::List_Open();
}
bool ListOpen() { return g.init && ape::trophies::List_IsOpen(); }
bool UpdateList(float dt, uint32_t held, uint32_t pressed, GLFWwindow* window) {
    if (!g.init) return false;
    const ape::MouseState m = readMouse(window);
    return ape::trophies::List_Update(dt, pressed, held, &m);
}
std::string ListLabel() { return ape::trophies::MenuLabel(); }

}  // namespace cane::sly4::awards
