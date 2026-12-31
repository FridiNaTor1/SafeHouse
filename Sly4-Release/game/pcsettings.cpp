// The PC settings and the shared More Settings page. See pcsettings.h.
#include "pcsettings.h"
#include "game.h"

#include "platform.h"
#include "sly4_settings.h"

#include "agl/agl.h"
#include "agl/headless.h"
#include "audio/audio_out.h"
#include "monitor_select.h"
#include "mouse_input.h"
#include "system_locale.h"

#if SLY4_HACKPACK_GUEST
#include "hackpack-engine/game/display.h"
#include "hackpack-engine/game/qol.h"
#include "hackpack-engine/game/sparkrunner.h"
#endif

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace cane::sly4::pc {
namespace {

settings::Sly4Settings g_settings = settings::sly4Defaults();
std::array<int, 16> g_pad = [] {
    std::array<int, 16> a{};
    for (size_t i = 0; i < a.size(); ++i) a[i] = g_settings.system.gamepadBindings[i];
    return a;
}();
GameApp* g_app = nullptr;
GLFWwindow* g_window = nullptr;
bool g_hidden = false;

// Sly 4's string tables (the US disc: GUI/Strings_English / French / SpanishLtm / PortugueseBr.str) and the texts'
// columns of the shared page (qol.cpp: English, French, Italian, German, Spanish, Dutch, Portuguese ...)
struct Lang {
    const char* table;
    const char* code;    // the system locale's language
    const char* label;   // in its own language
    int column;
    int retail;          // the original's language index (FUN_0046e8bc: the row of its table at 0xae6f1c)
};
constexpr Lang kLanguages[] = {
    {"English", "en", "English", 0, 0}, {"French", "fr", "Français", 1, 1}, {"SpanishLtm", "es", "Español", 4, 4},
    {"PortugueseBr", "pt", "Português", 6, 17},
};

const Lang* bySetting(const std::string& setting) {
    std::string want;
    for (char c : setting)
        if (std::isalnum(static_cast<unsigned char>(c))) want += char(std::tolower(static_cast<unsigned char>(c)));
    // (the launcher's and the Hackpack's names for the same tables)
    if (want == "spanish" || want == "spanishlatinamerica" || want == "latamspanish") want = "spanishltm";
    if (want == "portuguese" || want == "portuguesebrazil" || want == "brazilianportuguese") want = "portuguesebr";
    for (const Lang& l : kLanguages) {
        std::string name;
        for (const char* p = l.table; *p; ++p) name += char(std::tolower(static_cast<unsigned char>(*p)));
        if (want == name) return &l;
    }
    return nullptr;
}
const Lang& current() {
    if (const Lang* l = bySetting(g_settings.game.language)) return *l;
    for (const std::string& locale : cane::systemLocales())
        for (const Lang& l : kLanguages)
            if (locale.rfind(l.code, 0) == 0) return l;
    return kLanguages[0];
}

#if SLY4_HACKPACK_GUEST
// the frame's mouse in the GUI's space (the picture's 1280 x 720), its clicks as edges; the GUI's menus read it
ape::MouseState g_mouse;
ape::MouseState guiMouse() { return g_mouse; }
#endif

}  // namespace

void Load() {
    settings::loadSly4(cane::userDirectory(), g_settings);
    for (size_t i = 0; i < g_pad.size(); ++i) g_pad[i] = g_settings.system.gamepadBindings[i];
}

int Renderer() { return std::clamp(g_settings.system.renderer, 0, 2); }
std::string Language() { return g_settings.game.language; }
std::string OutputDevice() { return g_settings.game.outputDevice; }
const std::array<int, 16>& GamepadBindings() { return g_pad; }
std::string StringTable(const std::string& setting) {
    const Lang* l = bySetting(setting);
    return l ? l->table : current().table;
}
int TextColumn() { return current().column; }
int RetailLanguage(const std::string& table) {
    const Lang* l = bySetting(table);
    return l ? l->retail : 0;
}

const std::string* Kept(const char* section, const char* key) { return g_settings.unknown.find(section, key); }

void Apply(GLFWwindow* window, bool hidden) {
    g_window = window, g_hidden = hidden;
#if SLY4_HACKPACK_GUEST
    namespace display = game::display;
    display::SetWindowHost([] { return g_window; }, hidden);
    const auto& sy = g_settings.system;
    display::Options o;
    o.windowMode = sy.windowMode, o.monitor = cane::monitor::load(sy.monitor), o.vsync = sy.vsyncEnabled != 0, o.frameRate = sy.frameRate;
    o.aspectMode = sy.aspectMode, o.hudPlacement = g_settings.hudPlacement;
    display::Load(o);
    display::Apply(window);
    agl::SetDisplayOptions(display::AglOptions(g_settings));
    const std::string* edge = g_settings.unknown.find("Graphics", "Edge Smoothing");
    agl::SetDefaultAntiAlias(edge ? agl::AntiAliasFromName(*edge) : agl::AntiAlias::Morphological);
    agl::Debug().lod0 = settings::hackpackLod0(g_settings) || std::getenv("BENTLEY_AGL_LOD0");
    if (const std::string* tilt = g_settings.unknown.find("Spark Runner", "Tilt Input")) game::sr::SetTiltMode(*tilt);
#endif
    if (hidden) agl::SetSwapInterval(0);   // (a hidden window has no vsync: main.cpp paces it to 60 Hz)
}

void Pace() {
#if SLY4_HACKPACK_GUEST
    if (!g_hidden) game::display::Pace();
#endif
}

ape::display::Size Picture(int w, int h) {
#if SLY4_HACKPACK_GUEST
    return game::display::PictureSize(w, h);
#else
    return {w, h};
#endif
}

float HudAspect(float aspect) {
#if SLY4_HACKPACK_GUEST
    return game::display::HudAspect(aspect);
#else
    return aspect;
#endif
}

void Install(GameApp& app) {
    g_app = &app;
#if SLY4_HACKPACK_GUEST
    game::qol::Host h;
    h.window = [] { return g_window; };
    h.userDir = [] { return cane::utf8(cane::userDirectory()); };
    h.loadSettings = [](const std::string& dir, settings::Sly2Settings& out) { settings::loadSly4(cane::path(dir), out); };
    h.saveSettings = [](const std::string& dir, const settings::Sly2Settings& s) {
        g_settings = s;
        for (size_t i = 0; i < g_pad.size(); ++i) g_pad[i] = s.system.gamepadBindings[i];
        return settings::saveSly4(cane::path(dir), s);
    };
    h.language = [] { return TextColumn(); };
    h.play = [](const char* sound) {
        if (g_app) g_app->PlaySound(sound[0] == '.' ? sound + 1 : sound);
    };
    h.pageSounds = [] {
        if (g_app) g_app->PlaySound("PauseMenu_Select");
    };
    // the rows Sly 4 has (notes/PROGRESS.md): not the keyboard page (its keys are fixed in the levels'
    // movement code, game/job.cpp) nor the button icons (the font's PlayStation glyphs only)
    h.offered = [](const char* id) {
        return std::strcmp(id, "PcKeyboard") != 0 && std::strcmp(id, "PcButtonIcons") != 0;
    };
    h.languages = [] {
        std::vector<std::pair<std::string, std::string>> v;
        v.emplace_back("", game::qol::Text(game::qol::Txt::SystemDefault));
        for (const Lang& l : kLanguages) v.emplace_back(l.table, l.label);
        return v;
    };
    h.setLanguage = [](const std::string& setting) {
        g_settings.game.language = setting;
        if (g_app) g_app->SetLanguage(StringTable(setting));
    };
    h.setBindings = [](const int*, const int* pad) { std::copy(pad, pad + 16, g_pad.begin()); };
    h.setOutputDevice = [](const std::string& device) {
        g_settings.game.outputDevice = device;
        ape::audio::SetOutputDevice(device);
    };
    h.padBinding = [](bool* connected) {
        *connected = false;
        for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
            GLFWgamepadstate s;
            if (!glfwJoystickIsGamepad(jid) || !glfwGetGamepadState(jid, &s)) continue;
            *connected = true;
            for (int b = 0; b <= GLFW_GAMEPAD_BUTTON_LAST; ++b)
                if (s.buttons[b] == GLFW_PRESS) return b;
            if (s.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > 0.5f) return 1000;
            if (s.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.5f) return 1001;
        }
        return -1;
    };
    // (Sly 4's Options_Game page: its Subtitles label / switch, Reset Defaults; rows 60 apart, the page's height down to
    // the hidden Language row's 590)
    h.motionRow = true;   // (the tilt row is the motion input of the shake / safe tilt too, game/motion.h)
    h.rowTemplate = "Subtitles";
    h.moreTemplate = "ResetDefaults";
    h.moreStep = 60.0f;
    h.rowSpacing = 60.0f, h.rowsHeight = 9 * 60.0f;   // (the page's own pitch; its rows reach 590: Language)
    game::qol::SetHost(h);
#endif
}

