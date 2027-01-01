// Sly4-Release: Sly Cooper: Thieves in Time as a native port on the shared Sanzaru engine (ape-common), running the
// user's installed copy (installations/sly4, installed by the launcher from the user's disc). main() reads the command
// line (Bentley-Release's conventions), opens the window and the renderer, mounts the installation and runs GameApp
// (game/) one frame at a time. The structure and the milestones: notes/PLAN.md.
#include "../platform/gpu_choice.h"
#include "game/data.h"
#include "game/game.h"
#include "game/input.h"
#include "game/localcoop.h"
#include "game/options.h"
#include "game/pcsettings.h"
#include "game/rumble.h"
#include "game/motion.h"
#include "game/save.h"
#include "game/perfprobe.h"
#include "perfzones.h"
#include "audio/scream.h"

#include "agl/agl.h"
#include "agl/headless.h"
#include "diagnostics.h"
#include "gl_context.h"
#include "glfw_platform.h"
#include "input_script.h"
#include "platform.h"
#include "vk_game.h"
#if CANE_VULKAN
#include "gl_vulkan.h"
#endif

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace cane::sly4 {
class Assets;
int Dev_DumpXmb(const Assets& archive, const std::string& member);   // game/devtools.cpp
int Dev_ListMembers(const Assets& archive, const std::string& text);
int Dev_DumpCooked(const Assets& archive, const std::string& member);
}

namespace {

using cane::sly4::Config;

void usage() {
    std::printf(
        "Sly4-Release (Sly Cooper: Thieves in Time, in development)\n"
        "  --data-dir DIR      the installation (installations/sly4: installation.json, SLY4.PSARC, MOVIES/)\n"
        "  --user-dir DIR      settings and saves (sly4-options.ini)\n"
        "  --headless          no window system and no GPU: software Vulkan (lavapipe) offscreen, --hidden --fixed-step,\n"
        "                      shots as PNG (also SLY4_HEADLESS=1)\n"
        "  --hidden            no visible window\n"
        "  --fixed-step        a fixed 1/60 s per frame, unpaced (comparisons with the RPCS3 reference)\n"
        "  --size WxH          the window's size (2560x720 is 32:9)\n"
        "  --frames N          quit after N frames\n"
        "  --input SPEC        scripted pad presses: \"start@1100,cross@1300+6\" (frames, held 6 by default)\n"
        "  --input-file FILE   the same, one entry a line (the route pilot's recording, game/pilot.h)\n"
        "  --shots SPEC        screenshots at frames: \"title@1200,menu@1400\" -> <shot-dir>/<label>.png\n"
        "  --shot-dir DIR      where --shots go (default .)\n"
        "  --skip-intro        straight to the title (no startup cards or movie)\n"
        "  --level PATH        straight into a level after the boot (the registry path: Paris/Streets; developers)\n"
        "  --job ID            the job run in that level (default: a new game's, Paris_Prologue; none: no job)\n"
        "  --goal NAME         start the job at that goal (\"Sly Tutorial: Movement\"; developers)\n"
        "  --trace FILE        a line per GameApp event (phases, menu focus, sounds)\n"
        "  --dump-render PREFIX@FRAME  the renderer's draw / post dumps of that frame as JSON (developers)\n"
        "  --env NAME=VALUE    an environment variable for this run (set before anything reads it)\n"
        "  --list-members TEXT the archive members whose path has TEXT, then quit (developers)\n"
        "  --dump-xmb MEMBER   print an installed XMB (or a cooked level's XMB resources) as text, then quit (developers)\n"
        "  --dump-cooked MEMBER print a cooked level's chunk tree (every item, its header name), then quit (developers)\n"
        "  --save-selftest DIR the save format's round trip, checksum and backup fallback in DIR, then quit (ctest)\n"
        "Environment: SLY4_HEADLESS=1, SLY4_HEADLESS_ICD=FILE (lavapipe's manifest), SLY4_RENDERER=vulkan|opengl\n");
}

void setEnv(const std::string& name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name.c_str(), value);
#else
    setenv(name.c_str(), value, 1);
#endif
}

