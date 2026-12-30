#pragma once
// logs/startup.log: how far the launcher's window came, for "the window stays white" reports. Always written (the opt-in
// launcher.log only has what installs and games print): the system, its graphics cards and drivers, every step up to the
// first picture, the first ten seconds of frames, and what the screen shows then. Each line is on the disk before the
// next step starts, and a second thread says so when a step takes long, so a frozen launcher leaves its last step too.
// The session before stays as startup.previous.log. The home folder's path is left out: players share this file.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "install.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace cane::startup {
namespace detail {
using Clock = std::chrono::steady_clock;
struct State {
    std::mutex mutex;
    std::FILE* file = nullptr;
    bool active = false, done = false;
    std::string pending;                // (the lines before open())
    std::string home, last = "start";   // (last: the step the launcher is in)
    Clock::time_point begin = Clock::now(), since = begin;
    int nextNotice = 5;                 // (seconds in one step before the watcher speaks; doubles)
    int frames = 0;
    double slowest = 0;
    bool sampled = false;
};
// Never freed: the watcher is detached and may outlive main's statics.
inline State& state() {
    static State* s = new State;
    return *s;
}
inline double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }
inline void writeLocked(State& s, std::string text) {
    for (size_t at = 0; !s.home.empty() && (at = text.find(s.home, at)) != std::string::npos;) text.replace(at, s.home.size(), "~"), ++at;
    char time[32];
    std::snprintf(time, sizeof(time), "[%7.3f] ", seconds(Clock::now() - s.begin));
    text = time + text + "\n";
    if (!s.file) {
        s.pending += text;
        return;
    }
    std::fwrite(text.data(), 1, text.size(), s.file);
    std::fflush(s.file);
}
inline std::string format(const char* text, va_list args) {
    char line[1200];
    std::vsnprintf(line, sizeof(line), text, args);
    return line;
}
}  // namespace detail

// A line without a new step.
inline void note(const char* text, ...) {
    auto& s = detail::state();
    va_list args;
    va_start(args, text);
    std::string line = detail::format(text, args);
    va_end(args);
    std::lock_guard lock(s.mutex);
    if (s.active && !s.done) detail::writeLocked(s, "  " + line);
}
// What the launcher does next.
inline void step(const char* text, ...) {
    auto& s = detail::state();
    va_list args;
    va_start(args, text);
    std::string line = detail::format(text, args);
    va_end(args);
    std::lock_guard lock(s.mutex);
    if (!s.active || s.done) return;
    s.last = line, s.since = detail::Clock::now(), s.nextNotice = 5;
    detail::writeLocked(s, line);
}

