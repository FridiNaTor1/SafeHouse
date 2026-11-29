// The loading screen: LoadingScreen_Begin 0x78410, the thread 0x79d00, its frame 0x78e40, LoadingScreen_End 0x78798.
#include <atomic>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>

#include "../game/render2d.h"
#include "../ape/apefs.h"
#include "../ape/core.h"
#include "../ape/headless.h"
#include "../ape/tune.h"
#include "game.h"
#include "gui.h"

namespace game {

namespace {
ape::TuneRef s_enable("Game.LoadingScreen.Enable");
ape::TuneRef s_zoomScale("Game.LoadingScreen.ZoomScale");
ape::TuneRef s_zoomSpeed("Game.LoadingScreen.ZoomSpeed");

std::thread g_thread;
std::atomic<bool> g_running{false};   // DAT_00d32994
int g_iconW = 0, g_iconH = 0;
std::vector<uint8_t> g_iconRgba;       // MEM:LoadingScreenIcon.tga (the executable's; the installer's data/mem/)
r2d::TextureId g_icon = 0;

void drawFrame(double start) {
    static const uint8_t black[4] = {0, 0, 0, 255};
    r2d::SetSpaceScale(1, 1);
    r2d::BeginFrame();
    r2d::Clear(black);
    LoadingScreen_DrawIcon(ape::Clock_Seconds() - start);
    // --loading-screenshot: the loading screen's first frame (checks)
    static bool shot = false;
    if (!shot && !ape::Config().loadingScreenshot.empty()) {
        shot = true;
        int w = 0, h = 0;
        std::string rgb;
        if (r2d::ReadPixels(&w, &h, &rgb)) ape::WriteImage(ape::Config().loadingScreenshot, w, h, rgb);   // (.png or PPM)
    }
    r2d::Present();
}

void threadMain(double start) {
    r2d::MakeCurrent(true);
    if (!g_icon && !g_iconRgba.empty()) g_icon = r2d::CreateTexture(g_iconW, g_iconH, g_iconRgba.data());
    while (g_running.load()) {
        const auto next = std::chrono::steady_clock::now() + std::chrono::microseconds(16667);
        drawFrame(start);
        std::this_thread::sleep_until(next);   // (vsync paces it too)
    }
    r2d::MakeCurrent(false);
}
} // namespace

bool LoadingScreen_HasIcon() { return s_enable->b && g_icon != 0; }

// FUN_00078e40 uses the same icon over the title's black screen and the level-change hint page.
// The quad's nominal dimensions already include the original's 0.24 projection scale.
void LoadingScreen_DrawIcon(double elapsed) {
    if (!g_icon) return;
    static const uint8_t white[4] = {255, 255, 255, 255};
    const float speed = s_zoomSpeed->f > 0 ? s_zoomSpeed->f : 0.6f;
    const double phase = std::fmod(elapsed, double(speed)) / speed;
    const float scale = float((1.0 - std::sin(phase * 3.1415927)) * (1.0 - s_zoomScale->f) + s_zoomScale->f);
    r2d::DrawQuad(g_icon, 640.0f, 340.0f, float(g_iconW) * scale, float(g_iconH) * scale, white);
}

void LoadingScreen_Begin(bool withIcon) {
    ape::TraceCall("LoadingScreen_Begin", "%d", withIcon ? 1 : 0);
    if (!s_enable->b || g_running.load()) return;
    if (withIcon && g_iconRgba.empty()) {
        if (auto f = ape::Fs().Open("MEM:LoadingScreenIcon.tga", "rb"))
            gui::DecodeTga(f->Data().data(), f->Size(), &g_iconW, &g_iconH, g_iconRgba);
        else
            ape::Log("no data/mem/LoadingScreenIcon.tga in the install (reinstall to get the loading-screen icon)");
    }
    g_running = true;
    g_thread = std::thread(threadMain, ape::Clock_Seconds());
}

void LoadingScreen_End() {
    ape::TraceCall("LoadingScreen_End");
    if (!g_running.load()) return;
    g_running = false;
    if (g_thread.joinable()) g_thread.join();
    r2d::MakeCurrent(true);   // the main loop draws from here on
}

bool LoadingScreen_Active() { return g_running.load(); }

} // namespace game