// 1: --help, 2: a bad option
int parseCommandLine(int argc, char** argv, Config& c, std::vector<std::string>& runtime) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("Missing value for " + a);
            return argv[++i];
        };
        if (a == "--data-dir" || a == "--user-dir") runtime.push_back(a), runtime.push_back(next());
        else if (a == "--headless") c.headless = true;
        else if (a == "--hidden") c.hidden = true;
        else if (a == "--fixed-step") c.fixedStep = true;
        else if (a == "--skip-intro") c.skipIntro = true;
        else if (a == "--env") next();   // (main: set before anything starts)
        else if (a == "--size") {
            const std::string v = next();
            if (std::sscanf(v.c_str(), "%dx%d", &c.width, &c.height) != 2 || c.width < 16 || c.height < 16 ||
                c.width > 8192 || c.height > 4096)
                throw std::runtime_error("Expected WIDTHxHEIGHT after --size.");
        } else if (a == "--frames") c.frames = std::max(0, std::atoi(next().c_str()));
        else if (a == "--input") c.input = next();
        else if (a == "--input-file") {
            // (one entry a line: what the route pilot records, game/pilot.h)
            std::ifstream f(next());
            if (!f) throw std::runtime_error("Cannot read the --input-file.");
            for (std::string line; std::getline(f, line);)
                if (!line.empty() && line[0] != '#') c.input += (c.input.empty() ? "" : ",") + line;
        }
        else if (a == "--shots") {
            const std::string list = next();
            for (size_t start = 0; start < list.size();) {
                size_t end = list.find(',', start);
                if (end == std::string::npos) end = list.size();
                const std::string item = list.substr(start, end - start);
                const auto at = item.rfind('@');
                if (at == std::string::npos || at == 0) throw std::runtime_error("Expected LABEL@FRAME in --shots.");
                c.shots.emplace_back(std::atoi(item.c_str() + at + 1), item.substr(0, at));
                start = end + 1;
            }
        } else if (a == "--shot-dir") c.shotDir = cane::absolutePath(cane::path(next()));
        else if (a == "--trace") c.trace = cane::absolutePath(cane::path(next()));
        else if (a == "--level") c.level = next();
        else if (a == "--job") c.job = next();
        else if (a == "--goal") c.goal = next();
        else if (a == "--dump-xmb") c.dumpXmb = next();
        else if (a == "--dump-cooked") c.dumpCooked = next();
        else if (a == "--list-members") c.listMembers = next(), c.listing = true;
        else if (a == "--dump-render") {
            const std::string spec = next();
            const auto at = spec.rfind('@');
            if (at == std::string::npos || at == 0) throw std::runtime_error("Expected PREFIX@FRAME after --dump-render.");
            c.dumpFrame = std::atoi(spec.c_str() + at + 1);
            c.dumpPrefix = cane::absolutePath(cane::path(spec.substr(0, at)));
        } else if (a == "--help" || a == "-h") return usage(), 1;
        else return std::fprintf(stderr, "Sly4-Release: unknown option %s\n", a.c_str()), 2;
    }
    if (ape::Headless()) c.headless = true;
    if (c.headless) c.hidden = true, c.fixedStep = true;
    return 0;
}

void writeShot(GLFWwindow* window, const std::filesystem::path& file) {
    int w = 0, h = 0;
    std::string rgb;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (!agl::Read2D(window, &w, &h, &rgb) || !ape::WriteImage(cane::utf8(file), w, h, rgb))
        std::fprintf(stderr, "Sly4-Release: could not write %s\n", cane::utf8(file).c_str());
}

struct GlfwSession {
    GlfwSession() {
        if (!cane::initGlfw()) throw std::runtime_error("GLFW initialization failed.");
    }
    ~GlfwSession() { glfwTerminate(); }
};

struct Window {
    GLFWwindow* window = nullptr;
    explicit Window(const Config& c) {
        window = agl::OpenWindow({
            .width = c.width, .height = c.height, .visible = !c.hidden, .title = "Sly Cooper: Thieves in Time",
            .rendererEnvironment = "SLY4_RENDERER", .version = "sly4 dev", .renderer = cane::sly4::pc::Renderer(),
        });
        if (!window) throw std::runtime_error("Could not open the game window.");
    }
    ~Window() {
        cane::gl::DestroyContext(window);
        glfwDestroyWindow(window);
    }
};

struct Renderer {
    Renderer() {
        if (!agl::Init()) throw std::runtime_error("Could not initialize Agl.");
    }
    ~Renderer() { agl::Shutdown(); }
};

