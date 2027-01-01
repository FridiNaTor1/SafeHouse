// The renderer choice and Vulkan's start: see renderer.h.
#include "renderer.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "gl_context.h"
#include "platform.h"
#include "renderer_choice.h"
#include "older_vulkan.h"
#include "sly2_version.h"
#include "vr.h"
#if CANE_VULKAN
#include "vulkan/gl_vulkan.h"
#include "vulkan/vk_loader.h"
#include "vulkan/custom_driver_watch.h"
#endif
#if defined(__ANDROID__)
#include "android_app.h"
#endif

RENDERER g_rendererWanted = RENDERER::Auto;
RENDERER g_rendererSetting = RENDERER::Auto;

namespace
{
bool s_fVulkan = false;
std::vector<std::string> s_relaunchArgs;   // (SetRendererRelaunch: the command line, for a restart on OpenGL)

#if CANE_VULKAN
// The start (platform/renderer_choice.h): the marker is removed after kPresentsStarted frames over kSecondsStarted on
// Vulkan (a slow device draws few frames a second); a Vulkan error
// within the first kPresentsRestart frames restarts the game on OpenGL (Linux desktops); any Vulkan error is remembered,
// so the next Auto start uses OpenGL (OpenGL ES on Android).
constexpr unsigned kPresentsStarted = 30, kPresentsRestart = 600;
constexpr double kSecondsStarted = 10.0;
double s_tStart = 0;
bool s_fStarted = false;
unsigned s_cPresents = 0;
bool s_fMarker = false;
std::filesystem::path MarkerPath() { return cane::userDirectory() / "vulkan-start.txt"; }
void ClearMarker()
{
    if (s_fMarker) cane::renderer::clearMarker(MarkerPath());
    cane::vk::NoteStartFinished();   // (a custom Android driver started: kept, vk_loader.h)
    s_fMarker = false;
}
void RememberFailure(const std::string& why)
{
    s_fMarker = cane::renderer::writeMarker(MarkerPath(), SLY2_PORT_VERSION, why);
    cane::vk::NoteStartFailed(why);   // (a custom Android driver that failed: the system's driver next time, vk_loader.h)
}

// (CaneVk::Options::onFatal: Vulkan stopped with an error it cannot recover from; the process ends after this)
void OnVulkanFatal(const char* why)
{
    // (VR after the start: not remembered. A GPU hang or a lost device while the headset's system captures, records or
    // shows its overlays (2026-11-11: the Quest's video recording) is not Vulkan failing to start: the next start
    // keeps Vulkan)
    // (2026-11-24: nor one long after the start (a device lost after minutes of play on a phone): only a start that
    // fails, or Vulkan failing within its first kPresentsRestart frames, sends the next Auto starts to OpenGL)
    if (!s_fStarted || (s_cPresents < kPresentsRestart && !vr::FActive())) RememberFailure(std::string("Vulkan error: ") + why);
    else std::printf("Vulkan: %s (after the start: not remembered)\n", why);
#if !defined(_WIN32) && !defined(__ANDROID__)
    if (s_cPresents < kPresentsRestart && !s_relaunchArgs.empty())
    {
        std::printf("Vulkan: %s: restarting on OpenGL\n", why);
        std::fflush(nullptr);
        setenv("SLY2N_RENDERER", "opengl", 1);
        std::vector<char*> argv;
        for (std::string& s : s_relaunchArgs) argv.push_back(s.data());
        argv.push_back(nullptr);
        execv("/proc/self/exe", argv.data());
        execvp(argv[0], argv.data());
        std::printf("Vulkan: the restart failed; OpenGL at the next start\n");
    }
#endif
    std::fflush(nullptr);
}

bool CreateContext(GLFWwindow*, std::string*) { return true; }
void DestroyContext(GLFWwindow*)
{
    CaneVk::Shutdown();
    s_fVulkan = false;
    if (!s_fStarted) ClearMarker();   // (a normal exit before the first frames: the start did not fail)
}
GLFWglproc ProcAddress(const char* name) { return reinterpret_cast<GLFWglproc>(CaneVk::ProcAddress(name)); }
void SwapInterval(int interval) { CaneVk::SetSwapInterval(interval); }
// (a frame shown: the window's swap, or VR's frame to the headset, which skips the swap: RendererFrameShown)
void NoteFrameShown()
{
    if (s_cPresents < kPresentsRestart) ++s_cPresents;
    // (VR: the frames reached the headset: started, at once; a start the player leaves within seconds (the headset's
    // menu, a quick quit) is not a failure)
    if (!s_fStarted && s_cPresents >= kPresentsStarted && (vr::FActive() || glfwGetTime() - s_tStart >= kSecondsStarted))
    {
        s_fStarted = true;
        ClearMarker();
    }
}
void SwapBuffers(GLFWwindow*)
{
    cane::vk::WatchCustomDriverPicture(glfwGetTime());   // (a custom driver that shows nothing: custom_driver_watch.h)
    CaneVk::Present();
    NoteFrameShown();
}
cane::gl::Backend s_backend{CreateContext, DestroyContext, ProcAddress, SwapInterval, SwapBuffers};

// The programs every frame draws with: Vulkan without them (SPIR-V that does not match the build) cannot run the game.
bool FProgramsComplete(std::string* missing)
{
    static const char* const programs[][2] = {{"glob.vert", "glob.frag"}, {"celborder.vert", "celborder.frag"},
                                              {"hud.vert", "hud.frag"}, {"overlay.vert", "overlay.frag"}};
    using PFNDELETEPROGRAM = void (*)(GLuint);
    auto pfnDelete = reinterpret_cast<PFNDELETEPROGRAM>(CaneVk::ProcAddress("glDeleteProgram"));
    for (const auto& p : programs)
    {
        const GLuint id = CaneVk::CreateProgram(p[0], nullptr, p[1], "");
        if (!id)
        {
            *missing = p[0];
            return false;
        }
        if (pfnDelete) pfnDelete(id);
    }
    return true;
}
#endif
}  // namespace

