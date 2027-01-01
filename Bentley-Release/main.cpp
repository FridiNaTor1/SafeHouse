// Bentley-Release: Bentley's Hackpack as a native port. main() follows the PS3 executable's main (0x32ffa8):
// config -> ParseCommandLine -> ApeCore_Init(1) -> mount the data -> the shaders -> ApeCore_Init(-2) -> the render
// thread -> LoadingScreen_Begin -> Game_Init -> LoadingScreen_End -> the main loop -> Game_Shutdown.
// The structure, what is ported and the address map: Bentley-Release/notes/ENGINE.md.
#include "agl/bentley_agl.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <GLFW/glfw3.h>

#include "../platform/gpu_choice.h"
#include "game/save.h"
#include "../ape-common/agl/render2d.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#include "vulkan/vk_game.h"
#endif
#include "ape/ape.h"
#include "ape/apefs.h"
#include "ape/core.h"
#include "agl/headless.h"
#include "frame_loop.h"
#include "perfzones.h"
#include "ape/tune.h"
#include "game/display.h"
#include "game/game.h"
#include "game/leakcheck.h"
#include "hackpack_settings.h"
#include "monitor_select.h"
#include "platform.h"
#include "../ape-common/minigames/hackpack_guest.h"
#include "pad_input.h"
#include "input_script.h"

int EngineSelftest();   // selftest.cpp
namespace game::tilt { int Selftest(); }   // game/tilt.cpp
namespace game {   // game/devtools.cpp
int Dev_DumpLevelXmbs(const std::string& level, const std::string& outDir);
int Dev_DumpLevelScene(const std::string& level, const std::string& file);
}

