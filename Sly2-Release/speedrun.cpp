// Speedrunner mode (speedrun.h).
#include "speedrun.h"

#include "cheat.h"
#include "disc.h"
#include "display.h"
#include "hud.h"
#include "pcinput.h"
#include "porttext.h"
#include "savedata.h"
#include "screenrt.h"
#include "../platform/platform.h"

#include "shadownet/mods.h"
#include "shadownet/speedrun.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

float DxTextUi(const FONTBRX& fontBase, const FONTBRX* pfontOther, const std::string& text, float k88);   // splayer.cpp

namespace
{
using shadownet::speedrun::Run;
std::unique_ptr<Run> s_prun;
bool s_fCheats = false;     // (a cheat code ran during the run)
double s_tCheck = 0.0;
constexpr float c_depth = 16760000.0f;

bool FDebug() { return g_pcinput.fDebugKeys; }

void Finish(const char* why)
{
    if (!s_prun || !s_prun->running()) return;
    std::vector<std::string> amod = AstrModsActive();
    if (s_fCheats || IcheatLast() >= 0) s_fCheats = true;
    shadownet::json details = {{"end", why}};
    if (s_fCheats)
    {
        // (the cheat codes are the original game's, but they skip the game: never sent; reported as Debug mode would be)
        s_prun->finish(true, amod, details);
    }
    else s_prun->finish(FDebug(), amod, details);
    std::printf("speedrun: %s finished (%s) in %s\n", shadownet::speedrun::board().c_str(), why, shadownet::formatTimeMs(s_prun->ms()).c_str());
}

std::string StrStatus()
{
    if (!s_prun) return "";
    using S = Run::State;
    using B = shadownet::speedrun::Block;
    switch (s_prun->state())
    {
    case S::Sending: return StrPort(PTX_SpeedrunSending);
    case S::Sent: return StrPort(s_prun->personalBest() ? PTX_SpeedrunBest : PTX_SpeedrunSent);
    case S::Failed:
        if (s_prun->errorCode() == "network") return StrPort(PTX_CloudNetwork);
        return StrPort(PTX_SpeedrunNotSent);
    case S::Blocked:
        switch (s_prun->block())
        {
        case B::DebugMode: return StrPort(s_fCheats ? PTX_SpeedrunCheats : PTX_SpeedrunDebug);
        case B::Mods: return StrPort(PTX_SpeedrunMods);
        case B::Unverified: return StrPort(PTX_CloudVerify);
        case B::Unavailable: return StrPort(PTX_CloudOfficial);
        default: return StrPort(PTX_CloudSignIn);
        }
    default: return "";
    }
}

// (the HUD's own 640 x 448 canvas: x from the picture's right)
float XRight() { return ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f; }
}  // namespace

std::vector<std::string> AstrModsActive()
{
    // (shadownet/mods.h: packages and loose gameplay files count; texture packs and language mods do not)
    std::vector<std::string> a = shadownet::mods::active(cane::path(g_disc.DirMods()), g_disc.AidPackages(), g_disc.CModFiles() > 0);
    for (const auto& gst : g_disc.Aguest()) a.push_back("guest:" + gst.id);
    return a;
}

void SpeedrunInit()
{
    shadownet::speedrun::init(cane::userDirectory());
    if (!shadownet::speedrun::active()) return;
    s_prun = std::make_unique<Run>("sly2");
    std::printf("speedrun: %s (a fresh save folder; the timer starts with the new game)\n", shadownet::speedrun::board().c_str());
}
bool FSpeedrun() { return s_prun != nullptr; }

void SpeedrunNewGame()
{
    if (!s_prun || s_prun->state() != Run::State::Idle) return;
    s_fCheats = IcheatLast() >= 0;
    s_prun->start();
    std::printf("speedrun: the timer starts\n");
}

void SpeedrunExitMovie(const uint8_t* pbKey)
{
    if (!s_prun || !s_prun->running() || !pbKey || shadownet::speedrun::category() != "any") return;
    // (convert.cpp: the credits movie's key in the executable; the exit's own record of it differs in its other bytes:
    // the same movie by its id, 2005 on the USA disc)
    const uint8_t* pbCredits = g_disc.PbElf(0x2A37A8, 64);
    if (pbCredits && FkFromRecord(pbKey).id == FkFromRecord(pbCredits).id) Finish("credits");
}

void SpeedrunFrame()
{
    if (!s_prun) return;
    s_prun->poll();
    if (!s_prun->running()) return;
    if (IcheatLast() >= 0) s_fCheats = true;
    // (test: SLY2N_SPEEDRUNEND=S ends the run once the timer passes S seconds: the submission and its refusals)
    if (static const char* const s_psz = std::getenv("SLY2N_SPEEDRUNEND"); s_psz && s_prun->ms() >= int64_t(std::atof(s_psz) * 1000.0))
    {
        Finish("test");
        return;
    }
    const double t = glfwGetTime();
    if (t - s_tCheck < 0.25) return;
    s_tCheck = t;
    if (shadownet::speedrun::category() == "100" && NGamePercent(g_gamesave) >= 100) Finish("100%");
}

void DrawSpeedrun(int width, int height)
{
    if (!s_prun) return;
    const FONTBRX* pfont = PfontHud();
    if (!pfont) return;
    const std::string cat = shadownet::speedrun::category() == "100" ? "100%" : "Any%";
    const std::string time = shadownet::formatTimeMs(s_prun->ms());
    const std::string status = StrStatus();
    auto dx = [&](const std::string& s, float size) { return DxTextUi(*pfont, nullptr, s, size / 51.2f); };
    const float xr = std::min(XRight(), 2000.0f) - 14.0f, y0 = 12.0f;
    const float sizeTime = 18.0f, sizeSmall = 9.0f;
    const float w = std::max({dx(time, sizeTime), dx(cat, sizeSmall), status.empty() ? 0.0f : dx(status, sizeSmall)}) + 16.0f;
    const float h = status.empty() ? 38.0f : 50.0f;
    g_hud.Begin();
    g_hud.FillScreenRect(xr - w, y0, xr, y0 + h, glm::vec4(0, 0, 0, 80), c_depth / 16777216.0f - 1e-4f);
    auto line = [&](const std::string& s, float y, float size, glm::vec4 off) {
        const float x = xr - 8.0f - dx(s, size);
        g_hud.DrawTextBox(*pfont, nullptr, s, x - 320.0f, (y - 224.0f) * 1.1f, size, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0, off, glm::vec4(1.0f),
                          glm::vec4(0.0f), c_depth + 100.0f, false);
    };
    const bool fDone = !s_prun->running() && s_prun->state() != Run::State::Idle;
    line(cat, y0 + 4.0f, sizeSmall, glm::vec4(90, 90, 90, 0));
    line(time, y0 + 14.0f, sizeTime, fDone ? glm::vec4(128, 100, 0, 0) : glm::vec4(128, 128, 128, 0));
    if (!status.empty()) line(status, y0 + 36.0f, sizeSmall, glm::vec4(90, 90, 90, 0));
    g_hud.Flush(width, height);
}
