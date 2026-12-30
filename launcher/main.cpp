#include <GLFW/glfw3.h>
#include <glad/glad.h>
#include <imgui/ImGuiFileDialog.h>
#include <imgui/imgui.h>
#include <imgui/imgui_impl_glfw.h>
#include <imgui/imgui_impl_opengl3.h>
#include <imgui/imgui_internal.h>

#include <atomic>
#include <fstream>
#include <map>
#include <deque>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

#include "backend.h"
#if defined(CANE_PRIVATE_PS3_TOOLS)
#include "private_ps3_launcher.h"
#endif
#include "collection/collection.h"
#include "desktop_shortcut.h"
#include "steam.h"
#include "brand.h"
#include "button_prompts.h"
#include "games.h"
#include "gamepad_mappings.h"
#include "gl_context.h"
#include "glfw_platform.h"
#include "monitor_select_glfw.h"
#include "ui/face_buttons.h"
#include "ui/fixtures.h"
#include "ui/game_page.h"
#include "ui/gamepad_nav.h"
#include "ui/install_page.h"
#include "ui/job.h"
#include "ui/osk.h"
#include "ui/settings_page.h"
#include "ui/shadownet_page.h"
#include "ui/shell.h"
#include "ui/touch_scroll.h"
#include "ui/update_dialog.h"
#ifdef CANE_LAUNCHER_EDITOR
#include "editor/editor_page.h"
#include "editor/loc_page.h"
#else
#include "ui/sly3_mod_page.h"
#endif
#include "gpu_choice.h"
#include "startup_log.h"
#include "window_picture.h"
#include "update.h"
#include "launcher_game_sly1.h"
#include "launcher_game_sly2.h"
#include "launcher_game_sly3.h"
#include "launcher_game_sly4.h"
#include "launcher_game_hackpack.h"
#include "launcher_developers.h"
#include "launcher_icon.h"
#if defined(CANE_IOS)
// (platform/ios/glfw_sdl_ios.cpp) the window's safe area insets in the launcher's logical units
extern "C" void cane_glfw_safe_area(GLFWwindow* window, float* left, float* top, float* right, float* bottom);
#endif
#include "launcher_logo.h"
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>
#ifdef _WIN32
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb/stb_image_resize2.h>
#endif

namespace {
namespace ui = cane::ui;
using cane::GameId;
// Embedded game logos (launcher/assets/games), in GameId order.
struct EmbeddedImage {
    const unsigned char* data;
    size_t size;
};
const EmbeddedImage cane_game_logos[] = {{cane_game_sly1, sizeof(cane_game_sly1)},
                                         {cane_game_sly2, sizeof(cane_game_sly2)},
                                         {cane_game_sly3, sizeof(cane_game_sly3)},
                                         {cane_game_sly4, sizeof(cane_game_sly4)},
                                         {cane_game_hackpack, sizeof(cane_game_hackpack)}};
static_assert(std::size(cane_game_logos) == cane::kGameCount);
// The developers' pictures (launcher_developers.h, cmake/developers.cmake): each developer's picture, then its silhouette.
static_assert(std::size(cane_developer_pictures) == 2 * std::size(cane::credits::kDevelopers));
std::string fixtureIso(int index) { return cane::utf8(ui::fixtures::isos()[static_cast<size_t>(index)].path); }
struct Texture {
    GLuint id = 0;
    int width = 0, height = 0;
    // Logos are drawn far below their source size, so they get mipmaps.
    Texture(const unsigned char* data, size_t size, const char* what) {
        auto pixels = stbi_load_from_memory(data, static_cast<int>(size), &width, &height, nullptr, 4);
        if (!pixels) throw std::runtime_error(std::string("Cannot load launcher ") + what);
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glGenerateMipmap(GL_TEXTURE_2D);
        stbi_image_free(pixels);
    }
    Texture(const Texture&) = delete;
    ~Texture() {
        if (id) glDeleteTextures(1, &id);
    }
    ImTextureID imgui() const { return reinterpret_cast<ImTextureID>(static_cast<intptr_t>(id)); }
    float aspect() const { return static_cast<float>(width) / static_cast<float>(height); }
};
void windowIcon(GLFWwindow* window) {
    // Wayland delegates window/taskbar icons to the installed desktop entry.
    if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND || glfwGetPlatform() == GLFW_PLATFORM_COCOA) return;
    GLFWimage icon{};
    icon.pixels = stbi_load_from_memory(cane_icon, sizeof(cane_icon), &icon.width, &icon.height, nullptr, 4);
    if (!icon.pixels) throw std::runtime_error("Cannot load launcher icon");
    glfwSetWindowIcon(window, 1, &icon);
    stbi_image_free(icon.pixels);
}
void screenshot(int w, int h, const cane::fs::path& file) {
    std::vector<unsigned char> pixels(static_cast<size_t>(w) * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
    stbi_flip_vertically_on_write(true);
    if (!stbi_write_png(cane::utf8(file).c_str(), w, h, 4, pixels.data(), w * 4))
        throw std::runtime_error("Could not save screenshot");
}
// Layout of the screenshot frame for scripts/check-launcher-screenshots.py:
// labelled rectangles, the focused item and the prompt family.
void dumpLayout(const cane::fs::path& file, const ImRect& focus, const ui::Shell& shell) {
    auto entries = cane::json::array();
    for (const auto& e : ui::layoutEntries())
        entries.push_back({{"label", e.label}, {"x", e.rect.Min.x}, {"y", e.rect.Min.y}, {"w", e.rect.GetWidth()}, {"h", e.rect.GetHeight()}});
    static constexpr const char* views[] = {"game", "install", "settings", "about", "editor", "localisation", "mods", "shadownet"};
    static_assert(std::size(views) == static_cast<size_t>(ui::View::ShadowNet) + 1);
    cane::json out{{"entries", entries},
                   {"family", cane::input::familyId(cane::input::tracker().family())},
                   {"atlas", cane::input::promptAtlas().uploaded()},
                   {"game", cane::game(shell.game).key},
                   {"view", views[static_cast<int>(shell.view)]},
                   {"focus", nullptr}};
    if (focus.GetWidth() > 0) out["focus"] = {{"x", focus.Min.x}, {"y", focus.Min.y}, {"w", focus.GetWidth()}, {"h", focus.GetHeight()}};
    cane::writeJson(file, out);
}
// The keyboard/pad focus rectangle, when the focus ring is showing.
ImRect focusRect() {
    ImGuiContext& g = *GImGui;
    if (!g.NavWindow || !g.NavId || g.NavDisableHighlight) return {};
    return ImGui::WindowRectRelToAbs(g.NavWindow, g.NavWindow->NavRectRel[g.NavLayer]);
}
// Offscreen target for fixture screenshots: exact pixel size, no visible window.
struct Offscreen {
    GLuint fbo = 0, color = 0;
    Offscreen(int w, int h) {
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Cannot create the screenshot framebuffer");
    }
    ~Offscreen() {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &color);
    }
};
std::string activityText(const std::string& label, const std::string& stage, float progress) {
    if (label.empty()) return {};
    if (label.rfind("Playing ", 0) == 0) return cane::trf("Playing %s", label.substr(8).c_str());
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "%s · %s · %.0f%%", cane::tr(label).c_str(), stage.empty() ? cane::tr("Starting") : ui::stageLabel(stage).c_str(),
                  progress * 100);
    return buffer;
}

// Replays --nav presses: frame 8 + 4i presses token i, the next frame releases it.
// "a" and "b" are confirm and back, so they press the physical button the
// prompt family uses (east and south for Nintendo). Runs between
// FaceButtonSwap::begin() and end(), where ImGui sees physical positions.
// ShadowNet: the games started from here read the session from this folder (shadownet/shadownet.h sessionDir); a
// game started on its own has none and asks the player to sign in through the launcher.
void setShadowNetEnvironment(const cane::fs::path& dir) {
#ifdef _WIN32
    _wputenv_s(L"SAFEHOUSE_SHADOWNET_DIR", dir.wstring().c_str());
#else
    setenv(shadownet::kDirEnv, dir.c_str(), 1);
#endif
}
void replayNav(const ui::fixtures::Options& options, int frame, cane::launcher::PadEdges& pad) {
    auto& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    const bool keyboard = !cane::input::tracker().lastWasGamepad();
    const int step = frame - 8;
    if (step < 0 || step / 4 >= static_cast<int>(options.nav.size()) || step % 4 > 1) return;
    const bool down = step % 4 == 0;
    const std::string& token = options.nav[static_cast<size_t>(step / 4)];
    static const std::pair<const char*, std::pair<ImGuiKey, ImGuiKey>> keys[] = {
        {"up", {ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow}},       {"down", {ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow}},
        {"left", {ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow}}, {"right", {ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow}},
        {"a", {ImGuiKey_GamepadFaceDown, ImGuiKey_Enter}}};
    const bool swapped = ui::eastConfirms(ui::faceButtonFamily());
    for (const auto& [name, key] : keys)
        if (token == name)
            io.AddKeyEvent(keyboard ? key.second : swapped && token == "a" ? ImGuiKey_GamepadFaceRight : key.first, down);
    // Back is the button ImGui cancels with; GamepadNav also reports east as
    // PadEdges::back.
    if (token == "b" && !keyboard) io.AddKeyEvent(swapped ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight, down);
    if (token == "b" && keyboard) io.AddKeyEvent(ImGuiKey_Escape, down);
    if (token == "pageup") io.AddKeyEvent(ImGuiKey_PageUp, down);
    if (token == "pagedown") io.AddKeyEvent(ImGuiKey_PageDown, down);
    if (!down) return;
    if (token == "b" && !keyboard && !swapped) pad.back = true;
    if (token == "x") pad.x = true;
    if (token == "y") pad.y = true;
    if (token == "lb") pad.lb = true;
    if (token == "rb") pad.rb = true;
    if (token == "lt") pad.lt = true;
    if (token == "rt") pad.rt = true;
    if (token == "start") pad.start = true;
    if (token == "select") pad.select = true;
}
// The drop target and router: main() installs one per window.
std::function<void(std::vector<std::string>)>& dropHandler() {
    static std::function<void(std::vector<std::string>)> handler;
    return handler;
}

// The update the launcher finishes after its window closed (launcher/update.h).
struct PendingUpdate {
    std::optional<cane::update::Plan> plan;
    bool restart = false;
};
PendingUpdate& pendingUpdate() {
    static PendingUpdate pending;
    return pending;
}
// Windows: the helper swaps the files once this process ended. Linux / macOS: the files are swapped here (running
// programs keep their old files open), then the new launcher starts.
void finishUpdate(const cane::LauncherBackend& backend) {
    auto& pending = pendingUpdate();
    if (!pending.plan) return;
    const auto& plan = *pending.plan;
#ifdef _WIN32
    (void)backend;
    try {
        cane::update::launchHelper(plan, pending.restart);
    } catch (const std::exception& e) {
        MessageBoxW(nullptr, cane::path(cane::trf("SafeHouse could not be updated: %s", e.what())).c_str(), L"SafeHouse", MB_OK | MB_ICONWARNING);
    }
#else
    std::ofstream log(plan.staging / "update.log", std::ios::app);
    std::string message;
    bool ok = true;
    try {
        cane::update::apply(plan, [&](const std::string& line) { log << line << std::endl; });
    } catch (const std::exception& e) {
        ok = false;
        message = e.what();
        log << message << std::endl;
    }
    cane::update::writeResult(backend.locations.config, plan, ok, message);
    if (pending.restart) cane::update::startLauncher(plan);
#endif
    pending.plan.reset();
}

// The launcher window's monitor (launcher.json "window_monitor": platform/monitor_select.h's identifier, absent for the
// primary monitor): it opens there again, full screen or in the middle of it (where windows can be placed).
GLFWmonitor* rememberedMonitor(const cane::LauncherBackend& backend) {
    const auto it = backend.config.find("window_monitor");
    return cane::monitor::chosen(it != backend.config.end() && it->is_string() ? it->get<std::string>() : std::string());
}
void rememberMonitor(cane::LauncherBackend& backend, GLFWwindow* window) {
    GLFWmonitor* monitor = cane::monitor::holding(window);   // (null: unknown, Wayland's windows: the last one kept)
    if (!monitor) return;
    const cane::monitor::Connected c = cane::monitor::connected();
    const int index = cane::monitor::indexOfHandle(c, monitor);
    if (index < 0) return;
    const std::string id = c.list[size_t(index)].primary ? std::string() : cane::monitor::idOf(c.list, index);
    if (id == backend.config.value("window_monitor", std::string())) return;
    if (id.empty()) backend.config.erase("window_monitor");
    else backend.config["window_monitor"] = id;
    try { backend.saveConfig(); } catch (...) {}
}

// Both launcher windows rely on these backends from the very first NewFrame.
// On Windows the ImGui GL loader can fail even when GLAD initialized successfully.
void initLauncherGui(GLFWwindow* window) {
#if defined(CANE_ANDROID) || defined(CANE_IOS)
    constexpr auto glsl = "#version 300 es";
#else
    constexpr auto glsl = "#version 330";
#endif
    const bool ready = ImGui_ImplGlfw_InitForOpenGL(window, true);
    if (ready && ImGui_ImplOpenGL3_Init(glsl)) return;
    if (ready) ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    throw std::runtime_error(ready ? "Cannot initialize OpenGL for the SafeHouse interface."
                                   : "Cannot initialize window input for the SafeHouse interface.");
}