#if BENTLEY_AGL
namespace world {   // world/havok_bench.cpp
int Dev_BenchHavok(const std::string& level, const std::string& out);
int Dev_BenchLoad(const std::string& level, const std::string& out);   // world/load_bench.cpp
}
#endif
namespace {

void usage() {
    std::printf(
        "Bentley-Release (Bentley's Hackpack, in development)\n"
        "  --data-dir DIR      the installation (installations/hackpack: installation.json + data/)\n"
        "  --user-dir DIR      settings and saves (Settings.ini, Saves/)\n"
        "  --boot-trace FILE   log the boot's key calls (compare with RPCS3: tools/hackpack/hp_boot_compare.py)\n"
        "  --frames N          quit after N frames of the main loop\n"
        "  --screenshot F.ppm  with --frames: the last frame as a PPM\n"
        "  --loading-screenshot F.ppm  the loading screen's first frame as a PPM\n"
        "  --hidden            no visible window\n"
        "  --headless          no window system and no GPU: software Vulkan (lavapipe) offscreen, --hidden --fixed-step,\n"
        "                      shots as PNG (also BENTLEY_HEADLESS=1; notes/ENGINE.md \"Headless test mode\")\n"
        "  --shot-format F     png or ppm: the --shots files (default ppm; png when headless)\n"
        "  --headless-selftest the headless renderer on a synthetic frame (ctest bentley-headless)\n"
        "  --fixed-step        a fixed 1/59.94 s per frame, unpaced (comparisons with the reference rig)\n"
        "  --input SPEC        scripted pad presses: \"start@1100,cross@1300+6\" (main-loop frames, held 6 by default)\n"
        "  --shots SPEC        screenshots at frames: \"title@1200,menu@1400\" -> <shot-dir>/shot_<label>.ppm (.png)\n"
        "  --shot-dir DIR      where --shots go (default .)\n"
        "  --level NAME        straight into a minigame stage after the boot (SystemCrackerA .. T; developers)\n"
        "  --language NAME     the language (Settings.ini [Language] Language: English, French, EnglishUk ...)\n"
        "  --size WxH          the window's size (screenshots at other shapes: 2560x720 is 32:9)\n"
        "  --language-menu     the language menu before the legal screens (the game's Game.LanguageSelectEnabled)\n"
        "  --tuning-selftest   check the tuning registry and the XMB runtime against the install, then quit\n"
        "  --engine-selftest   the engine core on synthetic data (ctest bentley-engine)\n"
        "  --save-new FILE     a new game's save block (save.dat) to FILE (developers)\n"
        "  --tilt-selftest     Spark Runner's tilt maths and inputs (ctest bentley-tilt)\n"
        "  --dump-level-xmbs LEVEL DIR  write the XMB documents of a level's packs as text (LEVEL a path: one loose XMB; developers)\n"
        "  --view-level NAME   the render layer's viewer (a level's scene; RENDER.md \"Viewer\")\n"
        "  --bench-havok LEVEL OUT  a level's Havok data: load / decode / sampling costs, results to OUT.* (developers)\n"
        "  --bench-load LEVEL OUT   a level's load for drawing: phases, memory, GPU bytes; OUT.level.txt (developers)\n"
        "  --leak-check N      run N frames (with --level), sample the resource counters, fail if one grows (headless;\n"
        "                      notes/ENGINE.md \"Resource lifetime / leak check\"); --leak-every N (60), --leak-warmup N\n"
        "                      (600), --leak-loads N (stage <-> arcade N times instead), --leak-report FILE (CSV)\n"
        "  --draw-every N      draw one frame in N (developers: long CPU-side runs on a software renderer)\n");
}

game::leak::Options leakOpt;
int g_drawEvery = 1;

// ParseCommandLine 0x32fb38 (the PS3's took the level / job to start; ours the launcher's runtime contract)
int parseCommandLine(int argc, char** argv, std::string* command) {
    ape::ApeCoreConfig& c = ape::Config();
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (!std::strcmp(a, "--data-dir")) c.dataDir = next();
        else if (!std::strcmp(a, "--user-dir")) c.userDir = next();
        else if (!std::strcmp(a, "--boot-trace")) c.bootTrace = next();
        else if (!std::strcmp(a, "--frames")) c.frames = std::atoi(next());
        else if (!std::strcmp(a, "--screenshot")) c.screenshot = next();
        else if (!std::strcmp(a, "--loading-screenshot")) c.loadingScreenshot = next();
        else if (!std::strcmp(a, "--hidden")) c.hidden = true;
        else if (!std::strcmp(a, "--headless")) {}   // (main: ape::Headless_Setup before anything starts)
        else if (!std::strcmp(a, "--env")) next();   // (main: set before anything starts)
        else if (!std::strcmp(a, "--headless-selftest")) *command = "headless-selftest";
        else if (!std::strcmp(a, "--shot-format")) c.shotFormat = next();
        else if (!std::strcmp(a, "--fixed-step")) c.fixedStep = true;
        else if (!std::strcmp(a, "--input")) c.input = next();
        else if (!std::strcmp(a, "--shots")) c.shots = next();
        else if (!std::strcmp(a, "--shot-dir")) c.shotDir = next();
        else if (!std::strcmp(a, "--language")) c.language = next();
        else if (!std::strcmp(a, "--language-menu")) c.languageMenu = true;
        else if (!std::strcmp(a, "--size")) {
            int w = 0, h = 0;
            if (std::sscanf(next(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0) c.width = w, c.height = h;
        }
        else if (!std::strcmp(a, "--level")) c.startLevel = next();
        else if (!std::strcmp(a, "--leak-check")) leakOpt.frames = std::atoi(next());
        else if (!std::strcmp(a, "--leak-every")) leakOpt.every = std::atoi(next());
        else if (!std::strcmp(a, "--leak-warmup")) leakOpt.warmup = std::atoi(next());
        else if (!std::strcmp(a, "--leak-loads")) leakOpt.loads = std::atoi(next());
        else if (!std::strcmp(a, "--leak-report")) leakOpt.report = next();
        else if (!std::strcmp(a, "--draw-every")) g_drawEvery = std::max(1, std::atoi(next()));
        else if (!std::strcmp(a, "--guest-stage")) *command = std::string("guest-stage\n") + next();
        else if (!std::strcmp(a, "--tuning-selftest")) *command = "tuning-selftest";
        else if (!std::strcmp(a, "--engine-selftest")) *command = "engine-selftest";
        else if (!std::strcmp(a, "--tilt-selftest")) *command = "tilt-selftest";
        else if (!std::strcmp(a, "--save-new")) *command = std::string("save-new\n") + next();
        else if (!std::strcmp(a, "--dump-level-xmbs")) {
            const std::string level = next();
            *command = "dump-level-xmbs\n" + level + "\n" + next();
        } else if (!std::strcmp(a, "--dump-level-scene")) {
            const std::string level = next();
            *command = "dump-level-scene\n" + level + "\n" + next();
        } else if (!std::strcmp(a, "--bench-havok")) {
            const std::string level = next();
            *command = "bench-havok\n" + level + "\n" + next();
        } else if (!std::strcmp(a, "--bench-load")) {
            const std::string level = next();
            *command = "bench-load\n" + level + "\n" + next();
        }
        else if (!std::strcmp(a, "--help") || !std::strcmp(a, "-h")) return usage(), 1;
        else std::fprintf(stderr, "Bentley-Release: unknown option %s (ignored)\n", a);
    }
    if (leakOpt.frames > 0 || leakOpt.loads > 0) {
        // the leak check: never on the GPU (a leak test that leaks GPU memory stalled the machine once: 2026-11-25), never
        // on the player's own install unless it is named: 77 (skipped) without the headless mode or an install
        const char* hl = std::getenv("BENTLEY_HEADLESS");
        const char* gpu = std::getenv("BENTLEY_LEAK_GPU");
        if (!(hl && *hl && std::strcmp(hl, "0") != 0) && !(gpu && *gpu && std::strcmp(gpu, "0") != 0)) {
            std::fprintf(stderr, "leak-check: needs the headless mode (--headless; BENTLEY_LEAK_GPU=1 for a GPU run): skipped\n");
            return 77;
        }
        if (c.dataDir.empty())
            if (const char* inst = std::getenv("BENTLEY_INSTALL"); inst && *inst) c.dataDir = inst;
        if (c.dataDir.empty()) {
            std::fprintf(stderr, "leak-check: no install (--data-dir or BENTLEY_INSTALL): skipped\n");
            return 77;
        }
        c.hidden = true, c.fixedStep = true;
        if (leakOpt.loads > 0) leakOpt.frames = 0;
        game::leak::Configure(leakOpt);
    }
    if (c.dataDir.empty()) c.dataDir = cane::utf8(cane::dataDirectory());
    if (ape::Headless()) {
        // (headless: nothing to show and a slow software renderer: the clock steps 1/59.94 s per frame, so the same
        // frame numbers give the same pictures as a --fixed-step GPU run)
        c.hidden = true, c.fixedStep = true;
        if (c.shotFormat.empty()) c.shotFormat = "png";
    }
    if (c.shotFormat.empty()) c.shotFormat = "ppm";
    return 0;
}

bool mountData(std::string* why) {
    // ApeFs_MountEdatArchive("Sly4HackPack.psarc.edat") on the PS3: our install instead
    ape::TraceCall("ApeFs_MountEdatArchive", "%s", ape::Config().dataDir.c_str());
    if (!ape::Fs().Mount(cane::path(ape::Config().dataDir), why)) return false;
#if BENTLEY_AGL
    // the engine's default texture 3, "MEM:Falloff.Bmp" (FUN_003e7aac: the executable's 16 x 8 BMP, the installer's
    // data/mem/): SlyCharacter2's falloff ramp where a material has none (C8e69f8::vf04 -> FUN_003c92f8(3))
    if (auto f = ape::Fs().Open("MEM:Falloff.Bmp", "rb")) {
        const std::vector<uint8_t>& b = f->Data();
        auto u16 = [&](size_t o) { return uint32_t(b[o] | b[o + 1] << 8); };
        auto u32 = [&](size_t o) { return u16(o) | u16(o + 2) << 16; };
        if (b.size() >= 54 && b[0] == 'B' && b[1] == 'M' && u16(28) == 24) {
            const int w = int(u32(18)), h = int(u32(22));
            const size_t off = u32(10), pitch = (size_t(w) * 3 + 3) & ~size_t(3);
            if (w > 0 && h > 0 && w <= 256 && h <= 256 && off + pitch * size_t(h) <= b.size()) {
                std::vector<uint8_t> rgba(size_t(w * h * 4));
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        const uint8_t* q = &b[off + pitch * size_t(h - 1 - y) + size_t(x) * 3];   // (bottom-up BGR)
                        uint8_t* o = &rgba[size_t((y * w + x) * 4)];
                        o[0] = q[2], o[1] = q[1], o[2] = q[0], o[3] = 255;
                    }
                agl::SetDefaultFalloff(w, h, rgba.data());
            }
        }
    } else {
        ape::Log("no data/mem/Falloff.Bmp in the install (an install from before asset version 7: Play in the launcher updates it; the characters' default falloff ramp stays white)");
    }
#endif
    return true;
}

void writeShot(const std::string& file) {
    int w = 0, h = 0;
    std::string rgb;
    if (!r2d::ReadPixels(&w, &h, &rgb)) return;
    ape::WriteImage(file, w, h, rgb);
}

// --tuning-selftest: the registry (the original's 1,735 variables), Tuning.xmb over it, the XMB getters
int tuningSelftest() {
    std::string why;
    if (!mountData(&why)) return std::fprintf(stderr, "%s\n", why.c_str()), 2;
    auto& reg = ape::Tune_Registry();
    int bad = 0;
    if (reg.size() != 1735) std::fprintf(stderr, "registry: %zu variables (want 1735)\n", reg.size()), ++bad;
    for (const auto& v : reg)
        if (ape::HashName(v.key) != v.hash) ++bad;
    ape::TuneVar* zoom = ape::Tune_Find("Game.LoadingScreen.ZoomScale");
    if (!zoom || zoom->type != ape::TuneType::Float || zoom->f != 0.85f) std::fprintf(stderr, "ZoomScale default\n"), ++bad;
    if (!ape::Tuning_LoadXml("Scripts/Tuning.xml", false)) std::fprintf(stderr, "Tuning.xmb not loaded\n"), ++bad;
    ape::TuneVar* type = ape::Tune_Find("Game.Type");
    if (!type || type->i != -1) std::fprintf(stderr, "Game.Type\n"), ++bad;
    std::printf("tuning: %zu variables, %d problems\n", reg.size(), bad);
    return bad ? 1 : 0;
}

} // namespace