bool MoreOpen() {
#if SLY4_HACKPACK_GUEST
    return game::qol::MorePage_IsOpen();
#else
    return false;
#endif
}

#if SLY4_HACKPACK_GUEST
void SampleMouse(GLFWwindow* w) {
    static bool leftPrev = false, rightPrev = false;
    ape::MouseState& m = g_mouse;
    m.scroll = 0;
    m.moved = m.clicked = m.rightClicked = m.leftHeld = false;
    if (!w || g_hidden) return void(m.inside = false);
    double cx = 0, cy = 0;
    int ww = 0, wh = 0;
    glfwGetCursorPos(w, &cx, &cy);
    glfwGetWindowSize(w, &ww, &wh);
    if (ww <= 0 || wh <= 0) return;
    const auto picture = Picture(ww, wh);
    const auto [x, y, inside] = ape::MapGuiMousePosition(cx, cy, ww, wh, picture.width, picture.height);
    const bool focused = glfwGetWindowAttrib(w, GLFW_FOCUSED) && glfwGetWindowAttrib(w, GLFW_HOVERED);
    m.inside = focused && inside;
    if (m.inside && (x != m.x || y != m.y) && m.x >= 0) m.moved = true;
    m.x = x, m.y = y;
    const bool l = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool r = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    m.leftHeld = focused && l;
    if (m.inside && l && !leftPrev) m.clicked = true;
    if (m.inside && r && !rightPrev) m.rightClicked = true;
    leftPrev = l, rightPrev = r;
}
ape::MouseState (*GuiMouse())() { return &guiMouse; }
#else
void SampleMouse(GLFWwindow*) {}
ape::MouseState (*GuiMouse())() { return nullptr; }
#endif

}  // namespace cane::sly4::pc