// `safehouse --collection` without the imported menu (there is no Collection style then): the SafeHouse launcher opens
// instead, on the rows that import it.
bool collectionMissing = false;
void replayPointer(const ui::fixtures::Options& options, int frame);
int desktop(cane::LauncherBackend& backend, const ui::fixtures::Options* fixture, const cane::fs::path& screenshotPath) {
    glfwSetErrorCallback([](int code, const char* message) {
        std::cerr << "GLFW " << code << ": " << message << '\n';
        cane::startup::note("GLFW error %d: %s", code, message);
    });
    cane::startup::step("starting the window system");
    if (!cane::initGlfw()) throw std::runtime_error("Cannot initialize desktop display");
    cane::input::installJoystickCallback();
    cane::input::applyBundledMappings();
    cane::input::tracker().forceFromEnv();
    cane::gl::ApplyNativeWindowHints(3, 3);
    glfwWindowHintString(GLFW_X11_CLASS_NAME, cane::brand::wmClass);
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, cane::brand::appId);
    if (fixture) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    const int width0 = fixture ? fixture->width : 1280, height0 = fixture ? fixture->height : 800;
    cane::startup::step("creating the window");
    auto window = glfwCreateWindow(width0, height0, cane::brand::windowTitle, nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        throw std::runtime_error("Cannot create launcher window");
    }
    glfwSetWindowSizeLimits(window, 960, 600, GLFW_DONT_CARE, GLFW_DONT_CARE);
    windowIcon(window);
    cane::startup::step("starting OpenGL");
    glfwMakeContextCurrent(window);
    glfwSwapInterval(fixture ? 0 : 1);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress)))
        throw std::runtime_error("Cannot initialize launcher graphics");
    cane::startup::describeGraphics(window);
    cane::startup::step("loading fonts and pictures");
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr;
    // Ctrl+Tab window switching means nothing in a single-window launcher.
    GImGui->ConfigNavWindowingKeyNext = GImGui->ConfigNavWindowingKeyPrev = 0;
    // The interface scale: the "Launcher size" setting times a factor for big
    // windows (1440p and 4K screens), in quarter steps.
    float userScale = std::clamp(backend.config.value("ui_scale", 1.0f), 1.0f, 1.5f);
    if (fixture && !fixture->live) userScale = 1.0f;
    const auto windowScale = [](int w, int h) {
        const float fit = std::min(static_cast<float>(w) / 1280.0f, static_cast<float>(h) / 800.0f);
        return std::clamp(std::floor(fit * 4.0f) / 4.0f, 1.0f, 2.0f);
    };
    float scale = std::clamp(userScale * windowScale(width0, height0), 1.0f, 3.0f);
    ui::loadFonts(scale);
    ui::applyStyle(scale);
    initLauncherGui(window);
    cane::launcher::GamepadNav nav;
    nav.init(window);
    ui::FaceButtonSwap faceSwap;
    cane::input::promptAtlas().upload();
    Texture logo(cane_logo, sizeof(cane_logo), "logo");
    Texture icon(cane_icon, sizeof(cane_icon), "icon");
    ui::images().logo = logo.imgui();
    ui::images().logoAspect = logo.aspect();
    ui::images().icon = icon.imgui();
    std::vector<std::unique_ptr<Texture>> gameLogos;
    for (int i = 0; i < cane::kGameCount; ++i) {
        gameLogos.push_back(std::make_unique<Texture>(cane_game_logos[i].data, cane_game_logos[i].size, "game logo"));
        ui::images().games[i] = {gameLogos.back()->imgui(), gameLogos.back()->aspect()};
    }
    // The trophies' pictures (ui/trophies_view.h): read on first use, kept for the run.
    std::map<std::string, std::unique_ptr<Texture>> trophyIcons;
    ui::trophyIconLoader() = [&trophyIcons](const std::string& file) -> ImTextureID {
        auto it = trophyIcons.find(file);
        if (it == trophyIcons.end()) {
            std::unique_ptr<Texture> t;
            std::string bytes;
            if (file.rfind("sheet:", 0) == 0) {   // (Sly 1, 2 and 3: the set that comes with the launcher)
                const cane::trophies::Set set = cane::trophies::SetOf(file.substr(6));
                bytes.assign(reinterpret_cast<const char*>(set.sheet), set.sheetSize);
            } else {
                std::ifstream in(cane::path(file), std::ios::binary);
                bytes.assign(std::istreambuf_iterator<char>(in), {});
            }
            try {
                if (!bytes.empty() && bytes.size() < (8u << 20))
                    t = std::make_unique<Texture>(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), "trophy icon");
            } catch (const std::exception&) {
            }
            it = trophyIcons.emplace(file, std::move(t)).first;
        }
        return it->second ? it->second->imgui() : nullptr;
    };
    // The developers' pictures (the About page; without their silhouettes).
    std::vector<std::unique_ptr<Texture>> developerPictures;
    ui::images().developers.clear();
    for (size_t i = 0; i < std::size(cane::credits::kDevelopers); ++i) {
        developerPictures.push_back(std::make_unique<Texture>(cane_developer_pictures[i * 2].data, cane_developer_pictures[i * 2].size, "developer picture"));
        ui::images().developers.push_back(developerPictures.back()->imgui());
    }

    cane::startup::step("preparing the pages");
    // Declared before the job so its worker is joined before these go away.
    ui::SessionLog sessionLog(backend.locations.logs);
    std::atomic<bool> logging{backend.loggingEnabled()};
    ui::Job job;
    job.sessionLog = &sessionLog;
    job.logging = &logging;
    ui::Shell shell;
    shell.game = fixture && fixture->game ? *fixture->game : backend.lastGame();
    if (!(fixture && fixture->game) && !cane::listed(shell.game)) shell.game = GameId::Sly1;
    ui::GamePage page(backend, job);
    ui::InstallPage install(backend, job);
    ui::SettingsPage settings(backend, job, window);
    // ShadowNet (ui/shadownet_page.h): the games this launcher starts find the session through SAFEHOUSE_SHADOWNET_DIR
    ui::ShadowNetPage shadownetPage(backend);
    if (!fixture || fixture->live) setShadowNetEnvironment(shadownetPage.sessionDir());
    ui::UpdateUi updates(backend);
    settings.updates = &updates;
    // Settings > Launcher > Start the Collection Style Launcher: it opens, this window closes (games quit back to it).
    settings.collectionProfile = fixture && !fixture->live ? cane::path(fixture->collectionPs3) : backend.locations.user;
    settings.startCollection = [&] {
        cane::collection::setEnv(cane::collection::kLauncherEnv, nullptr);
        if (cane::collection::spawnDetached(cane::steam::launcherProgram(), {"--collection"})) glfwSetWindowShouldClose(window, true);
        else shell.toast(cane::tr("Could not start the Collection Style Launcher."), false);
    };
    // The rail's Quit (desktops, ui/shell.h kQuitEntry): closes the launcher as the window's close button does; asks
    // first while a game or task started here runs (quitting stops it).
    shell.onQuit = [&] {
        if (job.busy) shell.askQuit();
        else if (!fixture) glfwSetWindowShouldClose(window, true);
    };
    bool showLogs = backend.config.value("show_logs", false);
    float pendingScale = 0;
    settings.showLogs = &showLogs;
    settings.setScale = [&](float next) { pendingScale = next; };
    settings.logging = [&] { return logging.load(); };
    settings.logError = [&] { return sessionLog.error(); };
    settings.setLogging = [&](bool enabled) {
        logging = enabled;
        try {
            backend.setLoggingEnabled(enabled);
        } catch (const std::exception& e) {
            shell.toast(e.what(), false);
        }
    };
    auto openInstall = [&](GameId game, std::string iso = {}, bool addRegion = false) {
        if (game != shell.game || shell.view != ui::View::Game) shell.selectGame(game);
        install.open(game, std::move(iso), addRegion);
        shell.open(ui::View::Install);
    };
    page.openInstall = [&](GameId game) { openInstall(game); };
#ifdef CANE_LAUNCHER_EDITOR
    ui::EditorPage editorPage(backend);
    // A separate instance keeps pending file selections and imports bound to the right game.
    ui::EditorPage sly3Mods(backend, ui::EditorPage::Mode::Sly3Mods);
    sly3Mods.playLevel = [&](ui::modsdk::LevelLaunch selected) {
        page.playSly3Mod([&backend, selected = std::move(selected)](const auto& cancel, const auto& log) {
            ui::modsdk::playLevel(backend, selected, cancel, log);
        });
    };
    sly3Mods.playSea = [&](ui::modsdk::SeaLaunch selected) {
        page.playSly3Mod([&backend, selected = std::move(selected)](const auto& cancel, const auto& log) {
            ui::modsdk::playSea(backend, selected, cancel, log);
        });
    };
    page.openSly3Mods = [&] {
        sly3Mods.open();
        shell.open(ui::View::Mods);
    };
    page.openEditor = [&] {
        editorPage.open();
        shell.open(ui::View::Editor);
    };
    ui::LocalisationPage locPage(backend);
    page.openLocalisation = [&] {
        locPage.open();
        shell.open(ui::View::Localisation);
    };
#else
    ui::Sly3ModPage sly3Mods(backend, job, shell, fixture && !fixture->live);
    page.openSly3Mods = [&] {
        sly3Mods.open();
        shell.open(ui::View::Mods);
    };
#endif
#ifdef CANE_BUNDLED_JETPACK
    // First present the library, then offer the sample once per profile when the installer is idle.
    bool offerJetpack = !fixture;
