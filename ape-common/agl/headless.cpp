// The headless test mode: see headless.h and Bentley-Release/notes/ENGINE.md "Headless test mode".
#include "headless.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__linux__)
#include <dirent.h>
#include <unistd.h>
#endif

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#include "platform.h"

#include "agl/agl.h"
#include "glfw_platform.h"
#include "vulkan/vk_game.h"

namespace ape {
namespace {
bool g_headless = false;
std::string g_icd;
std::string g_prefix = "BENTLEY";
std::string env(const char* suffix) { return g_prefix + suffix; }

bool envTrue(const char* name) {
    const char* v = std::getenv(name);
    return v && *v && std::strcmp(v, "0") != 0;
}
#if defined(__linux__) && !defined(__ANDROID__)
void setDefault(const char* name, const char* value) {
    if (!std::getenv(name)) setenv(name, value, 1);
}

// lavapipe's ICD manifest: <prefix>_HEADLESS_ICD, else the usual places (a Flatpak runtime has its own under /usr)
std::string findSoftwareIcd() {
    if (const char* e = std::getenv(env("_HEADLESS_ICD").c_str()); e && *e) return e;
    // (not the Flatpak host's /run/host: its manifests name host library paths the sandbox would resolve to its own)
    static const char* const dirs[] = {"/usr/share/vulkan/icd.d", "/usr/local/share/vulkan/icd.d", "/etc/vulkan/icd.d"};
    static const char* const names[] = {"lvp_icd.x86_64.json", "lvp_icd.aarch64.json", "lvp_icd.json"};
    std::error_code ec;
    for (const char* d : dirs)
        for (const char* n : names) {
            const std::filesystem::path p = std::filesystem::path(d) / n;
            if (std::filesystem::is_regular_file(p, ec)) return p.string();
        }
    return {};
}
#endif

bool softwareDevice(const char* name) {
    if (!name) return true;
    for (const char* sw : {"llvmpipe", "lavapipe", "softpipe", "SwiftShader"})
        if (std::strstr(name, sw)) return true;
    return false;
}
} // namespace

void Headless_SetPrefix(const char* prefix) { g_prefix = prefix; }

bool Headless_Requested(int argc, char** argv) {
    bool on = envTrue(env("_HEADLESS").c_str());
    for (int i = 1; i < argc && !on; ++i)
        if (!std::strcmp(argv[i], "--headless") || !std::strcmp(argv[i], "--headless-selftest")) on = true;
    return on;
}
bool Headless() { return g_headless; }
const std::string& Headless_Icd() { return g_icd; }

bool Headless_Setup(std::string* why) {
#if defined(__linux__) && !defined(__ANDROID__)
    g_icd = findSoftwareIcd();
    if (g_icd.empty()) {
        if (why) *why = "no software Vulkan driver (Mesa's lavapipe: lvp_icd.*.json; " + env("_HEADLESS_ICD") + "=FILE names one)";
        return false;
    }
    g_headless = true;
    setenv(env("_HEADLESS").c_str(), "1", 1);
    // no window system: GLFW's null platform (platform/glfw_platform.h), and nothing else may find the desktop
    setenv("CANE_GLFW_PLATFORM", "null", 1);
    unsetenv("DISPLAY");
    unsetenv("WAYLAND_DISPLAY");
    setenv("SDL_VIDEODRIVER", "offscreen", 1);
    setDefault("SDL_AUDIODRIVER", "dummy");   // (muted unless the caller asks for a device)
    // the renderer: the shared Vulkan layer, only the software ICD loaded (the loader never opens a GPU driver), no
    // implicit layers (overlays, device_select: those enumerate the DRM devices), no surface (the window is hidden)
    setenv(env("_RENDERER").c_str(), "vulkan", 1);
    setenv("VK_DRIVER_FILES", g_icd.c_str(), 1);
    setenv("VK_ICD_FILENAMES", g_icd.c_str(), 1);   // (loaders before 1.3.207)
    unsetenv("VK_ADD_DRIVER_FILES");
    setenv("VK_LOADER_LAYERS_DISABLE", "~implicit~", 1);
    setenv("DISABLE_LAYER_AMD_SWITCHABLE_GRAPHICS_1", "1", 1);
    setenv("NODEVICE_SELECT", "1", 1);
    setenv("SLY2N_VKDEVICE", "llvmpipe", 1);
    // (OpenGL is never created here; should anything ask Mesa for it, the software rasteriser)
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
    setenv("GALLIUM_DRIVER", "llvmpipe", 1);
    setenv("EGL_PLATFORM", "surfaceless", 1);
    // lavapipe's threads: deterministic pictures do not depend on them; a few keep it fast without taking the machine
    setDefault("LP_NUM_THREADS", "4");
    return true;
#else
    if (why) *why = "the headless mode is Linux-only for now";
    return false;
#endif
}

std::string Headless_Problem(const char* deviceName) {
    if (deviceName && !softwareDevice(deviceName)) return std::string("the renderer's device is ") + deviceName + ", not a software one";
#if defined(__linux__)
    if (DIR* d = opendir("/proc/self/fd")) {
        std::string found;
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            char target[512];
            const std::string link = std::string("/proc/self/fd/") + e->d_name;
            const ssize_t n = readlink(link.c_str(), target, sizeof(target) - 1);
            if (n <= 0) continue;
            target[n] = 0;
            if (!std::strncmp(target, "/dev/dri/", 9) || std::strstr(target, "/dev/nvidia") || !std::strncmp(target, "/dev/kfd", 8)) {
                found = std::string("a GPU node is open: fd ") + e->d_name + " -> " + target;
                break;
            }
        }
        closedir(d);
        if (!found.empty()) return found;
    }
    std::ifstream maps("/proc/self/maps");
    static const char* const hardware[] = {"libvulkan_radeon", "libvulkan_intel", "libvulkan_nouveau", "libvulkan_virtio",
                                           "libnvidia-", "radeonsi_dri", "iris_dri", "nouveau_dri", "amdgpu_dri"};
    for (std::string line; std::getline(maps, line);)
        for (const char* h : hardware)
            if (line.find(h) != std::string::npos) return std::string("a hardware driver is loaded: ") + line.substr(line.find('/') == std::string::npos ? 0 : line.find('/'));
#endif
    return {};
}