bool FParseRenderer(const char* sz, RENDERER* prenderer)
{
    if (!sz) return false;
    std::string s;
    for (const char* p = sz; *p; ++p)
        if (*p != ' ' && *p != '-' && *p != '_') s += char(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
    if (s == "auto" || s == "automatic" || s.rfind("auto(", 0) == 0) *prenderer = RENDERER::Auto;
    else if (s == "vulkan" || s == "vk") *prenderer = RENDERER::Vulkan;
    else if (s == "opengl" || s == "gl") *prenderer = RENDERER::OpenGL;
    else return false;
    return true;
}

bool FRendererVulkan() { return s_fVulkan; }
void RendererFrameShown()
{
#if CANE_VULKAN
    if (s_fVulkan) NoteFrameShown();
#endif
}
const char* SzRendererName() { return s_fVulkan ? "Vulkan" : "OpenGL"; }

void SetRendererRelaunch(int argc, char** argv) { s_relaunchArgs.assign(argv, argv + argc); }

GLFWwindow* PwindowVulkan(int width, int height, bool fVisible, const char* title)
{
    RENDERER r = g_rendererWanted;
    if (const char* sz = std::getenv("SLY2N_RENDERER"); sz && *sz && !FParseRenderer(sz, &r))
        std::printf("Renderer: SLY2N_RENDERER=%s not understood (auto, vulkan, opengl)\n", sz);
#if CANE_VULKAN
    constexpr bool fBuilt = true;
#else
    constexpr bool fBuilt = false;
#endif
#if CANE_VULKAN
    // (the start marker's rules and counts, platform/renderer_choice.h decideAt)
    cane::renderer::Decision decision =
        cane::renderer::decideAt(cane::renderer::Choice(int(r)), fBuilt, MarkerPath(), SLY2_PORT_VERSION);
#else
    const cane::renderer::Decision decision =
        cane::renderer::decide(cane::renderer::Choice(int(r)), fBuilt, cane::renderer::Marker(), SLY2_PORT_VERSION);
#endif
    if (decision.tryVulkan && !decision.why.empty()) std::printf("Renderer: %s\n", decision.why.c_str());
#if CANE_VULKAN
    // (VR: Vulkan through the OpenXR runtime (XR_KHR_vulkan_enable2), by the same rules; OpenGL when it cannot. VR is
    // requested on every Android device, but only a headset with an OpenXR runtime gets a session: a phone runs flat.)
#if defined(__ANDROID__)
    const bool fVr = r != RENDERER::OpenGL && vr::FRequested() && vr::FRuntimeAvailable();
#else
    const bool fVr = r != RENDERER::OpenGL && vr::FRequested();
#endif
#endif
#if CANE_VULKAN
    // (platform/older_vulkan.h: a driver older than the renderer asks for; not for VR)
    const bool olderDrivers = !fVr && cane::renderer::older::allow(cane::renderer::Choice(int(r)), false, cane::userDirectory(), SLY2_PORT_VERSION);
    decision.tryVulkan |= cane::renderer::older::again(decision.skipped && olderDrivers);
    cane::renderer::older::notStarted(decision.skipped && !fVr, decision.why);
#endif
    if (!decision.tryVulkan)
    {
        if (!decision.why.empty()) std::printf("Renderer: OpenGL (%s)\n", decision.why.c_str());
#if CANE_VULKAN
        if (fVr) vr::VulkanFailed();
#endif
        return nullptr;
    }
#if CANE_VULKAN
    const CaneVk::ExternalDevice* pexternal = nullptr;
    if (fVr)
    {
        pexternal = static_cast<const CaneVk::ExternalDevice*>(vr::PvulkanDevice());
        if (!pexternal)
        {
            std::printf("Renderer: VR: no OpenXR Vulkan path: OpenGL\n");
            return nullptr;
        }
    }
    // (no Vulkan loader: OpenGL before any window exists; nothing to remember, so a driver installed later is used)
    std::string error;
    if (!cane::vk::LoadLoader(&error))
    {
        std::printf("Vulkan: %s: OpenGL instead\n", error.c_str());
        cane::renderer::older::notStarted(false, error);
        if (fVr) vr::VulkanFailed();
        return nullptr;
    }
    RememberFailure("");   // (the start in progress)
    auto fallBack = [&](GLFWwindow* window) -> GLFWwindow* {
        std::printf("Vulkan: %s: OpenGL instead\n", error.c_str());
        RememberFailure(error);
        if (window) glfwDestroyWindow(window);
        if (fVr) vr::VulkanFailed();
        return nullptr;
    };
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, fVisible ? GLFW_TRUE : GLFW_FALSE);
    GLFWwindow* window = glfwCreateWindow(width, height, title, nullptr, nullptr);
    glfwDefaultWindowHints();
    if (!window)
    {
        const char* message = nullptr;
        glfwGetError(&message);
        error = std::string("no window (") + (message ? message : "GLFW gave no reason") + ")";
        return fallBack(nullptr);
    }
    CaneVk::Options options;
    // (VR: no window picture (the headset shows the frames), the instance / device through OpenXR; the runtime uses the
    // queue at its own calls: vr.cpp makes those on the submission worker or waits for it (SLY2N_VRVKTHREAD=0: no worker,
    // one thread as before))
    // (a window that waits for its first frame, a launcher's hand-off (platform/gl_context.h HandoffVisible): created
    // hidden but shown at its first swap, so it presents like a visible one. Without this its frames went nowhere: the
    // game ran and was heard behind the Collection Style Launcher's loading screen, its window black.)
    const bool fPresents = fVisible || (cane::gl::HandoffPending() && cane::gl::HandoffShow());
    options.visible = fPresents && !fVr;
    options.external = pexternal;
    // (on everywhere: measured on the Quest 3S, Paris / Prague / train, 2x MSAA: the main thread 11.0 / 13.0 / 9.1 ->
    // 8.1 / 9.5 / 6.7 ms, 44.3 / 35.4 / 50.1 -> 44.8 / 36.1 / 51.3 fps; SLY2N_VRVKTHREAD=0 turns it off)
    constexpr bool kfVrWorker = true;
    const char* const pszVrWorker = std::getenv("SLY2N_VRVKTHREAD");
    options.singleThread = fVr && !(pszVrWorker ? std::atoi(pszVrWorker) != 0 : kfVrWorker);
    if (fVr) options.onWorkerThread = [] { vr::NoteThread(vr::VRTHREAD_RendererWorker); };
    options.pipelineCachePath = cane::utf8(cane::userDirectory() / "vulkan-pipelines.bin");
    options.onFatal = OnVulkanFatal;
    // (tests: SLY2N_VKFORCEFAIL=1, an initialization failure; SLY2N_VKFAIL for the single stages: gl_vulkan.cpp)
    if (std::getenv("SLY2N_VKFORCEFAIL") && std::atoi(std::getenv("SLY2N_VKFORCEFAIL")) != 0)
    {
        error = "SLY2N_VKFORCEFAIL is set";
        return fallBack(window);
    }
    options.olderDrivers = olderDrivers;
    if (!CaneVk::Initialize(window, options, &error))
    {
        cane::renderer::older::notStarted(CaneVk::OlderDriverRefused() && !fVr, error);
        return fallBack(window);
    }
    std::string missing;
    if (!FProgramsComplete(&missing))
    {
        error = "the program " + missing + " is missing";
        CaneVk::Shutdown();
        return fallBack(window);
    }
    if (fVr) std::printf("Renderer: VR on Vulkan (%s)\n", CaneVk::DeviceName());
#if defined(__ANDROID__)
    // (the flat game's window: the activity's surface goes away while paused and comes back on resume)
    if (fVisible && !fVr) CaneVk::SetSurfaceSerial(cane::android::windowSurfaceSerial);
#endif
    // (tests: SLY2N_VKSURFACECYCLE=N with SLY2N_VKHEADLESSWSI=1: the surface is lost for N / 4 frames out of every N and
    // then comes back as a new one, as an Android pause / resume does)
    if (const char* sz = std::getenv("SLY2N_VKSURFACECYCLE"); sz && std::atoi(sz) > 0 && !fVr)
        CaneVk::SetSurfaceSerial([]() -> uint64_t {
            static const uint64_t n = uint64_t(std::max(4, std::atoi(std::getenv("SLY2N_VKSURFACECYCLE"))));
            static uint64_t frame = 0;
            const uint64_t i = frame++;
            return i % n >= n - n / 4 ? 0 : 1 + i / n;
        });
    // (the renderer's hot draws as draw packets, platform/draw_packet.h; SLY2N_VKNATIVE=0: through the GL-style calls)
    const char* const pszNative = std::getenv("SLY2N_VKNATIVE");
    s_backend.packets = !pszNative || std::atoi(pszNative) != 0 ? CaneVk::DrawPackets() : nullptr;
    s_backend.prewarm = [](int scope, unsigned waitMs) { CaneVk::PrewarmPipelines(scope, waitMs); };
    cane::gl::ActiveBackend() = &s_backend;
    s_fVulkan = true;
    s_cPresents = 0;
    s_fStarted = false;
    s_tStart = glfwGetTime();
    // (a normal exit (exit(), no DestroyContext) in the first frames is not a failed start either)
    static bool s_fAtExit = false;
    if (!s_fAtExit) s_fAtExit = std::atexit([] { if (!s_fStarted) ClearMarker(); }) == 0;
    std::printf("Renderer: Vulkan (%s)\n", r == RENDERER::Auto ? "Auto" : "chosen");
    return window;
#else
    (void)width, (void)height, (void)fVisible, (void)title;
    return nullptr;
#endif
}