#endif
    // "Re-extract" with the remembered disc image: the install page, already installing.
    page.reextract = [&](GameId game, std::string iso) {
        openInstall(game, std::move(iso));
        install.installNow();
    };
    settings.installRegion = [&](GameId game) { openInstall(game, {}, true); };
    page.addRegion = [&](GameId game) { openInstall(game, {}, true); };
    install.onBack = [&] {
        shell.open(ui::View::Game);
    };
    install.onRoute = [&](GameId game, std::string iso) { openInstall(game, std::move(iso)); };
    install.onStarted = [&](GameId game) { page.installingGame = static_cast<int>(game); };
    install.onChangeLocation = [&] {
        shell.open(ui::View::Settings);
        settings.selectCategory("games");
    };
    // Drop and file-dialog imports use the same review, grant and install path.
    dropHandler() = [&](std::vector<std::string> files) {
        if (files.empty()) return;
        if (job.busy || page.pickingSave() || !GImGui->OpenPopupStack.empty()
#ifdef CANE_LAUNCHER_EDITOR
            || sly3Mods.importing() || editorPage.importing()
#endif
        ) {
            shell.toast(cane::tr("Wait for the current task to finish first."), false);
            return;
        }
#ifdef CANE_LAUNCHER_EDITOR
        auto mod=[](const auto& file) {
            return cane::mods::archive_detail::asciiLower(cane::utf8(cane::path(file).extension()))==".sly3mod";
        };
        if (std::any_of(files.begin(),files.end(),mod)) {
            if (files.size()>16 || !std::all_of(files.begin(),files.end(),mod)) {
                shell.toast(ui::EditorPage::dropHint(),false);
                return;
            }
            if (shell.game!=GameId::Sly3) shell.selectGame(GameId::Sly3);
            page.openSly3Mods();
            sly3Mods.queueDrops(std::move(files));
            return;
        }
#endif
        const auto& file=files.front();
        if (shell.view == ui::View::Game && files.size() == 1 && page.dropSave(shell.game, file)) return;
        // (the install page shows the region and any problem with the image)
        const auto check = cane::checkDisc(cane::path(file));
        if (check.game && cane::installable(*check.game) && check.status != cane::DiscCheck::Status::NotSupportedYet) {
            openInstall(*check.game, file);
            return;
        }
        shell.toast(check.message.empty() ? std::string(cane::tr("That disc image cannot be installed.")) : check.message, false);
    };
    glfwSetDropCallback(window, [](GLFWwindow*, int count, const char** paths) {
        if (count>0 && dropHandler()) dropHandler()(std::vector<std::string>(paths,paths+count));
    });

    cane::startup::step("placing the window");
    std::unique_ptr<Offscreen> offscreen;
    if (fixture && fixture->live) {
        // --live: the screens read the (private, XDG) profile as it is; only the screen and the nav are scripted.
        offscreen = std::make_unique<Offscreen>(fixture->width, fixture->height);
        const auto& s = fixture->screen;
        if (s == "game" && !fixture->dropMods.empty()) dropHandler()(fixture->dropMods);
        else if (s == "install") openInstall(shell.game, fixture->iso);
        else if (s == "install-region") openInstall(shell.game, fixture->iso, true);
        else if (s == "reextract") page.showReextract(shell.game);
        else if (s == "desktop-shortcut") page.showDesktopShortcut(shell.game, false);
        else if (s == "editor" && page.openEditor) page.openEditor();
        else if (s == "mods" && page.openSly3Mods) {
            if (!fixture->dropMods.empty()) dropHandler()(fixture->dropMods);
            else page.openSly3Mods();
        }
        else if (s == "localisation" && page.openLocalisation) page.openLocalisation();
        else if (s.rfind("settings", 0) == 0) {
            shell.open(ui::View::Settings);
            if (auto colon = s.find(':'); colon != std::string::npos) settings.selectCategory(s.substr(colon + 1));
        } else if (s == "shadownet") shell.open(ui::View::ShadowNet);
        ui::layoutRecording() = !fixture->layoutPath.empty();
    } else if (fixture) {
        offscreen = std::make_unique<Offscreen>(fixture->width, fixture->height);
        std::array<ui::GameStatus, cane::kGameCount> statuses{};
        statuses[0] = {fixture->installed, true, false, fixture->installed ? fixtureIso(0) : std::string{}};
        statuses[1] = {fixture->sly2Installed, fixture->sly2Runtime, false, fixture->sly2Installed ? fixtureIso(1) : std::string{}};
        auto& sly3 = statuses[static_cast<size_t>(GameId::Sly3)];
        sly3.region = fixture->sly3Region;
        sly3.assets = sly3.runtime = !sly3.region.empty();
        page.useFixture(statuses);
        if (fixture->vr == "ready") page.useVrFixture(cane::vrprobe::State::Ready, "SteamVR/OpenXR", "Valve Index");
        else if (fixture->vr == "steamvr") page.useVrFixture(cane::vrprobe::State::SteamVrIdle, "SteamVR", "");
        install.useFixture(shell.game == GameId::Sly1 ? fixture->installed : fixture->sly2Installed);
        settings.useFixture();
        const auto& s = fixture->screen;
        if (s == "install") openInstall(shell.game);
        else if (s == "install-progress") {
            // A fake installation in progress (no worker thread).
            openInstall(shell.game);
            install.showProgressFixture();
            page.installingGame = static_cast<int>(shell.game);
            job.busy = true;
            job.label = "Installation";
            const bool sly2 = shell.game == GameId::Sly2;
            job.stage = sly2 ? "convert" : "levels";
            job.item = sly2 ? "Music/29 Wine Cellar.vpk" : "Mz. Ruby's Swamp";
            job.progress = 0.42f;
            for (const char* line : {"Checking your disc", sly2 ? "Disc verified: Sly 2: Band of Thieves (USA)"
                                                                : "Disc verified: Sly Cooper and the Thievius Raccoonus (USA)",
                                     sly2 ? "Converting the game files (812 of 1903)" : "Preparing worlds (14 of 33)"})
                job.lines.push_back(line);
        } else if (s == "progress-page") {
            page.installingGame = static_cast<int>(shell.game);
            job.busy = true;
            job.label = "Installation";
            job.stage = "copy";
            job.progress = 0.42f;
        } else if (s.rfind("about", 0) == 0) {  // "about" or "about:<section id>" (launcher/credits.h): scrolled there
            shell.open(ui::View::About);
            if (auto colon = s.find(':'); colon != std::string::npos) ui::aboutScrollTarget() = s.substr(colon + 1);
        }
        else if (s == "speedrun") page.showSpeedrun(shell.game);
        else if (s == "crash")   // (the dialog after a game crashed: the message as the launcher makes it, process.h)
            page.showCrash(shell.game, "Sly2-Release crashed: access violation (reading 0x0) (0xC0000005) at Sly2-Release.exe+0x1a2b3c, thread 4242 (main) "
                                       "(Sly2-Release.exe, exit 0xC0000005, access violation)", true);
        else if (s == "editor" && page.openEditor) page.openEditor();
        else if (s == "mods" && page.openSly3Mods) page.openSly3Mods();
        else if (s == "localisation" && page.openLocalisation) page.openLocalisation();
        else if (s == "quit-confirm") shell.askQuit();
        else if (s.rfind("shadownet", 0) == 0) {   // "shadownet[:signin|register|...]" (ui/shadownet_page.h fixture)
            const auto colon = s.find(':');
            shadownetPage.fixture(colon == std::string::npos ? std::string() : s.substr(colon + 1));
            shell.open(ui::View::ShadowNet);
        }
        else if (s == "desktop-shortcut") page.showDesktopShortcut(shell.game, false);
        else if (s == "desktop-shortcut-done") page.showDesktopShortcut(shell.game, true);
        else if (s.rfind("settings", 0) == 0) {
            shell.open(ui::View::Settings);
            if (auto colon = s.find(':'); colon != std::string::npos) settings.selectCategory(s.substr(colon + 1));
        }
        ui::layoutRecording() = !fixture->layoutPath.empty();
    } else if (backend.config.value("start_fullscreen", ui::SettingsPage::defaultFullscreen())) {
        // (on the monitor it was on when it last closed: launcher.json "window_monitor", platform/monitor_select.h; the
        // primary one when that is not connected)
        if (GLFWmonitor* monitor = rememberedMonitor(backend))
            if (const GLFWvidmode* mode = glfwGetVideoMode(monitor))
                glfwSetWindowMonitor(window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
    } else if (!backend.config.value("window_monitor", std::string()).empty()) {
        cane::monitor::centreWindowOn(window, rememberedMonitor(backend));   // (not on Wayland: the compositor places it)
    }
    if (collectionMissing) {
        shell.open(ui::View::Settings);
        settings.selectCategory(std::string("launcher"));
        shell.toast(cane::tr("The Collection style needs The Sly Collection's (PS3) own menu. Import it here from your disc."), false);
    }
    if (fixture && fixture->screen.rfind("update", 0) == 0) updates.fixture(fixture->screen);
    else if (!fixture) updates.startup(shell);
    ui::requestFocus();

    cane::startup::step("drawing the first frame");
    int frames = 0, languageGeneration = cane::l10n::generation();
    bool waitingForImport = false;
    cane::WindowPicture picture;
    ui::TouchScroll touchScroll;  // (a finger drags the page it is on)
    bool blockedLastFrame = false, wasBusy = false, windowHidden = false, wasFocused = false;
    std::string lastLabel;
    while (!glfwWindowShouldClose(window)) {
        // While a game runs the launcher redraws a few times a second instead
        // of competing with it for the CPU.
        const bool gameRunning = job.busy && page.playingGame >= 0;
        if (!fixture && (gameRunning || glfwGetWindowAttrib(window, GLFW_ICONIFIED))) glfwWaitEventsTimeout(0.25);
        else glfwPollEvents();
        // The window is away while a game runs and comes back when it quits.
        if (!fixture && !windowHidden && job.busy && page.playingGame >= 0) {
            glfwHideWindow(window);
            windowHidden = true;
        }
        if (windowHidden) {
            job.reap();
            updates.poll(shell, true);
            if (job.busy) {
                lastLabel = job.label;
                continue;
            }
            glfwShowWindow(window);
            glfwFocusWindow(window);
            windowHidden = false;
            // The game's end goes through this frame's finished-job step below, which also clears the page's
            // "playing" mark: left set, the next job of any kind (an install, a verification) hid the window too.
            wasBusy = true;
        }
        if (pendingScale > 0) userScale = pendingScale, pendingScale = 0;
        {
            int ww = width0, wh = height0;
            if (!fixture) glfwGetWindowSize(window, &ww, &wh);
            const float wanted = ww > 0 && wh > 0 ? std::clamp(userScale * windowScale(ww, wh), 1.0f, 3.0f) : scale;
            if (std::fabs(wanted - scale) > 0.01f) scale = wanted, pendingScale = -1;
        }
        // Another launcher language: its letters go into the font atlas.
        if (cane::l10n::generation() != languageGeneration) languageGeneration = cane::l10n::generation(), pendingScale = -1;
        if (pendingScale < 0) {
            pendingScale = 0;
            ui::loadFonts(scale);
            ui::applyStyle(scale);
            ImGui_ImplOpenGL3_DestroyFontsTexture();
            ImGui_ImplOpenGL3_CreateFontsTexture();
        }
        const bool focused = fixture || glfwGetWindowAttrib(window, GLFW_FOCUSED);
        const bool iconified = glfwGetWindowAttrib(window, GLFW_ICONIFIED);
        // Prompts, and which face button confirms, follow the prompt family.
        const auto family = cane::input::promptFamily(settings.promptStyle(), 0);
        ui::faceButtonFamily() = family;
        cane::launcher::setPromptPreferences(settings.promptStyle(), 0);
        // ImGui's own cancel (the back button) leaves the nav-flattened content
        // child or clears the focus. The launcher handles back itself, so the
        // focus is put back below unless a screen moves it.
        ImGuiContext& g = *GImGui;
        const ImGuiID navBefore = g.ActiveId == 0 && g.OpenPopupStack.Size == 0 && g.NavLayer == ImGuiNavLayer_Main ? g.NavId : 0;
        ImGuiWindow* const navWindowBefore = g.NavWindow;
        ImGui_ImplOpenGL3_NewFrame();
        faceSwap.begin(family);
        nav.beforeBackendNewFrame();
        ImGui_ImplGlfw_NewFrame();
        // A hidden screenshot replays only the requested inputs. A connected
        // controller must not change its category, selection or scroll position.
        auto pad = nav.afterBackendNewFrame(!fixture && focused && !iconified && !settings.capturingPad());
        if (fixture) {
            io.DisplaySize = {static_cast<float>(fixture->width), static_cast<float>(fixture->height)};
            io.DisplayFramebufferScale = {1, 1};
            if (!waitingForImport) {
                replayNav(*fixture, frames, pad);
                replayPointer(*fixture, frames);
            }
        }
        ui::liftFinger();
        faceSwap.end();
        ImGui::NewFrame();
        // Back: the button ImGui cancels with (south for Nintendo). Under a
        // swap PadEdges::back is east, which confirms there.
        const bool padBack = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || (pad.back && !ui::eastConfirms(family));
        const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        if ((padBack || escape) && navBefore && navWindowBefore && g.NavId != navBefore)
            ui::setFocus(navBefore, navWindowBefore, !cane::input::tracker().lastWasMouse());
        ui::layoutEntries().clear();
        ui::padScrollAmount() = pad.scrollY;
        job.reap();
        updates.poll(shell);

        // A finished job: report it where the player is.
        const bool busy = job.busy.load();
        if (busy) lastLabel = job.label;
        if (wasBusy && !busy && !fixture) {
            std::string message;
            bool crashed = false, report = false;
            {
                std::lock_guard lock(job.mutex);
                message = job.message;
                crashed = job.crashed;
                report = !job.report.empty();
            }
            const int installed = page.installingGame;
            const int played = page.playingGame;
            page.invalidate();
            install.invalidate();
            if (installed >= 0 && message == "Completed") {
                const GameId id = static_cast<GameId>(installed);
#ifdef CANE_BUNDLED_JETPACK
                if (id == GameId::Sly3 && !fixture) offerJetpack = true;
#endif
                shell.toast(cane::trf("%s is installed.", cane::game(id).title));
                if (shell.view == ui::View::Install && shell.game == id) shell.open(ui::View::Game);
            } else if (message == "Completed" && lastLabel == "Verification")
                shell.toast(cane::tr("All game files are intact."));
            else if (message == "Completed" && lastLabel == "Uninstall")
                shell.toast(cane::tr("Game files removed. Your saves are kept."));
            else if (message == "Completed" && lastLabel.rfind("PS3 HD import", 0) == 0)
                shell.toast(cane::tr("PS3 HD textures installed. They show the next time the game starts."));
            else if (message == "Completed" && lastLabel == ui::SettingsPage::kCollectionImportLabel)
                shell.toast(cane::tr("The Collection menu is imported. The Collection Style Launcher can start now."));
            else if (crashed && played >= 0)
                page.showCrash(static_cast<GameId>(played), message, report);   // (with the log folder: crash_report.h)
            else if (message != "Completed" && message != "Cancelled" && !(shell.view == ui::View::Install && installed >= 0))
                shell.toast(message, false);
            page.installingGame = page.playingGame = -1;
        }
        wasBusy = busy;
        // A downloaded update: the launcher closes and comes back as the new version once no game or task runs.
        if (!fixture && updates.restartNow(busy || gameRunning)) glfwSetWindowShouldClose(window, true);

        // Global controls (pad buttons ImGui does not use, and Escape).
        // Ignored while a text field, popup, dialog or capture owns input.
        const bool inPage = !shell.railFocused();
        if (settings.capturing()) {
            // A binding capture only listens for its cancel: B for a keyboard
            // binding (a controller binding may bind B itself) or Escape.
            if ((padBack && !settings.capturingPad()) || escape) settings.back();
        } else if (!blockedLastFrame) {
            if (shell.view == ui::View::Game || shell.view == ui::View::Install) {
                if (pad.lb) shell.cycleGame(-1);
                if (pad.rb) shell.cycleGame(+1);
            }
            if (shell.view == ui::View::Settings && (pad.lt || pad.rt)) settings.selectCategory(settings.category + (pad.rt ? 1 : -1));
            if (pad.select) showLogs = !showLogs;
            if (padBack || escape) {
                if (showLogs) showLogs = false;
                else if (shell.view == ui::View::Install) {
                    if (!install.back()) shell.open(ui::View::Game);
                } else if (shell.view == ui::View::Editor || shell.view == ui::View::Localisation || shell.view == ui::View::Mods) {
                    shell.open(ui::View::Game);
                } else if (shell.view == ui::View::Settings && settings.back()) {
                } else if (shell.view == ui::View::ShadowNet && shadownetPage.back()) {
                } else if (inPage)
                    shell.focusRail();
            }
            if (pad.start) {
                if (shell.view == ui::View::Game) page.primaryAction(shell.game);
                else if (shell.view == ui::View::Install) install.primaryAction(false);
            }
            if (pad.x && shell.view == ui::View::Install) install.actionX();
        }
        // (Sly 2's "Play in VR": the headset check when its page is shown, and when the window gets the focus back, e.g.
        // after the headset was plugged in; vr_probe.h, in the background)
        const bool focusedNow = !fixture && glfwGetWindowAttrib(window, GLFW_FOCUSED);
        if (shell.view == ui::View::Game && (shell.changed || (focusedNow && !wasFocused))) page.shown(shell.game);
        wasFocused = focusedNow;
        if (shell.changed) {
            if (shell.view == ui::View::Settings) settings.open(shell.game);
            if (shell.view == ui::View::ShadowNet) shadownetPage.open();
            if (shell.view == ui::View::Install && install.game() != shell.game) install.open(shell.game);
            if (!fixture && shell.game != backend.lastGame()) try {
                    backend.setLastGame(shell.game);
                } catch (...) {
                }
            shell.changed = false;
        }

        int width, height;
        if (fixture) width = fixture->width, height = fixture->height;
        else glfwGetWindowSize(window, &width, &height);
        ImVec2 size{static_cast<float>(width), static_cast<float>(height)}, origin{0, 0};
#if defined(CANE_IOS)
        // (iPhone / iPad: the notch / Dynamic Island, the home indicator and rounded corners stay outside the layout;
        // the background colour fills them. The shim counts the launcher's 1280x720 units inside the safe area.)
        if (!fixture) {
            float left = 0, top = 0, right = 0, bottom = 0;
            cane_glfw_safe_area(window, &left, &top, &right, &bottom);
            origin = {std::round(left), std::round(top)};
            size = {std::max(1.0f, std::round(size.x - left - right)), std::max(1.0f, std::round(size.y - top - bottom))};
        }
#endif
        ImGui::SetNextWindowPos(origin);
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::Begin(cane::brand::appName, nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();
        // Page first (it may change the selection), then the rail over it.
        const float railW = ui::Shell::railWidth(size.x);
        const ImVec2 pageSize{size.x - railW, size.y - ui::footerHeight()};
        ImGui::SetCursorPos({railW, 0});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::vec(ui::color::bg));
        if (shell.view == ui::View::Game) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::BeginChild("page", pageSize, ImGuiChildFlags_None, ImGuiWindowFlags_NavFlattened);
            ImGui::PopStyleVar();
            page.draw(shell.game, pageSize);
        } else {
            // Other pages: a centred column at most 1120 px wide.
            const float gutter = std::round(std::clamp(pageSize.x * 0.04f, ui::px(24), ui::px(48)));
            const float column = std::min(pageSize.x - gutter * 2, ui::px(1120));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {std::floor((pageSize.x - column) * 0.5f), ui::px(28)});
            ImGui::BeginChild("page", pageSize, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NavFlattened);
            ImGui::PopStyleVar();
            {
                auto* dl = ImGui::GetWindowDrawList();
                const ImVec2 o = ImGui::GetWindowPos();
                dl->AddRectFilledMultiColor(o, {o.x + pageSize.x, o.y + ui::px(260)}, ui::u32(ui::color::bgTop), ui::u32(ui::color::bgTop),
                                            ui::u32(ui::color::bg), ui::u32(ui::color::bg));
            }
            switch (shell.view) {
            case ui::View::Install: install.draw(false); break;
            case ui::View::Settings: settings.draw(gameRunning || busy); break;
            case ui::View::About: ui::aboutPage(); break;
            case ui::View::ShadowNet: shadownetPage.draw(gameRunning || busy); break;
#ifdef CANE_LAUNCHER_EDITOR
            case ui::View::Editor: editorPage.draw(busy); break;
            case ui::View::Mods: sly3Mods.draw(busy); break;
            case ui::View::Localisation: locPage.draw(); break;
#else
            case ui::View::Mods: sly3Mods.draw(gameRunning || busy); break;
#endif
            default: break;
            }
        }
        ui::padScrollHere();
        const ImGuiWindow* pageWindow = ImGui::GetCurrentWindow();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        // Left from a game page's leftmost control or the settings' categories goes to the rail.
        const bool leftColumn = (shell.view == ui::View::Game && GImGui->NavWindow == pageWindow) || (shell.view == ui::View::Settings && settings.categoriesFocused());
        if (leftColumn && !shell.railFocused() && ui::navLeavesLeft()) shell.focusRail();
        shell.rail(size);
        shell.quitDialog([&] {
            if (!fixture) glfwSetWindowShouldClose(window, true);
        });
        // Log drawer and footer.
        std::string stage, label;
        float progress = 0;
        std::deque<std::string> lines;
        {
            std::lock_guard lock(job.mutex);
            stage = job.stage;
            label = job.label;
            progress = job.progress;
            if (showLogs) lines = job.lines;
        }
        shell.drawer(size, &showLogs, lines, busy);
        using cane::input::Button;
        std::vector<cane::launcher::Hint> hints;
        if (shell.railFocused() && !settings.capturing())
            hints = {{Button::Dpad, 0, N_("Choose")}, {Button::Back, 0, N_("Log")}, {ui::confirmButton(), GLFW_KEY_ENTER, N_("Open")}};
        else {
            switch (shell.view) {
            case ui::View::Game: hints = page.hints(shell.game); break;
            case ui::View::Install:
                hints = {{Button::LB, 0, ""}, {Button::RB, 0, N_("Games")}};
                for (const auto& h : install.hints()) hints.push_back(h);
                break;
            case ui::View::Settings: hints = settings.hints(); break;
            case ui::View::ShadowNet: hints = shadownetPage.hints(); break;
            case ui::View::About:
            case ui::View::Localisation:
            case ui::View::Mods:
            case ui::View::Editor: hints = {{ui::backButton(), GLFW_KEY_ESCAPE, N_("Back")}, {ui::confirmButton(), GLFW_KEY_ENTER, N_("Select")}}; break;
            }
        }
        const std::string captureStatus = shell.view == ui::View::Settings ? settings.captureStatus() : std::string{};
        shell.footer(size, hints, family,
                     !captureStatus.empty() ? captureStatus : busy ? activityText(label, stage, progress) : std::string{},
                     captureStatus.empty() && busy ? progress : -1.0f);
        ImGui::End();
        install.drawDialogs();
        settings.drawDialogs();
        shadownetPage.drawDialogs();
        page.drawDialogs();
        updates.drawDialog(busy || gameRunning);
        cane::launcher::drawOnScreenKeyboard();
        shell.toasts(size);
        // Nothing on the page took the focus (an "In development" page has no
        // controls): give it to the rail.
        if (ui::focusRequested() && ui::focusRequestFrame() >= 0 && g.FrameCount > ui::focusRequestFrame() + 2) {
            ui::focusRequested() = false;
            shell.focusRail();
        } else if (ui::focusRequested() && ui::focusRequestFrame() < 0)
            ui::focusRequestFrame() = g.FrameCount;
        // A capture belongs to the Settings page: leaving it ends it, so keys
        // are never bound unseen and the pad is never left ignored.
        if (shell.view != ui::View::Settings || iconified) settings.cancelCapture();
        const ImRect focus = fixture && !fixture->layoutPath.empty() ? focusRect() : ImRect{};
        blockedLastFrame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || ImGui::IsAnyItemActive() ||
                           cane::launcher::onScreenKeyboardOpen() || settings.capturing();

        touchScroll.update();
        ImGui::Render();
        if (offscreen) glBindFramebuffer(GL_FRAMEBUFFER, offscreen->fbo);
        int fw = width, fh = height;
        if (!fixture) glfwGetFramebufferSize(window, &fw, &fh);
        if (!fixture) picture.bind(fw, fh);
        glViewport(0, 0, fw, fh);
        glClearColor(ui::vec(ui::color::bg).x, ui::vec(ui::color::bg).y, ui::vec(ui::color::bg).z, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!fixture) picture.cleared(window, fw, fh, ui::vec(ui::color::bg).x, ui::vec(ui::color::bg).y, ui::vec(ui::color::bg).z);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        // A live drop fixture should finish at the next user decision, or
        // after the transaction, never by cancelling a large import on exit.
        bool processing = false;