#ifdef _WIN32
namespace detail {
inline std::string registryText(HKEY root, const std::wstring& key, const wchar_t* name) {
    wchar_t value[512];
    DWORD size = sizeof(value);
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return {};
    return utf8(fs::path(value));
}
inline fs::path moduleFile(HMODULE module) {
    wchar_t name[32768];
    const DWORD n = GetModuleFileNameW(module, name, DWORD(std::size(name)));
    return n && n < std::size(name) ? fs::path(std::wstring(name, n)) : fs::path{};
}
inline std::wstring lower(std::wstring text) {
    if (!text.empty()) CharLowerBuffW(text.data(), DWORD(text.size()));
    return text;
}
}  // namespace detail
inline void describeSystem() {
    using Version = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof(os);
    if (auto get = reinterpret_cast<Version>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) get(&os);
    note("Windows %lu.%lu build %lu", os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber);
    // Every installed graphics driver, also of a card without a screen of its own (laptops with two).
    for (int i = 0; i < 16; ++i) {
        wchar_t key[128];
        std::swprintf(key, std::size(key), L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\%04d", i);
        const auto name = detail::registryText(HKEY_LOCAL_MACHINE, key, L"DriverDesc");
        if (name.empty()) continue;
        note("graphics driver: %s, version %s, %s", name.c_str(), detail::registryText(HKEY_LOCAL_MACHINE, key, L"DriverVersion").c_str(),
             detail::registryText(HKEY_LOCAL_MACHINE, key, L"DriverDate").c_str());
    }
    DISPLAY_DEVICEW device{};
    device.cb = sizeof(device);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); ++i)
        if (device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)
            note("screen %s on %s%s", utf8(fs::path(device.DeviceName)).c_str(), utf8(fs::path(device.DeviceString)).c_str(),
                 device.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE ? " (main)" : "");
    // Windows' Settings > Display > Graphics choice for this program (GpuPreference=1: power saving, 2: high performance).
    const auto choice = detail::registryText(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", detail::moduleFile(nullptr).c_str());
    note("Windows graphics preference for this program: %s", choice.empty() ? "none" : choice.c_str());
}
// The graphics driver's files in this process, and other programs' (overlays, recorders).
inline void describeModules() {
    HMODULE modules[1024];
    DWORD size = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &size)) return;
    wchar_t windows[MAX_PATH] = L"";
    GetWindowsDirectoryW(windows, MAX_PATH);
    const auto system = detail::lower(windows), own = detail::lower(detail::moduleFile(nullptr).parent_path().wstring());
    for (DWORD i = 0; i < std::min<DWORD>(size / sizeof(HMODULE), DWORD(std::size(modules))); ++i) {
        const auto file = detail::moduleFile(modules[i]);
        const auto name = detail::lower(file.wstring());
        if (name.rfind(own, 0) == 0) continue;
        if (name.find(L"driverstore") != std::wstring::npos) note("driver file: %s", utf8(file.filename()).c_str());
        else if (name.rfind(system, 0) != 0) note("from another program: %s", utf8(file).c_str());
    }
}
// What Windows really shows where the window is: a grid of points inside it ("the picture never reached the screen").
inline void describeScreen(GLFWwindow* window) {
    HWND handle = glfwGetWin32Window(window);
    RECT area{};
    if (!handle || !GetClientRect(handle, &area) || area.right < 16 || area.bottom < 16) return;
    HDC screen = GetDC(nullptr);
    int white = 0, black = 0, points = 0;
    std::set<COLORREF> colours;
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x) {
            POINT p{area.right * x / 8, area.bottom * y / 8};
            ClientToScreen(handle, &p);
            const COLORREF c = GetPixel(screen, p.x, p.y);
            if (c == CLR_INVALID) continue;
            ++points, colours.insert(c), white += c == RGB(255, 255, 255), black += c == 0;
        }
    ReleaseDC(nullptr, screen);
    note("on the screen: %d of %d points white, %d black, %d colours; window %s, %s, %s", white, points, black, int(colours.size()),
         IsWindowVisible(handle) ? "visible" : "hidden", GetForegroundWindow() == handle ? "in front" : "not in front",
         IsHungAppWindow(handle) ? "not responding" : "responding");
}
#else
inline void describeSystem() {}
inline void describeModules() {}
inline void describeScreen(GLFWwindow*) {}
#endif

