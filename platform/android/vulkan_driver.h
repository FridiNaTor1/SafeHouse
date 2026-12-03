#pragma once
// Custom Vulkan drivers on Android (2026-11-24): a driver package the player imported (Mesa Turnip for Adreno GPUs, as
// emulators offer) loaded in place of the system's Vulkan driver through libadrenotools (BSD-2-Clause,
// Libraries/adrenotools). The launcher imports and chooses (launcher/android_drivers.h, Settings > Display > Vulkan
// driver); every game's Vulkan loader (platform/vulkan/vk_loader.cpp) uses the choice. Fail-safe by design:
// - a package that does not load (another GPU, a broken package, the emulator) leaves the system's driver in use;
// - a game that crashed while starting Vulkan on the custom driver (Android's record of its process, or no record)
//   sends the choice back to the system driver, and the launcher says why (lastError);
// - VR (an OpenXR runtime on the device) always uses the system's driver.
//
// Files under the app's files folder (HOME): drivers/<id>/ (the package: meta.json and its libraries),
// drivers/selected.txt ("<id>\n<library>\n<name>\n"; absent or empty: the system driver), drivers/starting.txt (the
// pid of a game starting Vulkan on the custom driver; removed when the start finished), drivers/last-error.txt.
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#if defined(__ANDROID__)
#include <csignal>
#include <unistd.h>
#include "android_app.h"
#endif

namespace cane::android::vkdriver {

struct Selection {
    std::string id, library, name;
    bool empty() const { return id.empty() || library.empty(); }
};

inline std::filesystem::path root() {
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home && *home ? home : ".") / "drivers";
}

inline std::string readFirstLines(const std::filesystem::path& path, std::string* second = nullptr, std::string* third = nullptr) {
    std::ifstream f(path, std::ios::binary);
    std::string first;
    if (!f) return first;
    std::getline(f, first);
    std::string line;
    if (second && std::getline(f, line)) *second = line;
    if (third && std::getline(f, line)) *third = line;
    auto trim = [](std::string& s) { while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back(); };
    trim(first);
    if (second) trim(*second);
    if (third) trim(*third);
    return first;
}

inline bool writeText(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        if (!f) return false;
    }
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

// The Adreno generation in a GL / Vulkan renderer name ("Adreno (TM) 840" -> 8); 0 when it names no Adreno.
inline int adrenoGeneration(const std::string& gpu) {
    const size_t at = gpu.find("Adreno");
    if (at == std::string::npos) return 0;
    for (size_t i = at + 6; i < gpu.size(); ++i)
        if (gpu[i] >= '1' && gpu[i] <= '9') {
            size_t digits = 0;
            while (i + digits < gpu.size() && gpu[i + digits] >= '0' && gpu[i + digits] <= '9') ++digits;
            return digits == 3 ? gpu[i] - '0' : 0;
        }
    return 0;
}

// (2026-12-02) The Adreno generation a driver package is built for, from its name / description / library as the
// packages name it ("Qualcomm Adreno 840 Vulkan 1.4", "Turnip A8XX Draft", "a7xx"); 0: not named (a generic Turnip
// build: any generation it supports). A Qualcomm driver for another generation does not drive this GPU (the Galaxy
// S21+'s Adreno 660 with an Adreno 840 package, 2026-12-01: Vulkan did not start).
inline int packageGeneration(const std::string& text) {
    if (const int g = adrenoGeneration(text)) return g;
    for (size_t i = 0; i + 4 <= text.size(); ++i) {
        const char a = text[i], d = text[i + 1], x1 = text[i + 2], x2 = text[i + 3];
        const bool word = i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1]));
        const bool end = i + 4 == text.size() || !std::isalnum(static_cast<unsigned char>(text[i + 4]));
        if (word && end && (a == 'A' || a == 'a') && d >= '5' && d <= '9' && (x1 == 'x' || x1 == 'X') && (x2 == 'x' || x2 == 'X'))
            return d - '0';
    }
    return 0;
}

// Why a package (its label and description) cannot drive the GPU named gpu ("" when it may): built for another Adreno
// generation. English; the launcher translates the fixed part.
inline std::string generationMismatch(const std::string& gpu, const std::string& packageText) {
    const int device = adrenoGeneration(gpu), package = packageGeneration(packageText);
    if (device == 0 || package == 0 || device == package) return "";
    return "This driver is for Adreno " + std::to_string(package) + "xx GPUs; this device has an " + gpu.substr(gpu.find("Adreno")) +
           " (" + std::to_string(device) + "xx)";
}

// The chosen driver (empty: the system's). A package that is gone counts as none.
inline Selection selection() {
    Selection s;
    s.id = readFirstLines(root() / "selected.txt", &s.library, &s.name);
    std::error_code ec;
    if (s.empty() || s.id.find('/') != std::string::npos || s.library.find('/') != std::string::npos ||
        !std::filesystem::is_regular_file(root() / s.id / s.library, ec))
        return {};
    return s;
}

inline void select(const Selection& s) {
    std::error_code ec;
    if (s.empty()) std::filesystem::remove(root() / "selected.txt", ec);
    else writeText(root() / "selected.txt", s.id + "\n" + s.library + "\n" + s.name + "\n");
}

inline std::string lastError() { return readFirstLines(root() / "last-error.txt"); }
inline void clearLastError() {
    std::error_code ec;
    std::filesystem::remove(root() / "last-error.txt", ec);
}

// Back to the system's driver, with the reason for the launcher.
inline void disable(const std::string& why) {
    select({});
    writeText(root() / "last-error.txt", why + "\n");
    std::printf("Vulkan: %s\n", why.c_str());
}

#if defined(__ANDROID__)
// A game that started Vulkan on the custom driver and never finished that start: crashed (or no record of how it
// ended) is true, *why says how; closed by the system or the user is false. Removes that process's marker.
inline bool previousStartCrashed(std::string* why) {
    const std::filesystem::path path = root() / "starting.txt";
    const std::string text = readFirstLines(path);
    if (text.empty()) return false;
    const long pid = std::strtol(text.c_str(), nullptr, 10);
    if (pid <= 0 || pid == static_cast<long>(getpid())) return false;
    if (kill(static_cast<pid_t>(pid), 0) == 0) return false;   // (another game still starting)
    std::error_code ec;
    std::filesystem::remove(path, ec);
    const ExitRecord record = processExitRecord(pid);
    if (record.found && !record.crash) return false;
    *why = record.found ? record.description : std::string("the game ended while Vulkan was starting");
    return true;
}
inline void beginStart() { writeText(root() / "starting.txt", std::to_string(static_cast<long>(getpid())) + "\n"); }
inline void endStart() {
    const std::filesystem::path path = root() / "starting.txt";
    if (std::strtol(readFirstLines(path).c_str(), nullptr, 10) != static_cast<long>(getpid())) return;
    std::error_code ec;
    std::filesystem::remove(path, ec);
}
#endif

}  // namespace cane::android::vkdriver