#ifdef CANE_LAUNCHER_EDITOR
        processing = fixture && fixture->live && shell.view == ui::View::Mods && sly3Mods.processingImport();
        if (processing) glfwWaitEventsTimeout(0.01);
#endif
        if (fixture && fixture->live && page.scanningSave()) {
            processing = true;
            glfwWaitEventsTimeout(0.01);
        }
        waitingForImport = processing && !fixture->dropMods.empty();
        if (fixture && !waitingForImport && ++frames >= 10 + 4 * static_cast<int>(fixture->nav.size()) + 2 * static_cast<int>(fixture->pointer.size()) && glfwGetTime() >= fixture->delay && !processing) {
            screenshot(fw, fh, screenshotPath);
            if (!fixture->layoutPath.empty()) dumpLayout(cane::path(fixture->layoutPath), focus, shell);
            glfwSetWindowShouldClose(window, true);
        }
        if (!fixture) picture.show(window);
#ifdef CANE_BUNDLED_JETPACK
        if (offerJetpack && !job.busy && !glfwWindowShouldClose(window)) {
            offerJetpack = false;
            cane::startup::step("offering the example mod");
            sly3Mods.seedInstalledJetpack();
            cane::startup::step("running");
        }
#endif
    }
    dropHandler() = nullptr;
    if (!fixture) rememberMonitor(backend, window);
    if (!fixture)
        if (auto plan = updates.pendingPlan()) pendingUpdate() = {plan, updates.restartAfterApply()};
    offscreen.reset();
    if (fixture) job.busy = false;
    job.cancel = true;
    if (job.worker.joinable()) job.worker.join();
    gameLogos.clear();
    developerPictures.clear();
    for (auto& picture : ui::images().developers) picture = nullptr;
#ifdef CANE_LAUNCHER_EDITOR
    editorPage.releaseGraphics();
    sly3Mods.releaseGraphics();