namespace {
// developers: --guest-stage LEVEL --data-dir <another game's install> (Sly 4's): the guest mode a host game uses for its
// minigames (ape-common/minigames/hackpack_guest.h) in this program's own window, for checks without the host
int guestStage(const std::string& level, const std::vector<std::pair<int, std::string>>& shots) {
    const ape::ApeCoreConfig& cfg = ape::Config();
    hackpack::guest::Options o;
    o.window = ape::ApeCore_Window();
    o.dataDir = cfg.dataDir, o.userDir = cfg.userDir, o.fixedStep = cfg.fixedStep;
    o.log = [](const std::string& line) { std::printf("%s\n", line.c_str()); };
    std::string why;
    if (!hackpack::guest::Begin(o, &why)) return std::fprintf(stderr, "guest: %s\n", why.c_str()), 2;
    // LEVEL (its own goals, or the MiniGames episode's job that plays it), or GOALS#GOAL (a job's run from that goal)
    hackpack::guest::Mission mission;
    if (const size_t hash = level.find('#'); hash != std::string::npos) mission.goalsPath = level.substr(0, hash), mission.firstGoal = level.substr(hash + 1);
    else mission.level = level;
    if (!hackpack::guest::StartMission(mission)) return std::fprintf(stderr, "guest: %s did not start\n", level.c_str()), 2;
    const ape::InputScript script(cfg.input);
    ape::PadInput pad;
    int result = 0;
    for (int frame = 0; cfg.frames <= 0 || frame < cfg.frames; ++frame) {
        glfwPollEvents();
        if (glfwWindowShouldClose(ape::ApeCore_Window())) break;
        pad.Read(ape::PadState{}, std::nullopt, &script, frame);
        const auto r = hackpack::guest::Update(1.0f / 60.0f, pad.State());
        int w = cfg.width, h = cfg.height;
        glfwGetFramebufferSize(ape::ApeCore_Window(), &w, &h);
        hackpack::guest::Draw(w, h);
        for (const auto& [f, label] : shots)
            if (f == frame) writeShot(cfg.shotDir + "/shot_" + label + "." + cfg.shotFormat);
        r2d::Present();
        if (r != hackpack::guest::Result::Running) {
            std::printf("guest: %s %s at frame %d, then \"%s\"\n", level.c_str(), r == hackpack::guest::Result::Won ? "won" : "left", frame,
                        hackpack::guest::NextGoal().c_str());
            result = r == hackpack::guest::Result::Won ? 0 : 1;
            break;
        }
    }
    hackpack::guest::End();
    ape::ApeCore_Shutdown();
    return result;
}

void setEnv(const std::string& name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name.c_str(), value);
#else
    setenv(name.c_str(), value, 1);
#endif
}
// (developers, BENTLEY_PERF=N: every N frames the frame's CPU time split into the game's update, the draw submission,
// the present (the Vulkan layer's submit + its wait for a swapchain image / an earlier frame: GPU-bound frames show
// up here) and the pacer's wait, and the wall-clock frame rate; Bentley-Release/notes/RENDER.md "Mobile / tile GPUs")
struct PerfLog {
    using clock = std::chrono::steady_clock;
    int every = 0, n = 0;
    double sum[5]{}, worst = 0;
    clock::time_point t0, start, mark;
    PerfLog() {
        const char* e = std::getenv("BENTLEY_PERF");
        every = e ? std::max(0, std::atoi(e)) : 0;
        start = mark = clock::now();
    }
    double cur[5]{};
    void begin() {
        if (!every) return;
        t0 = mark = clock::now();
        for (double& v : cur) v = 0;
    }
    void lap(int i) {
        if (!every) return;
        const auto now = clock::now();
        cur[i] = std::chrono::duration<double, std::milli>(now - mark).count();
        sum[i] += cur[i];
        mark = now;
    }
    void end() {
        if (!every) return;
        const auto now = clock::now();
        const double ms = std::chrono::duration<double, std::milli>(now - t0).count();
        worst = std::max(worst, ms);
        // (a frame over 25 ms (BENTLEY_PERF_SLOW) of work, not counting the pacer's wait: its split, to find hitches)
        static const double slow = [] { const char* e = std::getenv("BENTLEY_PERF_SLOW"); return e ? std::atof(e) : 25.0; }();
        if (ms - cur[3] > slow)
            std::printf("perf: slow frame %.2f ms: update %.2f draw %.2f present %.2f\n", ms - cur[3], cur[0], cur[1], cur[2]);
        if (++n < every) return;
        const double wall = std::chrono::duration<double>(now - start).count();
        std::printf("perf: %.1f fps, frame %.2f ms (worst %.2f): update %.2f draw %.2f present %.2f pace %.2f\n", n / wall,
                    wall * 1000.0 / n, worst, sum[0] / n, sum[1] / n, sum[2] / n, sum[3] / n);
        if (ape::perf::On()) {
            std::printf("perf zones:");
            for (int z = 0; z < ape::perf::Count; ++z) std::printf(" %s %.2f", ape::perf::ZoneName(z), ape::perf::Sums()[z] / n), ape::perf::Sums()[z] = 0;
            std::printf("\n");
        }
        std::fflush(stdout);
        n = 0, worst = 0, start = now;
        for (double& v : sum) v = 0;
    }
};
}  // namespace