bool FVulkanAvoidVertexPulling()
{
#if CANE_VULKAN
    return s_fVulkan && CaneVk::AvoidVertexPulling();
#else
    return false;
#endif
}

bool FVulkanTileGpu()
{
#if CANE_VULKAN
    return s_fVulkan && CaneVk::TileGpu();
#else
    return false;
#endif
}

bool FVulkanWorkerCpuMs(double* pmsAll, double* pmsRecord)
{
#if CANE_VULKAN
    if (s_fVulkan && CaneVk::FSubmitsOnWorker())
    {
        CaneVk::WorkerCpuMs(pmsAll, pmsRecord);
        return true;
    }
#endif
    *pmsAll = *pmsRecord = 0.0;
    return false;
}
bool FVulkanFramebufferFetch()
{
#if CANE_VULKAN
    return s_fVulkan && CaneVk::FramebufferFetchUsable();
#else
    return false;
#endif
}

bool FVulkanDepthBounds()
{
#if CANE_VULKAN
    return s_fVulkan && CaneVk::DepthBoundsSupported();
#else
    return false;
#endif
}
bool FGpuMarks()
{
#if CANE_VULKAN
    return s_fVulkan && CaneVk::GpuMarksOn();
#else
    return false;
#endif
}
void GpuMark(const char* label)
{
#if CANE_VULKAN
    if (s_fVulkan) CaneVk::GpuMark(label);
#else
    (void)label;
#endif
}

bool FOlderVulkanPossible()
{
#if CANE_VULKAN
    return cane::renderer::older::possible();
#else
    return false;
#endif
}
bool FOpenGlFailed(const std::string& why)
{
#if CANE_VULKAN
    return cane::renderer::older::openGlFailed(why, cane::userDirectory(), SLY2_PORT_VERSION, MarkerPath());
#else
    (void)why;
    return false;
#endif
}

void RendererCannotRun(const std::string& openGl) { cane::renderer::older::cannotRun(openGl); }

unsigned IdVulkanProgram(const char* vertexFile, const char* geometryFile, const char* fragmentFile, const char* prefix)
{
#if CANE_VULKAN
    return CaneVk::CreateProgram(vertexFile, geometryFile, fragmentFile, prefix);
#else
    (void)vertexFile, (void)geometryFile, (void)fragmentFile, (void)prefix;
    return 0;
#endif
}