#endif
    picture.release();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    shadownet::finishTasks();   // (the window is gone; the ShadowNet page, which its workers use, not yet)
    return 0;
}
// --pointer / --pointer-mouse: replay pointer events after the nav presses (fixtures.h).
void replayPointer(const ui::fixtures::Options& options, int frame) {
    const int step = frame - 8 - 4 * static_cast<int>(options.nav.size());
    if (step < 0 || step % 2 != 0 || step / 2 >= static_cast<int>(options.pointer.size())) return;
    const std::string& token = options.pointer[static_cast<size_t>(step / 2)];
    auto& io = ImGui::GetIO();
    io.AddMouseSourceEvent(options.pointerMouse ? ImGuiMouseSource_Mouse : ImGuiMouseSource_TouchScreen);
    float x = 0, y = 0;
    if ((token[0] == 'd' || token[0] == 'm') && std::sscanf(token.c_str() + 1, "%f,%f", &x, &y) == 2) {
        io.AddMousePosEvent(x, y);
        if (token[0] == 'd') {
            cane::input::tracker().noteMouse();   // (as the window's callback does)
            io.AddMouseButtonEvent(0, true);
        }
    } else if (token[0] == 'u') {
        io.AddMouseButtonEvent(0, false);
    } else if (token[0] == 't') {   // (typed into the field that was clicked)
        io.AddInputCharactersUTF8(token.c_str() + 1);
    } else if (token[0] == 'w') {   // (waits so many milliseconds: for a server's answer)
        std::this_thread::sleep_for(std::chrono::milliseconds(std::clamp(std::atoi(token.c_str() + 1), 0, 60000)));
    }
}
// The Collection Style Launcher's window (`safehouse --collection`, collection/collection.h). With a fixture: the hidden
// screenshot hook (--screenshot PATH --collection [--collection-games sly1,sly2,...] [--collection-ps3 PROFILE]
// [--screen options|extras|credits|launch|more|glide|glide:PAGES] [--size WxH] [--nav ...] [--frame-rate N] [--seconds S]). Without the menu imported from the
// player's Sly Collection there is no Collection style: the SafeHouse launcher opens instead.
int collectionDesktop(cane::LauncherBackend& backend, const ui::fixtures::Options* fixture, const cane::fs::path& screenshotPath) {
    namespace col = cane::collection;
    col::Menu::Fixture data;
    if (fixture) {
        // (--live: the private profile as it is, games really start; only the frames and the nav are scripted)
        data.active = !fixture->live;
        data.scripted = true;
        for (const auto& key : fixture->collectionGames)
            if (auto g = cane::gameFromKey(key); g && static_cast<int>(*g) < cane::kGameCount) data.installed[static_cast<size_t>(*g)] = true;
        data.profile = fixture->collectionPs3.empty() ? cane::fs::path{} : cane::path(fixture->collectionPs3);
        data.screen = fixture->screen == "game" ? std::string{} : fixture->screen;
        data.aspect = fixture->collectionAspect;
    }
    if (!col::ps3menu::imported(col::Menu::profileOf(backend, data))) {
        collectionMissing = true;
        if (fixture) {
            ui::fixtures::Options plain = *fixture;
            plain.collection = false;
            plain.screen = "game";
            plain.nav.clear();
            return desktop(backend, &plain, screenshotPath);
        }
        return desktop(backend, nullptr, screenshotPath);
    }
    glfwSetErrorCallback([](int code, const char* message) {
        std::cerr << "GLFW " << code << ": " << message << '\n';
        cane::startup::note("GLFW error %d: %s", code, message);
    });
    cane::startup::step("starting the window system");
    if (!cane::initGlfw()) throw std::runtime_error("Cannot initialize desktop display");
    cane::input::installJoystickCallback();
    cane::input::applyBundledMappings();
    cane::input::tracker().forceFromEnv();
    cane::gl::ApplyNativeWindowHints(3, 3);
    glfwWindowHintString(GLFW_X11_CLASS_NAME, cane::brand::wmClass);
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, cane::brand::appId);
    if (fixture) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // (full screen, the window would minimize itself when the game's window takes the focus (GLFW's auto-iconify):
    // X11 window managers then keep it minimized when it is shown again after the game, and the player is left on the
    // desktop)
    glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);
    const int width0 = fixture ? fixture->width : 1280, height0 = fixture ? fixture->height : 720;
    cane::startup::step("creating the window");
    auto window = glfwCreateWindow(width0, height0, "SafeHouse Collection", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        throw std::runtime_error("Cannot create launcher window");
    }
    glfwSetWindowSizeLimits(window, 640, 360, GLFW_DONT_CARE, GLFW_DONT_CARE);
    windowIcon(window);
    cane::startup::step("starting OpenGL");
    glfwMakeContextCurrent(window);
    glfwSwapInterval(fixture ? 0 : 1);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) throw std::runtime_error("Cannot initialize launcher graphics");
    cane::startup::describeGraphics(window);
    cane::startup::step("loading the Collection menu");
    const bool fullscreen = !fixture && backend.config.contains("collection") && backend.config["collection"].is_object()
                                ? backend.config["collection"].value("fullscreen", true)
                                : !fixture;
    if (fullscreen)
        if (GLFWmonitor* monitor = rememberedMonitor(backend))
            if (const GLFWvidmode* mode = glfwGetVideoMode(monitor))
                glfwSetWindowMonitor(window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr;
    GImGui->ConfigNavWindowingKeyNext = GImGui->ConfigNavWindowingKeyPrev = 0;
    // The text scale follows the window's height (the menu is laid out for 720 lines).
    const auto scaleFor = [](int h) { return std::clamp(std::round(static_cast<float>(h) / 720.0f * 4.0f) / 4.0f, 1.0f, 3.0f); };
    float scale = scaleFor(height0);
    ui::loadFonts(scale);
    ui::applyStyle(scale);
    initLauncherGui(window);
    cane::launcher::GamepadNav nav;
    nav.init(window);
    ui::FaceButtonSwap faceSwap;
    cane::input::promptAtlas().upload();
    Texture logo(cane_logo, sizeof(cane_logo), "logo");
    Texture icon(cane_icon, sizeof(cane_icon), "icon");
    ui::images().logo = logo.imgui();
    ui::images().logoAspect = logo.aspect();
    ui::images().icon = icon.imgui();
    std::vector<std::unique_ptr<Texture>> gameLogos;
    for (int i = 0; i < cane::kGameCount; ++i) {
        gameLogos.push_back(std::make_unique<Texture>(cane_game_logos[i].data, cane_game_logos[i].size, "game logo"));
        ui::images().games[i] = {gameLogos.back()->imgui(), gameLogos.back()->aspect()};
    }
    // The games started from here say "Quit to Launcher" (and quitting comes back here).
    col::setEnv(col::kLauncherEnv, "collection");
    col::setEnv(col::kHandoffEnv, nullptr);
    std::vector<std::unique_ptr<Texture>> developerPictures;
    for (size_t i = 0; i < std::size(cane_developer_pictures); ++i) {
        developerPictures.push_back(std::make_unique<Texture>(cane_developer_pictures[i].data, cane_developer_pictures[i].size, "developer picture"));
        if (data.developers.size() <= i / 2) data.developers.resize(i / 2 + 1);
        (i % 2 ? data.developers[i / 2].silhouette : data.developers[i / 2].picture) = developerPictures.back()->imgui();
    }
    ui::layoutRecording() = fixture && !fixture->layoutPath.empty();
    auto menu = std::make_unique<col::Menu>(backend, window, data);
    std::unique_ptr<Offscreen> offscreen;
    if (fixture) offscreen = std::make_unique<Offscreen>(fixture->width, fixture->height);
    int frames = 0, languageGeneration = cane::l10n::generation();
    bool windowHidden = false, windowWasVisible = false;
    GLFWmonitor* fullscreenMonitor = nullptr;  // (full screen before it stepped aside for a game: on which monitor, in which mode)
    GLFWvidmode fullscreenMode{};
    double last = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        // (--live: a scripted run whose game really starts, also steps aside and comes back as a real one)
        const bool live = !fixture || fixture->live;
        if (live && (menu->windowAway() || glfwGetWindowAttrib(window, GLFW_ICONIFIED))) glfwWaitEventsTimeout(0.1);
        else if (fixture && fixture->live && menu->gameRunning()) glfwWaitEventsTimeout(1.0 / 60.0);  // (its frames are not paced)
        else glfwPollEvents();
        // The window is away while a game runs (Sly 2: from its first frame on, until it starts to close) and comes
        // back when it quits.
        if (live && !windowHidden && menu->windowAway()) {
            menu->timeNote("the window steps aside");
            // (a minimized window counts as shown: it comes back restored)
            windowWasVisible = glfwGetWindowAttrib(window, GLFW_VISIBLE) || glfwGetWindowAttrib(window, GLFW_ICONIFIED);
            if (windowWasVisible) {
                // GLFW does not hide a full screen window (glfwHideWindow returns at once): it would stay mapped under
                // the game, and a compositor that shows one window at a time (gamescope, Steam Deck's Game Mode) could
                // keep showing it, the game heard but not seen. So it leaves full screen first (the game's window is
                // already over it) and goes back to full screen when it comes back.
                fullscreenMonitor = glfwGetWindowMonitor(window);
                const GLFWvidmode* mode = fullscreenMonitor ? glfwGetVideoMode(fullscreenMonitor) : nullptr;
                if (mode) {
                    fullscreenMode = *mode;
                    int x = 0, y = 0;
                    glfwGetMonitorPos(fullscreenMonitor, &x, &y);
                    glfwSetWindowMonitor(window, nullptr, x, y, mode->width, mode->height, GLFW_DONT_CARE);
                } else {
                    fullscreenMonitor = nullptr;
                }
                glfwHideWindow(window);
            }
            windowHidden = true;
        }
        if (windowHidden) {
            if (menu->windowAway()) {
                // (the menu's job is polled by its frame; keep it ticking without drawing)
                continue;
            }
            if (windowWasVisible) {
                if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) glfwRestoreWindow(window);
                glfwShowWindow(window);
                if (fullscreenMonitor) glfwSetWindowMonitor(window, fullscreenMonitor, 0, 0, fullscreenMode.width, fullscreenMode.height, fullscreenMode.refreshRate);
                fullscreenMonitor = nullptr;
                glfwFocusWindow(window);
            }
            windowHidden = false;
            menu->returned();
        }
        int windowWidth = width0, windowHeight = height0;
        if (!fixture) glfwGetWindowSize(window, &windowWidth, &windowHeight);
        // The menu's picture: the whole window, or Sly 2's aspect ratio (shared, Options) in its middle, black around it.
        // (iPhone / iPad: inside the safe area; the notch / Dynamic Island, the home indicator and the rounded corners
        // stay black)
        int areaX = 0, areaY = 0, areaW = windowWidth, areaH = windowHeight;
#if defined(CANE_IOS)
        if (!fixture) {
            float left = 0, top = 0, right = 0, bottom = 0;
            cane_glfw_safe_area(window, &left, &top, &right, &bottom);
            areaX = static_cast<int>(std::lround(left)), areaY = static_cast<int>(std::lround(top));
            areaW = std::max(1, windowWidth - areaX - static_cast<int>(std::lround(right)));
            areaH = std::max(1, windowHeight - areaY - static_cast<int>(std::lround(bottom)));
        }
#endif
        int width = areaW, height = areaH;
        float offsetX = static_cast<float>(areaX), offsetY = static_cast<float>(areaY);
        if (const float shape = menu->aspect(); shape > 0 && areaW > 0 && areaH > 0) {
            if (static_cast<float>(areaW) > static_cast<float>(areaH) * shape + 1.0f)
                width = static_cast<int>(std::lround(static_cast<float>(areaH) * shape));
            else if (static_cast<float>(areaH) > static_cast<float>(areaW) / shape + 1.0f)
                height = static_cast<int>(std::lround(static_cast<float>(areaW) / shape));
            offsetX += std::floor(static_cast<float>(areaW - width) * 0.5f);
            offsetY += std::floor(static_cast<float>(areaH - height) * 0.5f);
        }
        if (const float wanted = scaleFor(height); std::fabs(wanted - scale) > 0.01f || cane::l10n::generation() != languageGeneration) {
            scale = wanted;
            languageGeneration = cane::l10n::generation();
            ui::loadFonts(scale);
            ui::applyStyle(scale);
            ImGui_ImplOpenGL3_DestroyFontsTexture();
            ImGui_ImplOpenGL3_CreateFontsTexture();
        }
        const bool focused = fixture || glfwGetWindowAttrib(window, GLFW_FOCUSED);
        const auto family = cane::input::promptFamily(std::clamp(backend.config.value("prompt_style", 0), 0, cane::input::kPromptStyleLast), 0);
        ui::faceButtonFamily() = family;
        cane::launcher::setPromptPreferences(std::clamp(backend.config.value("prompt_style", 0), 0, cane::input::kPromptStyleLast), 0);
        ImGui_ImplOpenGL3_NewFrame();
        faceSwap.begin(family);
        nav.beforeBackendNewFrame();
        ImGui_ImplGlfw_NewFrame();
        auto pad = nav.afterBackendNewFrame(!fixture && focused && !glfwGetWindowAttrib(window, GLFW_ICONIFIED));
        if (fixture) {
            io.DisplaySize = {static_cast<float>(fixture->width), static_cast<float>(fixture->height)};
            io.DisplayFramebufferScale = {1, 1};
            replayNav(*fixture, frames, pad);
            replayPointer(*fixture, frames);
        }
        // (an aspect ratio: the menu sees a window of the picture's size; the pointer is moved into it)
        io.DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
        if (offsetX != 0 || offsetY != 0)
            for (ImGuiInputEvent& e : GImGui->InputEventsQueue)
                if (e.Type == ImGuiInputEventType_MousePos && e.MousePos.PosX != -FLT_MAX)
                    e.MousePos.PosX -= offsetX, e.MousePos.PosY -= offsetY;
        ui::liftFinger();
        faceSwap.end();
        ImGui::NewFrame();
        ui::layoutEntries().clear();
        const double now = glfwGetTime();
        // (screenshots: a fixed step, so a shot is the same every run; --frame-rate sets it)
        const float dt = fixture ? static_cast<float>(1.0 / fixture->frameRate) : static_cast<float>(std::min(0.1, now - last));
        last = now;
        menu->frame({static_cast<float>(width), static_cast<float>(height)}, pad, family, dt);
        if (menu->quitRequested()) glfwSetWindowShouldClose(window, true);
        cane::launcher::drawOnScreenKeyboard();
        ImGui::Render();
        if (offscreen) glBindFramebuffer(GL_FRAMEBUFFER, offscreen->fbo);
        int fw = windowWidth, fh = windowHeight;
        if (!fixture) glfwGetFramebufferSize(window, &fw, &fh);
        glViewport(0, 0, fw, fh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        // (the picture placed in the window: ImGui's projection takes the display's place and size)
        ImDrawData* drawData = ImGui::GetDrawData();
        drawData->DisplayPos = {-offsetX, -offsetY};
        drawData->DisplaySize = {static_cast<float>(windowWidth), static_cast<float>(windowHeight)};
        ImGui_ImplOpenGL3_RenderDrawData(drawData);
        if (offsetX > 0 || offsetY > 0) {
            // the bars stay black (the glow's last pass covers the whole window)
            const float sx = windowWidth > 0 ? static_cast<float>(fw) / static_cast<float>(windowWidth) : 1.0f;
            const float sy = windowHeight > 0 ? static_cast<float>(fh) / static_cast<float>(windowHeight) : 1.0f;
            const int x0 = static_cast<int>(std::lround(offsetX * sx)), x1 = static_cast<int>(std::lround((offsetX + static_cast<float>(width)) * sx));
            const int y0 = static_cast<int>(std::lround(offsetY * sy)), y1 = static_cast<int>(std::lround((offsetY + static_cast<float>(height)) * sy));
            glEnable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1);
            const int bars[4][4] = {{0, 0, x0, fh}, {x1, 0, fw - x1, fh}, {0, 0, fw, fh - y1}, {0, fh - y0, fw, y0}};
            for (const auto& b : bars)
                if (b[2] > 0 && b[3] > 0) glScissor(b[0], b[1], b[2], b[3]), glClear(GL_COLOR_BUFFER_BIT);
            glDisable(GL_SCISSOR_TEST);
        }
        // (--seconds: the shot after exactly that much of the menu's time, frame-rate frames per second)
        const int framesWanted = fixture ? (fixture->seconds > 0 ? static_cast<int>(std::lround(fixture->seconds * fixture->frameRate))
                                                                 : 40 + 4 * static_cast<int>(fixture->nav.size()) + 2 * static_cast<int>(fixture->pointer.size()))
                                         : 0;
        if (fixture && ++frames >= framesWanted && (fixture->seconds > 0 || (glfwGetTime() >= fixture->delay && !menu->busy()))) {
            screenshot(fw, fh, screenshotPath);
            if (!fixture->layoutPath.empty()) {
                // (--dump-layout: the labelled rectangles the menu recorded, e.g. the credits' sections)
                auto entries = cane::json::array();
                for (const auto& e : ui::layoutEntries())
                    entries.push_back({{"label", e.label}, {"x", e.rect.Min.x}, {"y", e.rect.Min.y}, {"w", e.rect.GetWidth()}, {"h", e.rect.GetHeight()}});
                cane::writeJson(cane::path(fixture->layoutPath), cane::json{{"entries", entries}, {"view", "collection"}});
            }
            glfwSetWindowShouldClose(window, true);
        }
        if (!fixture) cane::startup::present(window, [&] { glfwSwapBuffers(window); });
    }
    try {
        if (!fixture) rememberMonitor(backend, window);
        if (!fixture) backend.saveConfig();
    } catch (...) {
    }
    menu.reset();
    offscreen.reset();
    gameLogos.clear();
    developerPictures.clear();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