#if defined(__SWITCH__)
#include "switch/runtime.h"
static int RunBentley(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
    // (--env NAME=VALUE: an environment variable for this run, before anything reads it: the developers' BENTLEY_* /
    // SLY2N_* switches on platforms where a process gets no environment of its own, e.g. an Android debug start)
    for (int i = 1; i + 1 < argc; ++i)
        if (!std::strcmp(argv[i], "--env"))
            if (const char* eq = std::strchr(argv[i + 1], '='); eq && eq != argv[i + 1])
                setEnv(std::string(argv[i + 1], size_t(eq - argv[i + 1])), eq + 1);
    // the headless test mode (ape/headless.h): its environment before GLFW or the Vulkan loader start
    if (ape::Headless_Requested(argc, argv)) {
        std::string why;
        if (!ape::Headless_Setup(&why)) {
            bool selftest = false;
            for (int i = 1; i < argc; ++i) selftest |= !std::strcmp(argv[i], "--headless-selftest");
            if (selftest) return std::printf("headless selftest: skipped (%s)\n", why.c_str()), 77;
            return std::fprintf(stderr, "Bentley-Release: --headless: %s\n", why.c_str()), 2;
        }
        std::printf("Headless: GLFW null platform, Vulkan on %s\n", ape::Headless_Icd().c_str());
    }
#if BENTLEY_AGL
    // the render layer's viewer mode (Bentley-Release/notes/RENDER.md "Viewer"): a level's static scene, no engine
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--view-level")) return agl::ViewerMain(argc, argv);
#endif
    std::string command;
    if (const int rc = parseCommandLine(argc, argv, &command); rc) return rc == 1 ? 0 : rc;
    ape::ApeCoreConfig& cfg = ape::Config();
    if (!cfg.bootTrace.empty()) ape::TraceOpen(cfg.bootTrace.c_str());
    if (command == "tuning-selftest") return tuningSelftest();
    if (command == "engine-selftest") return EngineSelftest();
    if (command == "tilt-selftest") return game::tilt::Selftest();
    if (command == "headless-selftest") return ape::Headless_Selftest();
    if (command.rfind("save-new\n", 0) == 0) {
        // a new game's save block (FUN_00079fd0) to a file: the layout checks against the original's (notes/PROGRESS.md)
        game::save::New();
        const std::vector<uint8_t>& b = game::save::Data();
        std::ofstream f(cane::path(command.substr(9)), std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
        return f ? 0 : 2;
    }
    if (command.rfind("dump-level-xmbs\n", 0) == 0) {
        std::string why;
        if (!mountData(&why)) return std::fprintf(stderr, "%s\n", why.c_str()), 2;
        const size_t a = command.find('\n'), b = command.find('\n', a + 1);
        return game::Dev_DumpLevelXmbs(command.substr(a + 1, b - a - 1), command.substr(b + 1));
    }
    if (command.rfind("dump-level-scene\n", 0) == 0) {
        std::string why;
        if (!mountData(&why)) return std::fprintf(stderr, "%s\n", why.c_str()), 2;
        const size_t a = command.find('\n'), b = command.find('\n', a + 1);
        return game::Dev_DumpLevelScene(command.substr(a + 1, b - a - 1), command.substr(b + 1));
    }
#if BENTLEY_AGL
    if (command.rfind("bench-havok\n", 0) == 0) {
        std::string why;
        if (!mountData(&why)) return std::fprintf(stderr, "%s\n", why.c_str()), 2;
        const size_t a = command.find('\n'), b = command.find('\n', a + 1);
        return world::Dev_BenchHavok(command.substr(a + 1, b - a - 1), command.substr(b + 1));
    }
    if (command.rfind("bench-load\n", 0) == 0) {
        std::string why;
        if (!mountData(&why)) return std::fprintf(stderr, "%s\n", why.c_str()), 2;
        const size_t a = command.find('\n'), b = command.find('\n', a + 1);
        return world::Dev_BenchLoad(command.substr(a + 1, b - a - 1), command.substr(b + 1));
    }
#endif

    // Settings.ini (the PC options; the launcher's Settings page writes the same file)
    auto settings = cane::settings::hackpackDefaults();
    if (!cfg.userDir.empty()) {
        // (the renderer's start marker and pipeline cache too: beside the program they cannot be written in an installed copy)
        cane::userOverride = cane::absolutePath(cane::path(cfg.userDir));
        std::error_code ec;
        std::filesystem::create_directories(cane::path(cfg.userDir), ec);
        // (also an older file once it is upgraded: platform/hackpack_settings.h hackpackUpgrade)
        bool upgraded = false;
        if (cane::settings::loadHackpack(cane::path(cfg.userDir), settings, nullptr, &upgraded) != cane::settings::Sly2Load::Ok || upgraded)
            cane::settings::saveHackpack(cane::path(cfg.userDir), settings);
    }
    cfg.windowMode = settings.system.windowMode;
    cfg.vsync = settings.system.vsyncEnabled != 0;
    cfg.renderer = settings.system.renderer;
    // the PC display options (game/display.h, Sly 2's keys): applied once the window is open
    game::display::Options dopt;
    dopt.windowMode = settings.system.windowMode;
    dopt.monitor = cane::monitor::load(settings.system.monitor);
    dopt.vsync = cfg.vsync;
    dopt.frameRate = settings.system.frameRate;
    dopt.aspectMode = settings.system.aspectMode;
    dopt.hudPlacement = settings.hudPlacement;
    game::display::Load(dopt);
    cfg.audioOutput = settings.game.outputDevice;
    cfg.volumes[0] = settings.system.soundEffectsVolume, cfg.volumes[1] = settings.system.musicVolume;
    cfg.volumes[2] = settings.system.dialogueVolume;
#if BENTLEY_AGL
    // [Graphics] Edge Smoothing: our morphological AA (the original's MLAA look, the default) or Off; a Hackpack key the
    // shared schema does not know, so it lives in the file's kept keys (written once with the default)
    if (const std::string* aa = settings.unknown.find("Graphics", "Edge Smoothing"))
        agl::SetDefaultAntiAlias(agl::AntiAliasFromName(*aa));
    else if (!cfg.userDir.empty()) {
        settings.unknown.set("Graphics", "Edge Smoothing", "Morphological");
        cane::settings::saveHackpack(cane::path(cfg.userDir), settings);
    }
    // the display options (Sly 2's keys: [Graphics] Internal Resolution / Anti-Aliasing, [Display] Upscaling...; RENDER.md
    // "Internal resolution, upscaling, MSAA") and the game's Brightness (the Options page's slider, 0..100: the output gamma)
    agl::SetDisplayOptions(game::display::AglOptions(settings));
    if (cane::settings::hackpackLod0(settings)) agl::Debug().lod0 = true;
    if (const std::string* b = settings.unknown.find("Graphics", "Brightness")) agl::SetBrightness(float(std::atof(b->c_str())) / 100.0f);
#endif
    for (int i = 0; i < 16; ++i) cfg.keyboardBindings[i] = settings.system.keyboardBindings[i];
    for (int i = 0; i < 16; ++i) cfg.gamepadBindings[i] = settings.system.gamepadBindings[i];
    cfg.promptStyle = settings.system.promptStyle;
    ape::SetControllerVibration(settings.system.controllerVibration != 0);
    cfg.alwaysOriginalPsPrompts = settings.system.alwaysOriginalPsPrompts;
    if (cfg.language.empty()) cfg.language = settings.game.language;   // (--language wins)
    // --shots: label@frame
    std::vector<std::pair<int, std::string>> shots;
    for (size_t i = 0; i < cfg.shots.size();) {
        size_t e = cfg.shots.find(',', i);
        if (e == std::string::npos) e = cfg.shots.size();
        const std::string item = cfg.shots.substr(i, e - i);
        if (const size_t at = item.find('@'); at != std::string::npos) shots.emplace_back(std::atoi(item.c_str() + at + 1), item.substr(0, at));
        i = e + 1;
    }

    if (!ape::ApeCore_Init(1)) return 3;
    if (command.rfind("guest-stage\n", 0) == 0) return guestStage(command.substr(12), shots);
    game::display::Apply(ape::ApeCore_Window());
#if BENTLEY_AGL
    ape::Headless_Verify("the window", cane::vkgame::DeviceName());
#endif
    ape::SysUtil_CheckCallback();
    if (!ape::SysUtil_Continue()) return 0;
    // SysModules_Load(0x20000): the PRX modules (no equivalent)
    std::string why;
    if (!mountData(&why)) {
        std::fprintf(stderr, "Bentley-Release: %s\n", why.c_str());
        ape::ApeCore_Shutdown();
        return game::leak::Enabled() ? 77 : 2;   // (the leak check without a usable install: skipped)
    }
    // ApeZip_Open("System\\Shaders.Zip") + RamDisk_Create: the RSX shaders; the renderer has its own
    ape::TraceCall("ApeZip_Open", "System\\Shaders.Zip");
    ape::ApeCore_Init(-2);
    // AglRenderThread_Create 0x3dce8c: no separate render thread
    game::Game& g = game::TheGame();
    game::LoadingScreen_Begin(true);
    ape::SysUtil_CheckCallback();
    if (!ape::SysUtil_Continue()) return game::LoadingScreen_End(), ape::ApeCore_Shutdown(), 0;
    game::Game_Init(g);
    game::LoadingScreen_End();
    ape::AppState_Set(ape::App_Starting);

    // the main loop: one game frame per vsync (the PS3's 59.94 Hz; the clock's dt follows real time like the original)
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    PerfLog perf;
    ape::RunFrameLoop(cfg.frames, {
        .poll = [&] {
            const int state = ape::AppState_Get();
            if (state != ape::App_Starting && state != ape::App_Running && state != ape::App_SystemMenu)
                return ape::FrameAction::Stop;
#if defined(__ANDROID__) || defined(CANE_IOS)
            // Update focus while the backgrounded app waits for its surface to return.
            if (GLFWwindow* win = ape::ApeCore_Window(); win && glfwGetWindowAttrib(win, GLFW_ICONIFIED)) {
                ape::SysUtil_CheckCallback();
                if (!ape::SysUtil_Continue()) return ape::FrameAction::Stop;
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
                ape::ApeCore_Update(2);
                return ape::FrameAction::Idle;
            }
#endif
            return ape::FrameAction::Run;
        },
        .update = [&](int frame) {
            perf.begin();
            game::Game_RunFrame(g);
            game::Game_Update(g, 2);
            ape::ApeCore_Update(2);
            r2d::FrameSync(2);
            perf.lap(0);
            // BENTLEY_AGL_DRAWDUMP requests a draw dump at every --shots frame.
            static const char* dumpDir = std::getenv("BENTLEY_AGL_DRAWDUMP");
            bool capture = false;
            for (const auto& [f, label] : shots) {
                if (f != frame) continue;
                capture = true;
                if (dumpDir && *dumpDir) agl::RequestDrawDump(std::string(dumpDir) + "/draws_" + label + ".json");
            }
            static const int drawEnv = [] {
                const char* value = std::getenv("BENTLEY_DRAW_EVERY");
                return value ? std::max(1, std::atoi(value)) : 1;
            }();
            return ape::FrameDraw{std::max(g_drawEvery, cfg.fixedStep ? drawEnv : 1), capture};
        },
        .draw = [&] { game::Game_Draw(g); },
        .afterDraw = [&](int frame) {
            perf.lap(1);
            for (const auto& [f, label] : shots)
                if (f == frame) writeShot(cfg.shotDir + "/shot_" + label + "." + cfg.shotFormat);
            return !game::leak::Enabled() || !g.app || game::leak::Frame(*g.app, frame);
        },
        .present = [&](ape::FramePresentation reason) {
            const bool regular = reason == ape::FramePresentation::Regular;
            if (reason == ape::FramePresentation::LimitReached && !cfg.screenshot.empty())
                writeShot(cfg.screenshot);
            if (regular) ape::TraceCall("Agl_Present");
            r2d::Present();
            if (!regular) return;

            perf.lap(2);
            if (cfg.fixedStep) {
                perf.end();
            } else if (!cfg.hidden) {
                game::display::Pace();   // Settings.ini [Display] Frame Rate Limit
                perf.lap(3);
                perf.end();
            } else {
                next += std::chrono::microseconds(16683);   // 1/59.94 s for a hidden window
                const auto now = clock::now();
                if (next > now) std::this_thread::sleep_until(next);
                else next = now;
            }
        },
    });
    ape::Headless_Verify("the end of the run");
    const int rc = game::leak::Enabled() ? game::leak::Finish() : 0;
    game::Game_Shutdown(g, 1);
    ape::ApeCore_Shutdown();
    ape::TraceClose();
    return rc;
}


#if defined(__SWITCH__)
namespace {
bool BentleyInstalled(const std::string& folder) {
    std::error_code error;
    return std::filesystem::is_regular_file(cane::path(folder) / "data" / "index.hpi", error);
}
}
extern "C" const CaneSwitch::Game cane_game_hackpack = {
    "hackpack", "Bentley's Hackpack", BentleyInstalled, nullptr, RunBentley, nullptr
};
#endif