// The first lines wait in memory: the log folder may only be created once the profile folders are in place (the
// backend moves an older version's at its start).
inline void begin(const std::string& version) {
    auto& s = detail::state();
    {
        std::lock_guard lock(s.mutex);
        if (s.active) return;
        s.active = true;
#ifdef _WIN32
        s.home = utf8(environmentDirectory("USERPROFILE", {}));
#else
        s.home = utf8(environmentDirectory("HOME", {}));
#endif
        if (s.home.size() < 4) s.home.clear();
    }
    step("SafeHouse %s starts", version.c_str());
}
inline void open(const fs::path& directory) {
    auto& s = detail::state();
    {
        std::lock_guard lock(s.mutex);
        if (!s.active || s.file) return;
        std::error_code ec;
        fs::create_directories(directory, ec);
        const auto file = directory / "startup.log";
        if (fs::exists(file, ec)) {
            fs::remove(directory / "startup.previous.log", ec);
            fs::rename(file, directory / "startup.previous.log", ec);
        }
#ifdef _WIN32
        s.file = _wfopen(file.c_str(), L"wb");
#else
        s.file = std::fopen(file.c_str(), "wb");
#endif
        if (!s.file) {
            s.active = false;
            return;
        }
        std::fwrite(s.pending.data(), 1, s.pending.size(), s.file);
        std::fflush(s.file);
        s.pending.clear();
    }
    std::thread([] {
        auto& s = detail::state();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            std::lock_guard lock(s.mutex);
            if (s.done) return;
            const double waited = detail::seconds(detail::Clock::now() - s.since);
            if (waited < s.nextNotice) continue;
            s.nextNotice *= 2;
            detail::writeLocked(s, "STILL in \"" + s.last + "\" after " + std::to_string(int(waited)) + " s");
            if (s.nextNotice > 700) s.done = true;
        }
    }).detach();
}
inline void finish(const char* text) {
    auto& s = detail::state();
    std::lock_guard lock(s.mutex);
    if (!s.active || s.done) return;
    detail::writeLocked(s, text);
    s.done = true;
}
// After the OpenGL functions are loaded.
inline void describeGraphics(GLFWwindow* window) {
    const auto text = [](GLenum name) {
        const auto* value = reinterpret_cast<const char*>(glGetString(name));
        return value ? value : "?";
    };
    note("OpenGL: %s | %s | %s", text(GL_VENDOR), text(GL_RENDERER), text(GL_VERSION));
    int ww = 0, wh = 0, fw = 0, fh = 0;
    glfwGetWindowSize(window, &ww, &wh);
    glfwGetFramebufferSize(window, &fw, &fh);
    note("window %dx%d, picture %dx%d", ww, wh, fw, fh);
#ifdef _WIN32
    if (HWND handle = glfwGetWin32Window(window)) {
        HDC dc = GetDC(handle);
        PIXELFORMATDESCRIPTOR p{};
        const int index = GetPixelFormat(dc);
        if (index && DescribePixelFormat(dc, index, sizeof(p), &p))
            note("pixel format %d: %d bit colour, %d alpha, flags 0x%lx", index, int(p.cColorBits), int(p.cAlphaBits), p.dwFlags);
        ReleaseDC(handle, dc);
    }
#endif
}
// Around each `show` (glfwSwapBuffers or window_picture.h) until the start is over (ten seconds of frames).
inline bool watching() {
    auto& s = detail::state();
    std::lock_guard lock(s.mutex);
    return s.active && !s.done;
}
template <class Show>
void present(GLFWwindow* window, Show&& show) {
    if (!watching()) {
        show();
        return;
    }
    auto& s = detail::state();
    const int frame = ++s.frames;
    const bool tell = frame <= 3 || frame == 60;
    if (tell) {
        int w = 0, h = 0;
        glfwGetFramebufferSize(window, &w, &h);
        unsigned char a[4]{}, b[4]{};
        glReadPixels(w / 2, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, a);
        glReadPixels(4, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, b);
        step("frame %d is drawn (middle #%02x%02x%02x, left #%02x%02x%02x, OpenGL error 0x%x), showing it", frame, a[0], a[1], a[2], b[0], b[1], b[2],
             glGetError());
    }
    const auto before = detail::Clock::now();
    show();
    const double took = detail::seconds(detail::Clock::now() - before), total = detail::seconds(detail::Clock::now() - s.begin);
    s.slowest = std::max(s.slowest, took);
    if (tell) step("frame %d is shown (%.1f ms)", frame, took * 1000);
    else {
        std::lock_guard lock(s.mutex);
        s.since = detail::Clock::now(), s.nextNotice = 5;
    }
    if (!s.sampled && frame >= 60) {
        s.sampled = true;
        describeModules();
        describeScreen(window);
    }
    if (total > 10 && frame > 60) {
        describeScreen(window);
        note("%d frames, the slowest took %.1f ms to show", frame, s.slowest * 1000);
        finish("the launcher runs; this log ends here");
    }
}
}  // namespace cane::startup