// Hidden screenshot options: --screenshot PATH [--screen NAME] [--game KEY]
// [--size WxH] [--installed-fixture] [--sly2-installed-fixture]
// [--sly2-runtime-fixture] [--vr-fixture ready|steamvr|none] [--dump-layout JSON] [--nav a,down,…].
bool screenshotOptions(const std::vector<std::string>& args, ui::fixtures::Options& options) {
    for (size_t i = 2; i < args.size(); ++i) {
        const auto& a = args[i];
        if (a == "--screen" && i + 1 < args.size()) options.screen = args[++i];
        else if (a == "--game" && i + 1 < args.size()) {
            auto id = cane::gameFromKey(args[++i]);
            if (!id) return false;
            options.game = *id;
        } else if (a == "--size" && i + 1 < args.size()) {
            if (std::sscanf(args[++i].c_str(), "%dx%d", &options.width, &options.height) != 2 || options.width < 320 ||
                options.height < 240 || options.width > 7680 || options.height > 4320)
                return false;
        } else if (a == "--sly3-installed-fixture" && i + 1 < args.size()) {
            options.sly3Region = args[++i];
            if (options.sly3Region != "usa" && options.sly3Region != "europe") return false;
        } else if (a == "--installed-fixture") options.installed = true;
        else if (a == "--sly2-installed-fixture") options.sly2Installed = true;
        else if (a == "--sly2-runtime-fixture") options.sly2Runtime = true;
        else if (a == "--vr-fixture" && i + 1 < args.size()) {
            options.vr = args[++i];
            if (options.vr != "ready" && options.vr != "steamvr" && options.vr != "none") return false;
        }
        else if (a == "--dump-layout" && i + 1 < args.size()) options.layoutPath = args[++i];
        else if (a == "--live") options.live = true;
        else if (a == "--collection") options.collection = true;
        else if (a == "--collection-games" && i + 1 < args.size()) {
            std::stringstream list(args[++i]);
            for (std::string token; std::getline(list, token, ',');)
                if (!token.empty() && token != "none") options.collectionGames.push_back(token);
        } else if (a == "--collection-ps3" && i + 1 < args.size()) options.collectionPs3 = args[++i];
        else if (a == "--collection-aspect" && i + 1 < args.size()) {
            // (Sly 2's Aspect Ratio as the menu shows it: fit, 4:3, 16:9, 16:10, ps2-4:3, ps2-16:9)
            const std::string v = args[++i];
            options.collectionAspect = v == "4:3" ? 1 : v == "16:9" ? 2 : v == "16:10" ? 3 : v == "ps2-4:3" ? 4 : v == "ps2-16:9" ? 5 : 0;
        }
        else if ((a == "--pointer" || a == "--pointer-mouse") && i + 1 < args.size()) {
            options.pointerMouse = a == "--pointer-mouse";
            std::stringstream list(args[++i]);
            std::string token;
            while (list >> token) options.pointer.push_back(token);
        }
        else if (a == "--iso" && i + 1 < args.size()) options.iso = args[++i];
        else if ((a == "--drop-mod" || a == "--drop-save") && i + 1 < args.size()) options.dropMods.push_back(args[++i]);
        else if (a == "--language" && i + 1 < args.size()) options.language = args[++i];
        else if (a == "--delay" && i + 1 < args.size()) options.delay = std::atof(args[++i].c_str());
        else if (a == "--frame-rate" && i + 1 < args.size()) {
            options.frameRate = std::atof(args[++i].c_str());
            if (!(options.frameRate >= 10 && options.frameRate <= 1000)) return false;
        } else if (a == "--seconds" && i + 1 < args.size()) {
            options.seconds = std::atof(args[++i].c_str());
            if (!(options.seconds >= 0 && options.seconds <= 600)) return false;
        }
        else if (a == "--nav" && i + 1 < args.size()) {
            std::stringstream list(args[++i]);
            for (std::string token; std::getline(list, token, ',');)
                if (!token.empty()) options.nav.push_back(token);
        } else return false;
    }
    return true;
}
// --l10n-check: each embedded language, its size and the characters the fonts lack (none, or the exit code is 1).
int l10nCheck() {
    int failures = 0;
    const auto en = cane::l10n::find("en");
    for (const auto& lang : cane::l10n::languages()) {
        const auto* table = cane::l10n::find(lang.code);
        const auto missing = ui::missingGlyphs(*table);
        std::cout << "language " << lang.code << " " << lang.name << " (" << lang.english << ") strings " << table->strings.size();
        if (lang.code != "en" && en && table->strings.size() < en->strings.size()) std::cout << " of " << en->strings.size();
        std::cout << " missing glyphs " << missing.size();
        for (char32_t c : missing) {
            char hex[16];
            std::snprintf(hex, sizeof(hex), " U+%04X", static_cast<unsigned>(c));
            std::cout << hex;
        }
        std::cout << "\n";
        if (!missing.empty() || table->strings.empty()) ++failures;
    }
    return failures ? 1 : 0;
}
// --play/--play-vr/--verify [GAME] [--region KEY]: Sly 1 when no game is named; the selected region when none is
// (--play-vr: Sly 2 in VR, Sly2-Release --vr).
std::optional<GameId> gameArgument(std::vector<std::string> args, std::string* region = nullptr) {
    if (args.size() >= 3 && args[args.size() - 2] == "--region") {
        if (region) *region = args.back();
        args.resize(args.size() - 2);
    }
    if (args.size() == 1) return GameId::Sly1;
    if (args.size() == 2) return cane::gameFromKey(args[1]);
    return std::nullopt;
}
// --install-sly1=ISO --install-sly2=ISO --install-sly3=ISO (any of them): RecompLauncher's setup step
// (recomplauncher.json "prepare"). Each disc image installs for the game its flag names, unless that region is
// installed and current already (the step runs again after every update): then it is only selected, as Install does.
// Prints "progress F TEXT" lines for RecompLauncher, and "wrong-input KEY REASON" for a disc image that is not that
// game's or does not install. nullopt: the arguments are not this form.
std::optional<int> setupStep(cane::LauncherBackend& backend, const std::vector<std::string>& args, const std::atomic<bool>& cancel) {
    std::vector<std::pair<GameId, std::string>> discs;
    for (const auto& a : args) {
        const auto eq = a.find('=');
        const auto game = a.rfind("--install-", 0) == 0 && eq != std::string::npos ? cane::gameFromKey(std::string_view(a).substr(10, eq - 10))
                                                                                   : std::nullopt;
        if (!game || !cane::installable(*game)) return std::nullopt;
        discs.emplace_back(*game, a.substr(eq + 1));
    }
    if (discs.empty()) return std::nullopt;
    for (size_t i = 0; i < discs.size(); ++i) {
        const auto& [game, iso] = discs[i];
        const auto check = cane::checkDisc(cane::path(iso), game);
        if (!check.ok()) {
            std::cout << "wrong-input " << cane::game(game).key << " " << check.message << std::endl;
            return 1;
        }
        const double start = double(i) / double(discs.size()), share = 1.0 / double(discs.size());
        if (const auto in = backend.installation(game, check.region->key); in && in->current) {
            backend.setSelectedRegion(game, check.region->key);
            std::cout << "progress " << start + share << " " << check.label() << " is installed" << std::endl;
            continue;
        }
        std::cout << "progress " << start << " Installing " << check.label() << std::endl;
        backend.install(iso, game, cancel, [&](const std::string& line) {
            if (line.empty() || line.front() != '{') {
                std::cout << line << std::endl;
                return;
            }
            // (the extractor's progress events: {"stage", "completed", "total", "item"})
            const auto event = cane::json::parse(line, nullptr, false);
            const double total = event.is_object() && event.contains("total") && event.at("total").is_number() ? event.at("total").get<double>() : 0;
            const double done = total > 0 && event.contains("completed") && event.at("completed").is_number() ? event.at("completed").get<double>() : 0;
            if (total > 0)
                std::cout << "progress " << start + share * std::min(1.0, done / total) << " Installing " << check.label() << std::endl;
        });
    }
    std::cout << "progress 1 Ready to play" << std::endl;
    return 0;
}
}  // namespace
// iOS: the SafeHouse launcher and the Collection Style Launcher take turns in the app's one process (collection.h
// pendingHandover: the one that closed named the next). An iOS app does not quit itself: the collection's Quit leads
// back to the SafeHouse launcher. Elsewhere each is a program of its own (spawnDetached) and this returns at once.
int takeTurns(cane::LauncherBackend& backend, int code, bool fromCollection) {
#if defined(CANE_IOS)
    namespace col = cane::collection;
    for (;;) {
        // (no imported menu: collectionDesktop opened the SafeHouse launcher itself, which has closed)
        if (fromCollection && collectionMissing) fromCollection = false, collectionMissing = false;
        col::Handover next = col::pendingHandover();
        col::pendingHandover() = col::Handover::None;
        if (next == col::Handover::None && fromCollection) next = col::Handover::Launcher;
        if (next == col::Handover::None) return code;
        fromCollection = next == col::Handover::Collection;
        code = fromCollection ? collectionDesktop(backend, nullptr, {}) : desktop(backend, nullptr, {});
    }
#else
    (void)backend;
    (void)fromCollection;
    return code;
#endif
}

