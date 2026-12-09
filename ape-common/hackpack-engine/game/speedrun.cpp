// Speedrunner mode in Bentley's Hackpack (shadownet/speedrun.h): started by the launcher with a fresh temporary save
// folder; the timer runs from the new game's start (the main menu's New Game) to the category's end:
//   hackpack.any  the basement opens (the MechWolf key: the save's kBasementSeen, the game's ending)
//   hackpack.100  the completion reaches 100 %
// then the time goes to ShadowNet (not with Debug mode on; the Hackpack has no mods). The timer is drawn top right.
#include "speedrun.h"

#include <cstring>
#include <memory>
#include <string>

#include "shadownet/speedrun.h"
#include "shadownet/tasks.h"

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "cloud.h"
#include "debugmenu.h"
#include "qol.h"
#include "save.h"

namespace game::speedrun {
namespace {
shadownet::speedrun::Timer g_timer;
shadownet::Task<shadownet::Result<shadownet::json>> g_submit;
std::string g_status;
float g_check = 0;

shadownet::Client& client() {
    static shadownet::Client c("hackpack");
    return c;
}

// (the debug menu's text drawing, game/debugmenu.cpp)
struct Text {
    std::unique_ptr<gui::Widget> root;
    gui::Widget* label = nullptr;
};
Text g_text;
gui::Font* font() {
    static gui::Font* f = nullptr;
    if (!f)
        for (const char* n : {"FontDetail", "FontMinigames", "FontBicom", "FontCopyright"})
            if ((f = gui::Font_Find(n))) break;
    return f;
}
bool textReady() {
    if (!font()) return false;
    if (!g_text.root) {
        g_text.root = std::make_unique<gui::Widget>();
        g_text.root->name = "Speedrun";
        auto w = std::make_unique<gui::Widget>();
        w->kind = gui::WidgetKind::Label;
        w->align = gui::detail_ParseAlign("TR");
        w->anchor = gui::detail_ParseAlign("TL");
        w->leading = 0.5f;
        w->parent = g_text.root.get();
        g_text.label = w.get();
        g_text.root->children.push_back(std::move(w));
    }
    g_text.label->font = font();
    return true;
}
void drawText(const std::string& s, float x, float y, float size, const uint8_t c[4]) {
    if (!textReady() || s.empty()) return;
    gui::Widget& w = *g_text.label;
    w.SetString(s);
    w.position[0] = x, w.position[1] = y;
    w.scale[0] = w.scale[1] = size / float(std::max(1, font()->LineHeight()));
    std::memcpy(w.color, c, 4);
    gui::Gui_Draw(g_text.root.get());
}

void finish() {
    g_timer.stop();
    ape::Log("speedrun: %s finished in %s", shadownet::speedrun::board().c_str(), shadownet::formatTimeMs(g_timer.ms()).c_str());
    using B = shadownet::speedrun::Block;
    switch (shadownet::speedrun::blocked(DebugMenu_On(), {}, client())) {
    case B::None: break;
    case B::DebugMode: g_status = qol::Text(qol::Txt::ScoresNoDebug); return;
    case B::Unverified: g_status = qol::Text(qol::Txt::CloudVerify); return;
    case B::Unavailable: g_status = qol::Text(qol::Txt::CloudOfficial); return;
    default: g_status = qol::Text(qol::Txt::CloudSignIn); return;
    }
    g_status = qol::Text(qol::Txt::CloudWait);
    const int64_t ms = g_timer.ms();
    g_submit.start([ms] { return shadownet::speedrun::submit(client(), ms); });
}
} // namespace

void Init(const std::string& userDir) {
    shadownet::speedrun::init(userDir);
    if (Active()) ape::Log("speedrun: %s (a fresh save folder; the timer starts with New Game)", shadownet::speedrun::board().c_str());
}
bool Active() { return shadownet::speedrun::active(); }

void NewGameStarted() {
    if (Active()) g_timer.start();
}

void Frame(float dt) {
    if (!Active()) return;
    if (g_submit.ready()) {
        auto r = g_submit.take();
        g_status = r.ok() ? std::string(qol::Text(qol::Txt::SpeedrunSent)) : std::string(qol::Text(qol::Txt::CloudFailed)) + " " + r.error.message;
    }
    if (!g_timer.running() || !save::Loaded()) return;
    if ((g_check -= dt) > 0) return;
    g_check = 0.25f;
    const std::string cat = shadownet::speedrun::category();
    if (cat == "any" && save::U8(save::kBasementSeen)) finish();
    else if (cat == "100" && save::CompletionPercent() >= 100) finish();
}

void Draw() {
    if (!Active()) return;
    float sx0, sy0, sx1, sy1;
    gui::ScreenRect(&sx0, &sy0, &sx1, &sy1);
    static const uint8_t white[4] = {255, 255, 255, 255}, gold[4] = {255, 214, 90, 255}, grey[4] = {200, 200, 200, 255};
    const std::string cat = shadownet::speedrun::category();
    const std::string title = cat == "100" ? "100%" : "Any%";
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    const uint8_t back[4] = {0, 0, 0, 150};
    gui::DrawRect(0, sx1 - 300, sy0 + 14, sx1 - 14, sy0 + (g_status.empty() ? 92 : 122), back);
    drawText(title, sx1 - 26, sy0 + 20, 22, grey);
    drawText(shadownet::formatTimeMs(g_timer.ms()), sx1 - 26, sy0 + 44, 38, g_timer.done() ? gold : white);
    if (!g_status.empty()) drawText(g_status, sx1 - 26, sy0 + 92, 16, grey);
    r.End();
}

} // namespace game::speedrun