// (developers, SLY4_PERF=N, game/perfprobe.h) one "perf" trace line every N frames: the zones' average / maximum
// ms, the shared engine's render zones' average, the counts and the resident memory
void perfFrame(cane::sly4::GameApp& app, int frame, std::chrono::steady_clock::duration update) {
    namespace perf = cane::sly4::perf;
    static const int updateZone = perf::Id("update"), drawZone = perf::Id("draw");
    (void)drawZone;
    perf::Add(updateZone, std::chrono::duration<double, std::milli>(update).count());
    perf::EndFrame();
    static int frames = 0;
    if (++frames < perf::Every()) return;
    perf::Window& w = perf::Stats();
    std::string line;
    char buf[192];
    for (int z = 0; z < w.count; ++z) {
        std::snprintf(buf, sizeof buf, " %s %.2f/%.2f", w.names[z], w.sum[z] / frames, w.max[z]);
        line += buf;
        w.sum[z] = w.max[z] = 0;
    }
    line += " |";
    for (int z = 0; z < ape::perf::Count; ++z) {
        std::snprintf(buf, sizeof buf, " r.%s %.2f", ape::perf::ZoneName(z), ape::perf::Sums()[z] / frames);
        line += buf;
        ape::perf::Sums()[z] = 0;
    }
    // the Vulkan layer's side: the GPU's ms per frame (timestamps at each frame's first and last command), the ms
    // this thread waited for the GPU (a frame slot), the worker thread's recording CPU ms, the present call's ms and the
    // layer's counts per frame (draws, pipeline binds / creations, push-constant and push-descriptor updates, render
    // passes, submits)
#if CANE_VULKAN
    if (cane::vkgame::Active()) {
        static double gpu0 = 0, wait0 = 0, wall0 = 0, rec0 = 0;
        static uint32_t gpuFrames0 = 0;
        double gpu = 0, wait = 0, wall = 0, rec = 0;
        uint32_t gpuFrames = 0;
        CaneVk::FrameTimes(&gpu, &gpuFrames, &wait);
        CaneVk::WorkerCpuMs(&wall, &rec);
        const CaneVk::Stats st = CaneVk::TakeStats();
        std::snprintf(buf, sizeof buf, " | gpu %.2f wait %.2f worker %.2f/%.2f", gpuFrames > gpuFrames0 ? (gpu - gpu0) / (gpuFrames - gpuFrames0) : 0.0,
                      (wait - wait0) / frames, (wall - wall0) / frames, (rec - rec0) / frames);
        line += buf;
        std::snprintf(buf, sizeof buf, " vk draws %u pipes %u new %u pushes %u (%u B) dpush %u passes %u submits %u", st.draws / frames,
                      st.pipelines / frames, st.pipelinesCreated, st.pushes / frames, st.pushBytes / frames, st.descriptorPushes / frames,
                      st.renderPasses / frames, st.submits / frames);
        line += buf;
        gpu0 = gpu, wait0 = wait, wall0 = wall, rec0 = rec, gpuFrames0 = gpuFrames;
    }
#endif
    const perf::Counts& c = perf::Current();
    const scream::Counts sc = scream::GetCounts();
    long rssMb = 0;
#ifdef __linux__
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        long pages = 0, resident = 0;
        if (std::fscanf(f, "%ld %ld", &pages, &resident) == 2) rssMb = resident * 4096 / (1024 * 1024);
        std::fclose(f);
    }
#endif
    app.Trace("perf frame %d |%s | entities %ld directors %ld bodies %ld dynamic %ld awake %ld emitters %ld particles %ld "
              "sounds %d voices %d streams %d banks %d files %d (%zu MB) rss %ld MB",
              frame, line.c_str(), c.entities, c.directors, c.bodies, c.dynamic, c.awake, c.emitters, c.particles,
              sc.handlers, sc.voices, sc.streams, sc.banks, sc.files, sc.fileBytes >> 20, rssMb);
    frames = 0;
}