int main(int argc, char** argv) {
    bool interactive = true;
    try {
        {
            const auto early = cane::arguments(argc, argv);
            // --version: the release this build is (empty for development builds).
            if (early.size() == 1 && early[0] == "--version") {
                std::cout << cane::brand::appName << " " << cane::update::describe(cane::update::current()) << "\n";
                return 0;
            }
            // --apply-update PLAN [--wait-pid PID] [--restart]: the file swap of an update (the Windows helper; tests).
            // Before the backend: it must not create profile folders next to the helper.
            if (early.size() >= 2 && early[0] == "--apply-update") return cane::update::applyMain(early);
            // --l10n-detect [--setting S]: the launcher language the system (and the launcher.json setting S) picks.
            // --l10n-check: every language loads and the fonts draw every character (scripts/test-launcher-l10n.py).
            if (!early.empty() && early[0] == "--l10n-detect") {
                cane::l10n::setLanguage(early.size() == 3 && early[1] == "--setting" ? early[2] : "system");
                std::cout << cane::l10n::current() << "\n";
                return 0;
            }
            cane::l10n::moreText = ui::trophyTexts;
            if (early.size() == 1 && early[0] == "--l10n-check") return l10nCheck();
#ifdef CANE_LAUNCHER_EDITOR
            // --loc-selftest: the translation tool's checks (launcher/editor/loc_core.h)
            if (early.size() == 1 && early[0] == "--loc-selftest") return cane::loc::selfTest() | ui::LocalisationPage::recordSelfTest() | cane::loc::exportSelfTest();
#endif
        }
        const auto given = cane::arguments(argc, argv);
        const bool window = given.empty() || (given.size() == 1 && given[0] == "--collection");
        if (window) {
            cane::startup::begin(cane::update::describe(cane::update::current()));
            cane::startup::describeSystem();
            cane::startup::step("reading the settings and installed games");
        }
        cane::LauncherBackend backend;
        if (window) cane::startup::open(backend.locations.logs);
        // (crash_report.h: the games' and tools' crash reports, and the launcher's own, go to the log folder)
        cane::crash::setDirectory(cane::utf8(backend.locations.logs).c_str());
        cane::crash::install("safehouse", false);
        std::atomic<bool> cancel{false};
        auto log = [](const std::string& s) { std::cout << s << std::endl; };
        auto args = cane::arguments(argc, argv);
        interactive = args.empty() || (args.size() == 1 && args[0] == "--collection");
        // The windows speak the chosen language (launcher.json "language"); the command-line modes stay English.
        if (interactive) cane::l10n::setLanguage(backend.config.value("language", std::string("system")));
        if (!args.empty()) {
            if (args[0] == "--install" && args.size() == 2) {
                // The disc decides the game (Sly 1 for anything unrecognised,
                // which the extractor then rejects).
                const auto identity = cane::identifyDiscImage(cane::path(args[1]));
                const GameId game = identity.game && cane::installable(*identity.game) ? *identity.game : GameId::Sly1;
                backend.install(args[1], game, cancel, log);
                return 0;
            }
            if (const auto code = setupStep(backend, args, cancel)) return *code;
#if defined(CANE_HACKPACK)
            // --install-hackpack [SOURCE] [--keys FILE]: the Hackpack page's Install without the window (SOURCE: a .pkg,
            // the folder with the .pkg and .rap, an RPCS3 game folder; none: RPCS3's, found). --keys saves the PS3 key
            // file first, as "Choose PS3 key file…" does (checked first: a wrong file fails with what it is and is not copied).
            if (args[0] == "--install-hackpack" && args.size() <= 4) {
                std::string source;
                for (size_t i = 1; i < args.size(); ++i) {
                    if (args[i] == "--keys" && i + 1 < args.size()) backend.setHackpackKeyFile(cane::path(args[++i]));
                    else source = args[i];
                }
                backend.installHackpack(source, cancel, log);
                std::cout << "hackpack installed: " << backend.hackpackLicense() << "\n";
                return 0;
            }
#endif
            if (!cane::sly4Open() && (args[0] == "--install-sly4" || (args[0] == "--play" && args.size() >= 2 && args[1] == "sly4"))) {
                if (!cane::sly4Asked()) throw std::runtime_error(cane::trf("%s is still in development", cane::game(GameId::Sly4).title));
                throw std::runtime_error(std::string(cane::game(GameId::Sly4).title) + ": " + cane::tr("Not in this version"));
            }
#if defined(CANE_PRIVATE_PS3_TOOLS)
            if (args[0] == "--install-sly4") {
                if (args.size() != 2) throw std::runtime_error("Usage: safehouse --install-sly4 SOURCE");
                cane::sly4::installFromLauncher(backend, args[1], cancel, log);
                return 0;
            }
            if (args[0] == "--play" && args.size() == 2 && args[1] == "sly4") {
                cane::sly4::play(backend, cancel, log);
                return 0;
            }
#endif
            std::string region;
            if (args[0] == "--verify")
                if (auto game = gameArgument(args, &region)) {
                    const auto in = region.empty() ? std::nullopt : backend.installation(*game, region);
                    if (!region.empty() && !in) throw std::runtime_error("No " + cane::regionName(region) + " installation");
                    cane::verifyInstallation(in ? in->dir : backend.dataDir(*game), {}, [&] { return cancel.load(); });
                    std::cout << "Installation verified\n";
                    return 0;
                }
            if (args[0] == "--play" || args[0] == "--play-vr")
                if (auto game = gameArgument(args, &region)) {
                    backend.play(*game, cancel, log, region, args[0] == "--play-vr");
                    return 0;
                }
            // --installs: every installed region (the selected one marked with *), for scripts and tests.
            if (args[0] == "--installs" && args.size() == 1) {
                for (auto game : {GameId::Sly1, GameId::Sly2, GameId::Sly3}) {
                    const auto selected = backend.selectedRegion(game);
                    for (const auto& in : backend.installations(game))
                        std::cout << cane::game(game).key << " " << in.region << (in.region == selected ? " * " : "   ") << in.name() << " "
                                  << (in.current ? "ready" : in.outdated ? "outdated" : "damaged") << " " << cane::utf8(in.dir) << "\n";
                }
#if defined(CANE_HACKPACK)
                if (const auto license = backend.hackpackLicense(); !license.empty())
                    std::cout << "hackpack " << license << " * asset version " << backend.hackpackInstalledVersion()
                              << (backend.hackpackOutdated() ? " outdated " : " ready ") << cane::utf8(backend.hackpackDir()) << "\n";
#endif
                return 0;
            }
            // --install-dir [FOLDER | default]: where new installations go (Settings > Games "Install games to").
            if (args[0] == "--install-dir" && args.size() <= 2) {
                if (args.size() == 2) backend.setInstallRoot(args[1] == "default" ? cane::fs::path{} : cane::path(args[1]));
                std::cout << cane::utf8(backend.installRoot()) << (backend.customInstallRoot() ? "" : " (default)") << "\n";
                return 0;
            }
            // --save-dir [FOLDER | default] [--move]: where the saves are kept (Settings > Games "Keep saves in"); --move
            // moves the current ones there first (checked file by file).
            if (args[0] == "--save-dir" && (args.size() <= 2 || (args.size() == 3 && args[2] == "--move"))) {
                if (args.size() >= 2) {
                    backend.setSaveRoot(args[1] == "default" ? cane::fs::path{} : backend.saveRootFor(cane::path(args[1])), args.size() == 3, cancel, log);
                    backend.applySaveRoot();
                }
                std::cout << cane::utf8(backend.saveRoot()) << (backend.customSaveRoot() ? "" : " (default)")
                          << (backend.saveRootMissing() ? " (chosen folder missing)" : "") << "\n";
                return 0;
            }
            // --move-install GAME FOLDER [--region R]: moves an installed region (Settings > Games "Move…").
            if (args[0] == "--move-install" && (args.size() == 3 || args.size() == 5)) {
                std::vector<std::string> gameArgs{args[0], args[1]};
                if (args.size() == 5) gameArgs.insert(gameArgs.end(), {args[3], args[4]});
                if (auto game = gameArgument(gameArgs, &region)) {
                    const auto target = backend.moveInstallation(*game, region.empty() ? backend.selectedRegion(*game) : region,
                                                                 backend.installRootFor(cane::path(args[2])), cancel, log);
                    std::cout << "moved to " << cane::utf8(target) << "\n";
                    return 0;
                }
            }
            // --languages sly2|sly3 [--import IMAGE | --share REGION | --remove NAME]: the languages the game offers on the
            // selected region (Settings > Games "Languages"), after importing a disc image's, sharing an installation's or
            // deleting an imported one.
            if (args[0] == "--languages" && (args.size() == 2 || args.size() == 4)) {
                const auto game = cane::gameFromKey(args[1]);
                if (!game || !cane::LauncherBackend::sharesLanguages(*game)) throw std::runtime_error("--languages is for sly2 and sly3");
                if (args.size() == 4) {
                    if (args[2] == "--import") backend.importLanguagesFromDisc(args[3], cancel, log, *game);
                    else if (args[2] == "--share") backend.shareInstallationLanguages(args[3], cancel, log, *game);
                    else if (args[2] == "--remove") backend.removeLanguage(*game, args[3]);
                    else throw std::runtime_error("Unknown option " + args[2]);
                }
                std::cout << "folder: " << cane::utf8(backend.languagesDir(*game)) << "\n";
                for (const auto& l : backend.gameLanguages(*game))
                    std::cout << "language: " << l.key << (l.disc ? " (disc)" : "") << (l.text ? " text" : "") << (l.voice ? " voice" : "")
                              << (l.movies ? " movies" : "") << (l.font ? " font" : "") << "\n";
                for (const auto& in : backend.installationsWithOwnLanguages(*game)) std::cout << "not shared: " << in.region << "\n";
                for (const auto& key : backend.removableLanguages(*game)) std::cout << "removable: " << key << "\n";
                return 0;
            }
            // --add-to-steam GAME: the game page's "Add to Steam" without the window (SAFEHOUSE_STEAM_ROOT picks a
            // Steam folder, for tests). --steam-status: what the launcher sees of Steam.
            // (GAME collection: the Collection Style Launcher's shortcut, `safehouse --collection`)
            if (args[0] == "--add-to-steam" && args.size() == 2 && args[1] == "collection") {
                const auto steam = cane::steam::find();
                if (!steam) throw std::runtime_error("Steam was not found on this computer");
                const auto r = cane::steam::addCollection(*steam);
                const auto sc = cane::steam::collectionShortcut();
                std::cout << "Steam: " << cane::utf8(steam->root) << "\nshortcut: " << sc.name << " app id " << sc.appId << " exe " << sc.exe
                          << " options " << sc.launchOptions << "\naccounts " << r.accounts << ", added " << r.addedEntries << ", updated "
                          << r.updatedEntries << ", images " << r.images << "\n";
                return 0;
            }
            if (args[0] == "--add-to-steam" && args.size() == 2)
                if (auto game = cane::gameFromKey(args[1])) {
                    const auto steam = cane::steam::find();
                    if (!steam) throw std::runtime_error("Steam was not found on this computer");
                    if (cane::steam::running(*steam))
                        std::cout << "Steam is running: restart it to see the shortcut\n";
                    const auto r = cane::steam::add(*steam, *game, cane::steam::launcherProgram(), {}, backend.shortcutArtwork(*game));
                    const auto sc = cane::steam::shortcutFor(*game);
                    std::cout << "Steam: " << cane::utf8(steam->root) << "\nshortcut: " << sc.name << " app id " << sc.appId
                              << " exe " << sc.exe << " options " << sc.launchOptions << "\naccounts " << r.accounts << ", added "
                              << r.addedEntries << ", updated " << r.updatedEntries << ", images " << r.images << "\n";
                    for (const auto& b : r.backups) std::cout << "backup: " << cane::utf8(b) << "\n";
                    return 0;
                }
            if (args[0] == "--steam-status" && args.size() == 1) {
                const auto steam = cane::steam::find();
                if (!steam) {
                    std::cout << "Steam: not found\n";
                    return 0;
                }
                std::cout << "Steam: " << cane::utf8(steam->root) << (steam->flatpak ? " (Flatpak)" : "") << ", "
                          << steam->accounts.size() << " account(s), " << (cane::steam::running(*steam) ? "running" : "not running") << "\n";
                for (auto game : {GameId::Sly1, GameId::Sly2, GameId::Sly3, GameId::Hackpack})
                    std::cout << cane::game(game).key << ": " << (cane::steam::added(*steam, game) ? "in Steam" : "not in Steam") << "\n";
                std::cout << "collection: " << (cane::steam::added(*steam, cane::steam::collectionShortcut()) ? "in Steam" : "not in Steam") << "\n";
                return 0;
            }
            // --add-desktop-shortcut GAME [--menu]: the game page's "Add desktop shortcut" (--menu: also the applications /
            // Start menu). --desktop-shortcut-status: where the shortcuts go and what is there.
            if (args[0] == "--add-desktop-shortcut" && (args.size() == 2 || (args.size() == 3 && args[2] == "--menu")) && args[1] == "collection") {
                std::vector<cane::shortcut::Where> places{cane::shortcut::Where::Desktop};
                if (args.size() == 3) places.push_back(cane::shortcut::Where::Menu);
                for (auto where : places) {
                    const auto r = cane::shortcut::createCollection(where);
                    std::cout << cane::shortcut::whereName(where) << ": " << cane::utf8(r.file)
                              << (!r.existed ? " (created)" : r.changed ? " (updated)" : " (up to date)") << "\n";
                }
                return 0;
            }
            if (args[0] == "--add-desktop-shortcut" && (args.size() == 2 || (args.size() == 3 && args[2] == "--menu")))
                if (auto game = cane::gameFromKey(args[1])) {
                    std::vector<cane::shortcut::Where> places{cane::shortcut::Where::Desktop};
                    if (args.size() == 3) places.push_back(cane::shortcut::Where::Menu);
                    const auto artwork = backend.shortcutArtwork(*game);
                    for (auto where : places) {
                        const auto r = cane::shortcut::create(*game, where, cane::steam::launcherProgram(), artwork);
                        std::cout << cane::shortcut::whereName(where) << ": " << cane::utf8(r.file)
                                  << (!r.existed ? " (created)" : r.changed ? " (updated)" : " (up to date)")
#ifndef _WIN32
                                  << (where == cane::shortcut::Where::Desktop ? (r.trusted ? " trusted" : " not marked trusted (no gio)") : "")
#endif
                                  << "\n";
                    }
                    return 0;
                }
            if (args[0] == "--desktop-shortcut-status" && args.size() == 1) {
                for (auto game : {GameId::Sly1, GameId::Sly2, GameId::Sly3, GameId::Hackpack}) {
                    if (!cane::shortcut::supported(game)) continue;
                    for (auto where : {cane::shortcut::Where::Desktop, cane::shortcut::Where::Menu}) {
                        const auto file = cane::shortcut::file(game, where);
                        const bool there = cane::shortcut::exists(game, where);
                        std::cout << cane::game(game).key << " " << cane::shortcut::whereName(where) << ": " << cane::utf8(file)
                                  << (there ? "" : " (none)") << "\n";
#ifdef _WIN32
                        if (there) {
                            const auto l = cane::shortcut::readLink(file);
                            std::cout << "  target " << l.target << "\n  arguments " << l.arguments << "\n  directory "
                                      << l.workingDirectory << "\n  icon " << l.iconFile << "," << l.iconIndex << "\n";
                        }
#endif
                    }
                }
                return 0;
            }
            // --pick-file / --pick-folder [FOLDER]: the Browse buttons' system dialog (native_dialog.h), blocking; prints the
            // backend and the result (tests; SAFEHOUSE_FILE_DIALOG picks the backend).
            if ((args[0] == "--pick-file" || args[0] == "--pick-folder") && args.size() <= 2) {
                namespace fd = cane::filedialog;
                const bool file = args[0] == "--pick-file";
                const auto r = fd::pickBlocking(file ? fd::Kind::OpenIso : fd::Kind::PickFolder,
                                                file ? "Choose your disc image" : "Choose a folder",
                                                args.size() == 2 ? cane::path(args[1]) : fd::startFolder({}));
                const char* names[] = {"idle", "running", "chosen", "cancelled", "unavailable", "failed"};
                std::cout << "backend " << (r.backend.empty() ? "none" : r.backend) << "\nstatus " << names[static_cast<int>(r.status)] << "\n";
                if (!r.path.empty()) std::cout << "path " << r.path << "\n";
                if (!r.error.empty()) std::cout << "error " << r.error << "\n";
                return r.status == fd::Status::Chosen ? 0 : 2;
            }
            // --import-ps3-hd GAME SOURCE [png]: Settings > Games > "Import PS3 HD textures" without the window (SOURCE: the
            // extracted Sly Collection, its .iso or a .zip of it; png: as PNG files). --ps3-hd GAME [on|off|remove]: the
            // pack's state.
            if (args[0] == "--import-ps3-hd" && (args.size() == 3 || (args.size() == 4 && args[3] == "png")))
                if (auto game = cane::gameFromKey(args[1])) {
                    backend.importPs3Hd(*game, args[2], args.size() == 4, cancel, log);
                    const auto pack = backend.ps3HdPack(*game);
                    std::cout << "PS3 HD textures installed: " << pack.textures << " textures, " << pack.megabytes << " MB\n";
                    return 0;
                }
            if (args[0] == "--ps3-hd" && (args.size() == 2 || args.size() == 3))
                if (auto game = cane::gameFromKey(args[1])) {
                    if (args.size() == 3 && args[2] == "on") backend.setPs3HdEnabled(*game, true);
                    else if (args.size() == 3 && args[2] == "off") backend.setPs3HdEnabled(*game, false);
                    else if (args.size() == 3 && args[2] == "remove") backend.removePs3Hd(*game);
                    else if (args.size() == 3) throw std::runtime_error("--ps3-hd GAME [on|off|remove]");
                    const auto pack = backend.ps3HdPack(*game);
                    std::cout << cane::game(*game).key << " PS3 HD textures: "
                              << (!pack.installed ? "not installed" : pack.enabled ? "on" : "off");
                    if (pack.installed) std::cout << ", " << pack.textures << " textures, " << pack.megabytes << " MB, from " << pack.source;
                    std::cout << "\n";
                    for (const auto& a : backend.ps3HdArguments(*game)) std::cout << "  play argument: " << a << "\n";
                    return 0;
                }
#ifdef CANE_LAUNCHER_SOURCE_BUILD
            if (args[0] == "--build-source" && args.size() == 2) {
                backend.buildSource(cane::path(args[1]), cancel, log);
                return 0;
            }
#endif
            // --check-update: what the update check finds (SAFEHOUSE_UPDATE_URL points it at a test server).
            // --update: the same, then Update now without the window (no restart; Windows: the helper finishes the
            // swap after this program exited).
            if ((args[0] == "--check-update" || args[0] == "--update") && args.size() == 1) {
                namespace up = cane::update;
                if (args[0] == "--update" && up::underRecompLauncher()) throw std::runtime_error("RecompLauncher keeps this copy up to date");
                const auto build = up::current();
                const auto install = up::detectInstall();
                std::cout << "current " << up::describe(build) << "\ninstall " << (install.kind == up::Kind::Unsupported ? "unsupported" : up::kindKey(install.kind))
                          << (install.target.empty() ? "" : " " + cane::utf8(install.target)) << "\n";
                if (!install.reason.empty()) std::cout << "reason " << install.reason << "\n";
                const auto release = up::fetchLatest();
                const bool newer = up::isUpgrade(release.version, build.version);
                std::cout << "latest " << release.version << " " << release.tag << " " << release.date << "\n"
                          << (newer ? "newer" : "up to date") << ", " << up::daysBehind(build.date, release.date) << " days\n";
                const auto package = up::packageFor(release, install);
                std::cout << "package " << (package ? package->file + " " + package->sha256 : std::string("none")) << "\n";
                if (args[0] == "--check-update" || !newer) return 0;
                if (!package) throw std::runtime_error(install.reason.empty() ? "No package for this installation" : install.reason);
                uint64_t shown = 0;
                const auto plan = up::stage(release, install, [&](uint64_t done, uint64_t total) {
                    if (done != shown && (done - shown >= (16u << 20) || done == total)) std::cout << "downloaded " << done << " of " << total << std::endl, shown = done;
                }, &cancel, log);
#ifdef _WIN32
                up::launchHelper(plan, false);
                std::cout << "staged; the helper finishes the update after this program exits\n";
                return 0;
#else
                std::ofstream updateLog(plan.staging / "update.log", std::ios::app);
                try {
                    up::apply(plan, [&](const std::string& line) {
                        updateLog << line << std::endl;
                        log(line);
                    });
                } catch (const std::exception& e) {
                    up::writeResult(backend.locations.config, plan, false, e.what());
                    throw;
                }
                up::writeResult(backend.locations.config, plan, true, {});
                std::cout << "updated to " << plan.version << "\n";
                return 0;
#endif
            }
            ui::fixtures::Options options;
            if (args[0] == "--screenshot" && args.size() >= 2 && screenshotOptions(args, options)) {
                cane::l10n::setLanguage(options.live && options.language == "en" && !std::getenv("SAFEHOUSE_LANGUAGE")
                                            ? backend.config.value("language", std::string("system")) : options.language);
                return options.collection ? collectionDesktop(backend, &options, cane::path(args[1])) : desktop(backend, &options, cane::path(args[1]));
            }
            // --collection-import SOURCE: Settings > Launcher > "Import the Collection menu from The Sly Collection (PS3)"
            // without the window (SOURCE: the extracted disc, its .iso or a .zip of it). --collection-remove: removes the
            // imported menu again. --collection-status: whether it is there.
            if (args[0] == "--collection-import" && args.size() == 2) {
                cane::collection::ps3menu::importMenu(cane::path(args[1]), backend.locations.user, cancel, {});
                std::cout << "Collection menu imported into " << cane::utf8(cane::collection::ps3menu::menuDir(backend.locations.user)) << "\n";
                return 0;
            }
            if (args[0] == "--collection-status" && args.size() == 1) {
                std::cout << "collection menu: " << (cane::collection::ps3menu::imported(backend.locations.user) ? "imported" : "not imported") << "\n";
                return 0;
            }
            // --collection-sounds: the imported menu's music and sounds as the menu plays them (file, rate, frames, level).
            if (args[0] == "--collection-sounds" && args.size() == 1) {
                namespace col = cane::collection;
                const cane::json menu = col::ps3menu::readMenu(backend.locations.user);
                if (menu.is_null()) throw std::runtime_error("The Collection menu is not imported");
                std::vector<std::string> files;
                const auto& audio = menu.at("audio");
                for (const auto& f : audio.at("music")) files.push_back(f.get<std::string>());
                for (const char* key : {"move", "select", "cancel"})
                    if (audio.contains(key)) files.push_back(audio.at(key).get<std::string>());
                for (const auto& f : files) {
                    const col::Pcm p = col::decodeWav(col::readBytes(col::ps3menu::menuDir(backend.locations.user) / cane::path(f)));
                    double sum = 0;
                    for (int16_t v : p.samples) sum += double(v) * v;
                    std::cout << f << " rate " << p.rate << " frames " << p.frames() << " rms "
                              << static_cast<int>(std::sqrt(p.samples.empty() ? 0.0 : sum / double(p.samples.size()))) << "\n";
                }
                return 0;
            }
            // --collection-audio-test SECONDS [FROM]: plays the imported menu's music (from FROM seconds in) and its three
            // sounds through the menu's own mixer for SECONDS, without a window (the audio check: with SDL's disk
            // driver the output lands in a file).
            if (args[0] == "--collection-audio-test" && (args.size() == 2 || args.size() == 3)) {
                namespace col = cane::collection;
                const cane::json menu = col::ps3menu::readMenu(backend.locations.user);
                if (menu.is_null()) throw std::runtime_error("The Collection menu is not imported");
                const auto dir = col::ps3menu::menuDir(backend.locations.user);
                auto load = [&](const std::string& rel, bool loops) -> col::PcmPtr {
                    col::Pcm p = col::decodeWav(col::readBytes(dir / cane::path(rel)));
                    if (p.samples.empty()) throw std::runtime_error("Cannot read " + rel);
                    p.loops = loops, p.loopStart = 0, p.loopEnd = p.frames();
                    return std::make_shared<const col::Pcm>(std::move(p));
                };
                const auto& audio = menu.at("audio");
                const auto music = load(audio.at("music").at(0).get<std::string>(), true);
                std::vector<col::PcmPtr> sounds;
                for (const char* key : {"move", "select", "cancel"}) sounds.push_back(load(audio.at(key).get<std::string>(), false));
                col::Audio out;
                if (!out.open()) {
                    std::cout << "no audio output\n";
                    return 0;
                }
                out.setVolumes(1.0f, 1.0f);
                out.playMusic(music, 0.05f);
                if (args.size() == 3) out.seekMusic(std::stod(args[2]));
                const double seconds = std::stod(args[1]);
                const auto start = std::chrono::steady_clock::now();
                size_t next = 0;
                for (;;) {
                    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    if (t >= seconds) break;
                    if (next < sounds.size() && t >= 0.5 * double(next + 1)) out.playSound(sounds[next++]);
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                std::cout << "played " << seconds << " s: music " << music->frames() << " frames at " << music->rate << " Hz, " << next << " sounds\n";
                return 0;
            }
            if (args[0] == "--collection-remove" && args.size() == 1) {
                cane::collection::ps3menu::removeMenu(backend.locations.user);
                return 0;
            }
            // --collection: the Collection Style Launcher (collection/collection.h); the SafeHouse launcher when the menu
            // is not imported.
            if (args[0] == "--collection" && args.size() == 1) return takeTurns(backend, collectionDesktop(backend, nullptr, {}), true);
            std::cout << "safehouse [--install ISO | --install-GAME=ISO... | --verify [GAME] [--region R] | --play [GAME] [--region R] | --play-vr sly2 |\n"
                         "           --installs |\n"
                         "           --add-to-steam GAME | --steam-status | --add-desktop-shortcut GAME [--menu] | --desktop-shortcut-status |\n"
                         "           --install-dir [FOLDER|default] | --move-install GAME FOLDER [--region R] |\n"
#ifdef CANE_LAUNCHER_SOURCE_BUILD
                         "           --build-source CHECKOUT |\n"
#endif
                         "           --pick-file [FOLDER] | --pick-folder [FOLDER] |\n"
                         "           --languages sly2|sly3 [--import DISC_IMAGE | --share REGION | --remove NAME] |\n"
                         "           --import-ps3-hd GAME SOURCE [png] | --ps3-hd GAME [on|off|remove] | --version | --check-update | --update |\n"
                         "           --collection | --collection-import SOURCE | --collection-remove | --collection-status]\n"
                         "GAME: sly1 (default), sly2 or sly3 (--add-to-steam / --add-desktop-shortcut: also collection). R: usa, europe, japan, korea (default: the region selected in the launcher)\n";
            return args[0] == "--help" ? 0 : 1;
        }
        const int code = takeTurns(backend, desktop(backend, nullptr, {}), false);
        cane::startup::finish("the launcher closed");
        finishUpdate(backend);
        return code;
    } catch (const std::exception& e) {
        cane::startup::finish((std::string("FAILED: ") + e.what()).c_str());
        std::cerr << cane::brand::launcherDescription << ": " << e.what() << std::endl;
#ifdef _WIN32
        if (interactive)
            MessageBoxW(nullptr, cane::path(e.what()).c_str(), cane::path(cane::brand::launcherDescription).c_str(), MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
}

#if defined(_WIN32) && defined(CANE_GUI_SUBSYSTEM)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return main(0, nullptr); }
#endif