void Headless_Verify(const char* when, const char* deviceName) {
    if (!g_headless) return;
    const std::string problem = Headless_Problem(deviceName);
    if (problem.empty()) return;
    std::fprintf(stderr, "headless (%s): %s: stopping\n", when, problem.c_str());
    std::fflush(nullptr);
    std::_Exit(70);
}

size_t Mem_RssBytes() {
#if defined(__linux__)
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    return size_t(resident) * size_t(sysconf(_SC_PAGESIZE));
#else
    return 0;
#endif
}
size_t Mem_HeapBytes() {
#if defined(__GLIBC__)
    return mallinfo2().uordblks;
#else
    return 0;
#endif
}

bool WriteImage(const std::string& file, int width, int height, const std::string& rgb) {
    if (width <= 0 || height <= 0 || rgb.size() < size_t(width) * size_t(height) * 3) return false;
    const bool png = file.size() >= 4 && (file.compare(file.size() - 4, 4, ".png") == 0 || file.compare(file.size() - 4, 4, ".PNG") == 0);
    if (png) {
        std::ofstream f(cane::path(file), std::ios::binary);
        auto put = [](void* ctx, void* data, int size) { static_cast<std::ofstream*>(ctx)->write(static_cast<const char*>(data), size); };
        return stbi_write_png_to_func(put, &f, width, height, 3, rgb.data(), width * 3) != 0 && bool(f);
    }
    std::ofstream f(cane::path(file), std::ios::binary);
    f << "P6\n" << width << " " << height << "\n255\n";
    f.write(rgb.data(), std::streamsize(size_t(width) * size_t(height) * 3));
    return bool(f);
}

int Headless_Selftest() {
#if defined(__linux__) && !defined(__ANDROID__)
    std::string why;
    if (!Headless_Setup(&why)) return std::printf("headless selftest: skipped (%s)\n", why.c_str()), 77;
    auto fail = [](const std::string& m) { std::fprintf(stderr, "headless selftest: %s\n", m.c_str()); return 1; };
    if (!cane::initGlfw()) return fail("GLFW's null platform did not start");
    agl::WindowOptions wo;
    wo.width = 320, wo.height = 180, wo.visible = false, wo.title = "headless selftest";
    const std::string rendererEnv = env("_RENDERER");
    wo.rendererEnvironment = rendererEnv.c_str();
    GLFWwindow* window = agl::OpenWindow(wo);
    if (!window) return fail("no window / renderer");
    if (!agl::IsVulkan()) return fail("the renderer is not Vulkan");
    if (!agl::Init()) return fail("agl::Init");
    const std::string device = cane::vkgame::DeviceName();
    if (std::string p = Headless_Problem(device.c_str()); !p.empty()) return fail(p);
    // a frame: dark blue clear, a white quad textured red in the middle of the 1280x720 space (letterboxed 320x180)
    const uint8_t red[16] = {255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255};
    const agl::Texture2D tex = agl::CreateTexture2D(2, 2, red);
    const uint8_t clear[4] = {0, 0, 64, 255};
    std::string rgb;
    int w = 0, h = 0;
    for (int frame = 0; frame < 3; ++frame) {
        agl::Begin2D(window);
        agl::Clear2D(clear);
        const agl::Vertex2D v[6] = {{320, 180, 0, 0, 255, 255, 255, 255}, {960, 180, 1, 0, 255, 255, 255, 255},
                                    {960, 540, 1, 1, 255, 255, 255, 255}, {320, 180, 0, 0, 255, 255, 255, 255},
                                    {960, 540, 1, 1, 255, 255, 255, 255}, {320, 540, 0, 1, 255, 255, 255, 255}};
        agl::Draw2D(tex, v, 6, 0);
        if (frame == 2 && !agl::Read2D(window, &w, &h, &rgb)) return fail("Read2D");
        agl::Present(window);
    }
    if (w != 320 || h != 180 || rgb.size() != size_t(w) * size_t(h) * 3) return fail("the read-back's size");
    auto px = [&](int x, int y) { const char* p = &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3]; return std::vector<int>{uint8_t(p[0]), uint8_t(p[1]), uint8_t(p[2])}; };
    const std::vector<int> centre = px(160, 90), corner = px(5, 5);
    if (centre != std::vector<int>{255, 0, 0}) return fail("the quad's pixel is " + std::to_string(centre[0]) + "," + std::to_string(centre[1]) + "," + std::to_string(centre[2]));
    if (corner != std::vector<int>{0, 0, 64}) return fail("the clear's pixel is " + std::to_string(corner[0]) + "," + std::to_string(corner[1]) + "," + std::to_string(corner[2]));
    agl::DestroyTexture2D(tex);
    if (std::string p = Headless_Problem(device.c_str()); !p.empty()) return fail(p);
    std::printf("headless selftest: ok (%s, %s, %s)\n", agl::BackendName(), device.c_str(), g_icd.c_str());
    agl::Shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
#else
    std::printf("headless selftest: skipped (needs the render layer on Linux)\n");
    return 77;
#endif
}

} // namespace ape