int run(Config& config, const std::vector<std::string>& runtime) {
    cane::configureRuntime(runtime);
    const auto root = cane::dataDirectory();
    const cane::sly4::Assets archive(root);
    const auto& manifest = archive.manifest();
    if (!config.dumpXmb.empty()) return cane::sly4::Dev_DumpXmb(archive, config.dumpXmb);
    if (!config.dumpCooked.empty()) return cane::sly4::Dev_DumpCooked(archive, config.dumpCooked);
    if (config.listing) return cane::sly4::Dev_ListMembers(archive, config.listMembers);
    std::cout << "Mounted the Sly 4 install with " << archive.fileCount() << " archive files.\n";

    // Settings.ini: the renderer before the window, the display options once it is open (game/pcsettings.h)
    cane::sly4::pc::Load();
    const GlfwSession glfw;
    const Window window(config);
    ape::Headless_Verify("the window", cane::vkgame::DeviceName());
    const Renderer renderer;
#if CANE_VULKAN
    if (cane::sly4::perf::On() && cane::vkgame::Active()) CaneVk::SetFrameTiming(true);   // (SLY4_PERF's GPU ms)
#endif
    cane::sly4::pc::Apply(window.window, config.hidden || config.headless);
    const std::optional<ape::InputScript> script =
        config.input.empty() ? std::nullopt : std::optional<ape::InputScript>(ape::InputScript(config.input));
    cane::sly4::GameInput input;
    cane::sly4::coop::Startup(cane::userDirectory(), input);   // (the local split screen's choice: game/localcoop.h)
    cane::sly4::rumble::Startup(config.headless);              // (the pads' motors: game/rumble.h)
    {
        cane::sly4::GameApp app(config, archive, root, manifest, window.window);
        app.Init();
        using clock = std::chrono::steady_clock;
        auto last = clock::now(), next = last;
        for (int frame = 0; config.frames <= 0 || frame < config.frames; ++frame) {
            if (cane::sly4::perf::On()) {   // (the whole frame's wall time, the last frame's into this window)
                static auto frameStart = clock::now();
                const auto now = clock::now();
                cane::sly4::perf::Add(cane::sly4::perf::Id("frame"), std::chrono::duration<double, std::milli>(now - frameStart).count());
                frameStart = now;
            }
            glfwPollEvents();
            if (glfwWindowShouldClose(window.window)) break;
            cane::sly4::pc::SampleMouse(config.headless ? nullptr : window.window);
            // (a 2-player minigame: seat 2 for a second device; the local split screen's seats; docs/COOP.md)
            input.SetPlayers(std::max(app.Players(), cane::sly4::coop::Players()));
            const ape::PadState& pad = input.Sample(config.headless ? nullptr : window.window,
                                                    script ? &*script : nullptr, frame);
            float dt = 1.0f / 60.0f;
            // (tests: SLY4_DT=a[,b...] steps by those frame times in turn: the frame-rate independence runs at an
            // uncapped rate, headless and repeatable)
            static const std::vector<float> testSteps = [] {
                std::vector<float> v;
                if (const char* e = std::getenv("SLY4_DT"))
                    for (const char* q = e; *q;) {
                        char* end = nullptr;
                        const float f = std::strtof(q, &end);
                        if (end == q) break;
                        if (f > 0) v.push_back(f);
                        q = *end == ',' ? end + 1 : end;
                    }
                return v;
            }();
            if (!testSteps.empty()) dt = testSteps[size_t(frame) % testSteps.size()];
            else if (!config.fixedStep) {
                const auto now = clock::now();
                dt = std::clamp(std::chrono::duration<float>(now - last).count(), 1.0f / 1000.0f, 0.1f);
                last = now;
            }
            // (developers: SLY4_FRAME_MS traces each frame's update and draw times in ms)
            static const bool frameMs = std::getenv("SLY4_FRAME_MS") != nullptr;
            // player 1's motion (the SIXAXIS's shake and tilt from the gyro, the stick or the mouse)
            // (a scripted --input run counts as a pad: its stick drives the stick fallbacks)
            cane::sly4::motion::Update(config.headless ? nullptr : window.window, pad, input.Player1Jid() >= 0 || script.has_value(), dt);
            const auto updateStart = clock::now();
            if (!app.Update(dt, pad, input.Player2())) break;
            const auto updateEnd = clock::now();
            if (cane::sly4::perf::On()) perfFrame(app, frame, updateEnd - updateStart);
            cane::sly4::rumble::Update(dt, input, app.Options().Value("Vibration") != 0);
            int width = config.width, height = config.height;
            glfwGetFramebufferSize(window.window, &width, &height);
            if (width <= 0 || height <= 0) continue;
            // (tests: SLY4_DRAW_EVERY=N with --fixed-step draws one frame in N, the shots' frames always; the long
            // headless autoplay routes)
            static const int drawEvery = [] {
                const char* e = std::getenv("SLY4_DRAW_EVERY");
                return e ? std::max(1, std::atoi(e)) : 1;
            }();
            if (config.fixedStep && drawEvery > 1 && frame % drawEvery != 0 &&
                std::none_of(config.shots.begin(), config.shots.end(), [&](const auto& s) { return s.first == frame; })) {
                agl::DiscardQueued();   // (this frame's queued triangles and projectors are not drawn: not piled onto the next)
                continue;
            }
            const bool dump = frame == config.dumpFrame;
            if (dump) {
                std::error_code ec;
                std::filesystem::create_directories(config.dumpPrefix.parent_path(), ec);
                const std::string prefix = cane::utf8(config.dumpPrefix);
                agl::RequestDrawDump(prefix + ".scene.json");
                agl::RequestDrawDump(prefix + ".hud.json", agl::DrawDumpPass::Hud);
                agl::RequestDrawDump(prefix + ".hud-overlay.json", agl::DrawDumpPass::HudOverlay);
                agl::RequestPostDump(prefix + ".post.json");
            }
            app.Draw(width, height);
            if (cane::sly4::perf::On())   // (counted into the next frame's window: a skipped draw counts 0)
                cane::sly4::perf::Add(cane::sly4::perf::Id("draw"), std::chrono::duration<double, std::milli>(clock::now() - updateEnd).count());
            if (frameMs)
                app.Trace("frame ms update %.2f draw %.2f", std::chrono::duration<float, std::milli>(updateEnd - updateStart).count(),
                          std::chrono::duration<float, std::milli>(clock::now() - updateEnd).count());
            if (dump) {
                agl::RequestDrawDump({});
                agl::RequestDrawDump({}, agl::DrawDumpPass::Hud);
                agl::RequestDrawDump({}, agl::DrawDumpPass::HudOverlay);
            }
            for (const auto& [at, label] : config.shots)
                if (at == frame) {
                    writeShot(window.window, config.shotDir / (label + ".png"));
                    app.Trace("shot %s", label.c_str());
                }
            {
                const auto presentStart = clock::now();
                agl::Present(window.window);
                if (cane::sly4::perf::On())   // (the present call: the swap / a frame slot's wait)
                    cane::sly4::perf::Add(cane::sly4::perf::Id("present"), std::chrono::duration<double, std::milli>(clock::now() - presentStart).count());
            }
            if (!config.hidden && !config.fixedStep) cane::sly4::pc::Pace();   // ([Display] Frame Rate Limit)
            if (config.hidden && !config.fixedStep) {
                // (a hidden window has no vsync: pace to 60 Hz)
                next += std::chrono::microseconds(16667);
                const auto now = clock::now();
                if (next > now) std::this_thread::sleep_until(next);
                else next = now;
            }
        }
        app.Shutdown();
        cane::sly4::rumble::Shutdown();
        // (present a few frames after the release: the Vulkan layer frees on frame retire)
        for (int i = 0; i < 3; ++i) {
            agl::Begin2D(window.window, config.width, config.height);
            agl::Present(window.window);
        }
    }
    ape::Headless_Verify("the end of the run", cane::vkgame::DeviceName());
    return EXIT_SUCCESS;
}

}  // namespace

int main(int argc, char** argv) {
    // (--env NAME=VALUE: an environment variable for this run, before anything reads it)
    for (int i = 1; i + 1 < argc; ++i)
        if (!std::strcmp(argv[i], "--env"))
            if (const char* eq = std::strchr(argv[i + 1], '='); eq && eq != argv[i + 1])
                setEnv(std::string(argv[i + 1], size_t(eq - argv[i + 1])), eq + 1);
    // (developers, SLY4_PERF also switches on the shared engine's render zones)
    if (std::getenv("SLY4_PERF") && !std::getenv("BENTLEY_PERF")) setEnv("BENTLEY_PERF", "1");
    // the headless test mode (ape-common/agl/headless.h): its environment before GLFW or the Vulkan loader start
    ape::Headless_SetPrefix("SLY4");
    // (developers: SLY4_CALL_TRACE=FILE: the shared engine's call trace, ape::TraceCall: directors' states, starts, scopes)
    if (const char* callTrace = std::getenv("SLY4_CALL_TRACE"); callTrace && *callTrace) ape::TraceOpen(callTrace);
    if (ape::Headless_Requested(argc, argv)) {
        std::string why;
        if (!ape::Headless_Setup(&why)) return std::fprintf(stderr, "Sly4-Release: --headless: %s\n", why.c_str()), 2;
        std::printf("Headless: GLFW null platform, Vulkan on %s\n", ape::Headless_Icd().c_str());
    }
    // (the save format's test: no installation needed; game/save.h)
    if (argc == 3 && !std::strcmp(argv[1], "--save-selftest")) {
        std::string why;
        if (!cane::sly4::save::SelfTest(argv[2], &why)) return std::fprintf(stderr, "save self-test: %s\n", why.c_str()), 1;
        std::printf("save self-test: ok\n");
        return 0;
    }
    try {
        Config config;
        std::vector<std::string> runtime;
        if (const int rc = parseCommandLine(argc, argv, config, runtime)) return rc == 1 ? EXIT_SUCCESS : rc;
        return run(config, runtime);
    } catch (const std::exception& error) {
        std::cerr << "Sly4-Release: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
