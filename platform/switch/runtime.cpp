// See runtime.h.
#include "runtime.h"
#include "core_policy.h"
#include "installer.h"
#include "io_worker.h"
#include "saltynx.h"
#include "deko/gl_deko.h"

#include <switch.h>
extern "C" {
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <new>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <vector>

#if !defined(__SWITCH2__)
extern "C" {
// The launcher's and the installers' handheld configuration (CPU 1020 MHz, GPU 384 MHz, memory 1331 MHz), one of the
// system's own profiles; docked keeps the system's default. A game switches to kGameHandheldConfiguration (RunGame).
// (Not on the Switch 2: libounce ends the program when the system refuses one of these Switch profiles.)
u32 __nx_applet_PerformanceConfiguration[2] = {0x00020004, 0};
}
#endif

namespace CaneSwitch
{
namespace
{
Game g_game;
Paths g_paths;
int g_boostDepth = 0;
bool g_boostActive = false;
bool g_nextLoadSet = false;
bool g_started = false;
bool g_gameConfiguration = false;
// The cores the threads may use, within the process's: 0-2 on the Switch, 0-5 on the Switch 2.
#if defined(__SWITCH2__)
constexpr u64 kUsableCores = 0x3F;
#else
constexpr u64 kUsableCores = 0x7;
#endif
u64 g_allowedCores = 0x7;
// Every core but the game thread's (core 0)
u64 WorkerCores() { return g_allowedCores & ~u64(1); }

// A game's handheld configuration (CPU 1020 MHz, GPU 460.8 MHz, memory 1331 MHz), the system profile retail games use
// for their handheld boost. It is set for the Normal (handheld) mode only, so docking and undocking need nothing.
constexpr u32 kGameHandheldConfiguration = 0x92220008;
constexpr u32 kLauncherHandheldConfiguration = 0x00020004;   // (__nx_applet_PerformanceConfiguration's)
void SetGameConfiguration(bool game)
{
    if (game == g_gameConfiguration) return;
#if defined(__SWITCH2__)
    g_gameConfiguration = game;
#else
    const u32 configuration = game ? kGameHandheldConfiguration : kLauncherHandheldConfiguration;
    if (R_SUCCEEDED(apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, configuration))) g_gameConfiguration = game;
#endif
}

bool IsDirectory(const std::string& p)
{
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool IsFile(const std::string& p)
{
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
void MakeDirectories(const std::string& p)
{
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
}

// The console's language as the PC builds read the system's (LANG), so a European disc starts in the player's
// language.
void SetLanguageFromSystem()
{
    u64 code = 0;
    SetLanguage language = SetLanguage_ENUS;
    if (R_FAILED(setInitialize())) return;
    if (R_SUCCEEDED(setGetSystemLanguage(&code))) setMakeLanguage(code, &language);
    setExit();
    const char* iso = "en";
    switch (language)
    {
    case SetLanguage_JA: iso = "ja"; break;
    case SetLanguage_FR: case SetLanguage_FRCA: iso = "fr"; break;
    case SetLanguage_DE: iso = "de"; break;
    case SetLanguage_IT: iso = "it"; break;
    case SetLanguage_ES: case SetLanguage_ES419: iso = "es"; break;
    case SetLanguage_NL: iso = "nl"; break;
    case SetLanguage_PT: case SetLanguage_PTBR: iso = "pt"; break;
    case SetLanguage_KO: iso = "ko"; break;
    case SetLanguage_ZHCN: case SetLanguage_ZHTW: case SetLanguage_ZHHANS: case SetLanguage_ZHHANT: iso = "zh"; break;
    case SetLanguage_RU: iso = "ru"; break;
    default: break;
    }
    setenv("LANG", iso, 1);
}

// The console's time zone for localtime (newlib reads TZ and knows no other; without it every time is shown in UTC).
void SetTimeZoneFromSystem()
{
    TimeCalendarTime calendar{};
    TimeCalendarAdditionalInfo info{};
    if (R_FAILED(timeToCalendarTimeWithMyRule(u64(std::time(nullptr)), &calendar, &info))) return;
    char zone[32];
    const int east = info.offset, apart = east < 0 ? -east : east;
    std::snprintf(zone, sizeof(zone), "LOC%c%02d:%02d", east < 0 ? '+' : '-', apart / 3600, apart / 60 % 60);   // (POSIX counts westwards)
    setenv("TZ", zone, 1);
    tzset();
}

// Every pthread (std::thread, FFmpeg's, std::async) starts in ThreadEntry, on the worker cores in turn, leaving core 0
// to the game.
struct Trampoline
{
    void* (*func)(void*);
    void* arg;
};
std::atomic<unsigned> g_threadCount{0};
void* ThreadEntry(void* p)
{
    const Trampoline t = *static_cast<Trampoline*>(p);
    delete static_cast<Trampoline*>(p);
    const u64 mask = WorkerCores();
    if (mask)
    {
        const unsigned n = g_threadCount.fetch_add(1) % unsigned(__builtin_popcountll(mask));
        u64 rest = mask;
        for (unsigned i = 0; i < n; ++i) rest &= rest - 1;   // (the n-th worker core)
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, __builtin_ctzll(rest), mask);
    }
    return t.func(t.arg);
}

// The detached threads (__syscall_thread_detach below) that were not joined yet
std::mutex g_detachedLock;
std::vector<pthread_t> g_detached;
// (libnx's struct __pthread_t begins with its Thread)
bool Ended(pthread_t thread) { return R_SUCCEEDED(waitSingleHandle(reinterpret_cast<Thread*>(thread)->handle, 0)); }
void JoinEndedThreads()
{
    std::vector<pthread_t> ended;
    {
        std::lock_guard lock(g_detachedLock);
        const auto keep = std::partition(g_detached.begin(), g_detached.end(), [](pthread_t t) { return !Ended(t); });
        ended.assign(keep, g_detached.end());
        g_detached.erase(keep, g_detached.end());
    }
    for (pthread_t t : ended) pthread_join(t, nullptr);
}
}  // namespace

void JoinDetachedThreads()
{
    for (;;)
    {
        std::vector<pthread_t> all;
        {
            std::lock_guard lock(g_detachedLock);
            all.swap(g_detached);
        }
        if (all.empty()) return;
        for (pthread_t t : all) pthread_join(t, nullptr);   // (which may have started others)
    }
}

const Paths& GetPaths() { return g_paths; }

std::string Ps3HdTexturePack(const Game& game)
{
    const std::string pack = g_paths.base + "/user/" + game.key + "/PS3 HD";
    return IsFile(pack + "/Textures.pak") || IsDirectory(pack + "/Textures") ? pack : std::string();
}

bool Docked() { return appletGetOperationMode() == AppletOperationMode_Console; }

void PinGameThread()
{
    if (g_allowedCores & 1) svcSetThreadCoreMask(CUR_THREAD_HANDLE, 0, 1);
}
void PinSoundThread()
{
    const u64 mask = WorkerCores();
    if (!mask) return;
    const int mixer = MixerCore();
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, mixer >= 0 && ((mask >> mixer) & 1) ? mixer : __builtin_ctzll(mask), mask);
}
void LowerThreadPriority() { svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B); }
int MixerCore() { return (g_allowedCores & 4) ? 2 : (g_allowedCores & 2) ? 1 : -2; }
int IoCore() { return (g_allowedCores & 2) ? 1 : (g_allowedCores & 4) ? 2 : -2; }

void BeginLoadingBoost()
{
    if (g_boostDepth++ != 0) return;
    g_boostActive = R_SUCCEEDED(appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad));
}
void EndLoadingBoost()
{
    if (g_boostDepth > 0 && --g_boostDepth == 0 && g_boostActive)
    {
        // (on the Switch 2 too: CancelCpuBoostMode leaves the boost on)
        appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
        g_boostActive = false;
    }
}

void ErrorScreen(const char* message)
{
    // (the deko3d backends set the window's flip for their lower-left origin, and it outlives their swapchains: the
    // console's text would show upside down)
    nwindowSetTransform(nwindowGetDefault(), 0);
    consoleInit(nullptr);
    std::printf("\x1b[2J\x1b[1;1HSafeHouse - %s\n\n%s\n\nPress + to leave.\n", g_game.title, message);
    PadState pad;
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&pad);
    while (appletMainLoop())
    {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
}

bool ChainLoad(const std::string& nro, const std::string& arguments)
{
    if (!envHasNextLoad()) return false;
    const std::string argv = "\"" + nro + "\"" + (arguments.empty() ? "" : " " + arguments);
    if (R_FAILED(envSetNextLoad(nro.c_str(), argv.c_str()))) return false;
    g_nextLoadSet = true;
    return true;
}
bool RestartSelf()
{
    return !g_paths.self.empty() && ChainLoad(g_paths.self, g_game.run ? std::string("--game ") + g_game.key : std::string());
}

bool Startup(int& argc, char**& argv, const Game& game)
{
    // (the process's first part, the launcher or a game started with --game; a game the launcher starts comes second)
    const bool first = !g_started;
    g_game = game;
    if (first)
    {
        // the folder: the .nro's own when it was started from the SD card, else sdmc:/switch/SafeHouse
        std::string base = "sdmc:/switch/SafeHouse";
        if (argc > 0 && argv[0] && std::strncmp(argv[0], "sdmc:/", 6) == 0)
        {
            const std::string self = argv[0];
            const size_t slash = self.find_last_of('/');
            if (slash != std::string::npos && slash > 5 && IsDirectory(self.substr(0, slash))) base = self.substr(0, slash);
            if (IsFile(self)) g_paths.self = self;
        }
        g_paths.base = base;
    }
    g_paths.data = g_paths.base + "/" + game.key;
    g_paths.user = g_paths.base + "/user/" + game.key;
    if (first)
    {
        u64 cores = 0;
        if (R_SUCCEEDED(svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (cores & kUsableCores))
            g_allowedCores = cores & kUsableCores;
        PinGameThread();
        SetLanguageFromSystem();
        SetTimeZoneFromSystem();
        // ShadowNet's sign-in, for the launcher and the games (shadownet/shadownet.h): beside user/, not in it, so that a
        // copy of the saves does not carry the account along
        setenv("SAFEHOUSE_SHADOWNET_DIR", (g_paths.base + "/shadownet").c_str(), 1);
    }
    CaneDeko::SetShaderSet(game.key);
    g_started = true;

    if (first)
    {
        const AppletType type = appletGetAppletType();
        if (type != AppletType_Application && type != AppletType_SystemApplication)
        {
#if defined(__SWITCH2__)
            ErrorScreen("SafeHouse needs the full memory of a game: start kaiHEN's Homebrew Menu by holding R while\n"
                        "launching a game.");
#else
            ErrorScreen("SafeHouse needs the full memory of a game: start the Homebrew Menu by holding R while launching a game\n"
                        "(title takeover), not from the Album.");
#endif
            return false;
        }
        // A sleep/wake cycle can leave focus and the output size unchanged.
        appletSetRestartMessageEnabled(true);
        saltynx_start();
        CaneIo::Initialize();
    }
    if (game.installed)
    {
        MakeDirectories(g_paths.user);
        if (!game.installed(g_paths.data))
        {
            if (!game.install)
            {
                ErrorScreen("The game is not installed.");
                return false;
            }
            if (!RunInstaller(*game.install)) return false;
        }
    }
    return true;
}

// (here and not in a header: each game's object has its own copy of what a header defines)
namespace
{
// A file that was being replaced when the console went off (__wrap_rename): the old one back.
void RecoverFiles(const std::string& folder)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".previous") found.push_back(it->path());
    for (const fs::path& previous : found)
    {
        const std::string file = previous.string().substr(0, previous.string().size() - std::strlen(".previous"));
        if (!IsFile(file)) std::rename(previous.c_str(), file.c_str());
    }
}

std::mutex g_gameEndLock;
std::vector<std::pair<int, std::function<void()>>> g_gameEnd;
void EndGameThreads()
{
    for (;;)
    {
        std::function<void()> stop;
        {
            std::lock_guard lock(g_gameEndLock);
            if (g_gameEnd.empty()) return;
            stop = std::move(g_gameEnd.back().second);
            g_gameEnd.pop_back();
        }
        stop();
    }
}
}  // namespace
int AtGameEnd(std::function<void()> stop)
{
    static int next = 0;
    std::lock_guard lock(g_gameEndLock);
    g_gameEnd.emplace_back(++next, std::move(stop));
    return next;
}
void CancelAtGameEnd(int id)
{
    std::lock_guard lock(g_gameEndLock);
    std::erase_if(g_gameEnd, [id](const auto& e) { return e.first == id; });
}

int RunGame(const Game& game, int argc, char** argv, void (*beforePlay)())
{
    // (a game without its main: its installer only)
    if (!Startup(argc, argv, game) || !game.run)
    {
        ReleaseGraphics();   // (the installer's screen, when it ran: the window back to the system)
        Shutdown();
        return 0;
    }
    RecoverFiles(g_paths.user + "/Saves");
    if (beforePlay) beforePlay();
    // (a game with its own graphics backend: the launcher's or the installer's window closed, the screen its own)
    UseGraphics(game.graphics);
    SetGameConfiguration(true);
    // the game as the PC launcher starts it: the installation, the user folder and the PS3 HD textures when present
    std::vector<std::string> args = {argc > 0 && argv[0] ? argv[0] : game.key, "--data-dir", g_paths.data, "--user-dir", g_paths.user};
    if (const std::string pack = Ps3HdTexturePack(game); !pack.empty())
    {
        args.push_back("--texture-pack");
        args.push_back(pack);
    }
    std::vector<char*> av;
    for (std::string& a : args) av.push_back(a.data());
    av.push_back(nullptr);
    int rc = 1;
    std::string failure;
    try
    {
        rc = game.run(int(args.size()), av.data());
        if (rc != 0) failure = "The game stopped with an error (code " + std::to_string(rc) + ").";
    }
    catch (const std::exception& e) { failure = std::string("The game stopped: ") + e.what(); }
    catch (...) { failure = "The game stopped: an unknown error."; }
    EndGameThreads();
    // (a game returning early, as on an error, still has its window and its audio)
    ReleaseGraphics();
    StopAudio();
    if (!failure.empty()) ErrorScreen(failure.c_str());
    Shutdown();
    return rc;
}

void Shutdown()
{
    JoinDetachedThreads();
    StopAudio();
    EndLoadingBoost();
    SetGameConfiguration(false);   // (the next program, the launcher or the Homebrew Menu, with the launcher's configuration)
    saltynx_stop();
    CaneIo::Shutdown();
    // after a game: the launcher, SafeHouse.nro again with the game selected (unless the game chose its next program)
    if (g_started && g_game.installed && !g_nextLoadSet && !g_paths.self.empty()) ChainLoad(g_paths.self, std::string("--from ") + g_game.key);
}
}  // namespace CaneSwitch

// ProjectCane's helper threads (core_policy.h): the runtime's cores
namespace CaneThreads
{
int IoCore() { return CaneSwitch::IoCore(); }
}

// getenv, cached per thread by the name's address and text: the games read their environment switches from hot code,
// and newlib locks and scans the whole environment on every call. setenv, unsetenv and putenv are wrapped too (--wrap
// in cmake/Switch.cmake) and invalidate the cache, so a cached answer is always the one newlib would give.
namespace
{
std::atomic<uint32_t> g_envVersion{1};
struct EnvCacheEntry
{
    const char* key;
    uint32_t version;
    char* value;
    char name[44];
};
constexpr unsigned kEnvCacheEntries = 256;
thread_local EnvCacheEntry* t_envCache = nullptr;
}  // namespace
extern "C" char* __real_getenv(const char* name);
extern "C" int __real_setenv(const char* name, const char* value, int overwrite);
extern "C" int __real_unsetenv(const char* name);
extern "C" int __real_putenv(char* string);
extern "C" char* __wrap_getenv(const char* name)
{
    const size_t length = name ? std::strlen(name) : sizeof(EnvCacheEntry::name);
    if (length >= sizeof(EnvCacheEntry::name)) return __real_getenv(name);
    if (!t_envCache && !(t_envCache = new (std::nothrow) EnvCacheEntry[kEnvCacheEntries]())) return __real_getenv(name);
    const uint32_t version = g_envVersion.load(std::memory_order_acquire);
    EnvCacheEntry& e = t_envCache[(reinterpret_cast<uintptr_t>(name) >> 2) % kEnvCacheEntries];
    if (e.key == name && e.version == version && std::memcmp(e.name, name, length + 1) == 0) return e.value;
    char* value = __real_getenv(name);
    e.key = name;
    e.version = version;
    e.value = value;
    std::memcpy(e.name, name, length + 1);
    return value;
}
extern "C" int __wrap_setenv(const char* name, const char* value, int overwrite)
{
    const int r = __real_setenv(name, value, overwrite);
    g_envVersion.fetch_add(1, std::memory_order_release);
    return r;
}
extern "C" int __wrap_unsetenv(const char* name)
{
    const int r = __real_unsetenv(name);
    g_envVersion.fetch_add(1, std::memory_order_release);
    return r;
}
extern "C" int __wrap_putenv(char* string)
{
    const int r = __real_putenv(string);
    g_envVersion.fetch_add(1, std::memory_order_release);
    return r;
}

// FFmpeg interprets "sdmc:" in Sly 1's cutscene paths as a URL protocol. Select its file
// protocol explicitly so the complete device path reaches newlib.
extern "C" int __real_avformat_open_input(AVFormatContext**, const char*, const AVInputFormat*, AVDictionary**);
extern "C" int __wrap_avformat_open_input(AVFormatContext** context, const char* url, const AVInputFormat* format, AVDictionary** options)
{
    if (url && std::strncmp(url, "sdmc:/", 6) == 0)
    {
        const std::string file = std::string("file:") + url;
        return __real_avformat_open_input(context, file.c_str(), format, options);
    }
    return __real_avformat_open_input(context, url, format, options);
}

// Every pthread starts through CaneSwitch::ThreadEntry, which sets its cores (--wrap in cmake/Switch.cmake).
extern "C" int __real___syscall_thread_create(struct __pthread_t** thread, void* (*func)(void*), void* arg, void* stack_addr, size_t stack_size);
extern "C" int __wrap___syscall_thread_create(struct __pthread_t** thread, void* (*func)(void*), void* arg, void* stack_addr, size_t stack_size)
{
    CaneSwitch::JoinEndedThreads();
    auto* t = new CaneSwitch::Trampoline{func, arg};
    // (at least 256 KB of stack: the sound and decoder threads go deeper than libnx's default)
    if (!stack_addr && stack_size < (256u << 10)) stack_size = 256u << 10;
    const int r = __real___syscall_thread_create(thread, CaneSwitch::ThreadEntry, t, stack_addr, stack_size);
    if (r) delete t;
    return r;
}

// pthread_detach: libnx has none, newlib's then fails, and std::thread::detach ends the program for it. A detached thread
// is kept here and joined once it has ended: when the next one starts, or at the end (JoinDetachedThreads).
extern "C" int __syscall_thread_detach(struct __pthread_t* thread)
{
    std::lock_guard lock(CaneSwitch::g_detachedLock);
    CaneSwitch::g_detached.push_back(thread);
    return 0;
}

// The SD card has no permissions, and libnx refuses to set any: std::filesystem::copy_file then fails for every file (a
// save's backup, the import of an older save).
extern "C" int __wrap_chmod(const char*, mode_t) { return 0; }
extern "C" int __wrap_fchmod(int, mode_t) { return 0; }

// rename over a file, as everywhere else: the SD card's file system refuses it. The old file is <file>.previous until
// the new one is in place (platform/switch/file_io.h, which some of the games' files have of their own).
extern "C" int __real_rename(const char* from, const char* to);
extern "C" int __wrap_rename(const char* from, const char* to)
{
    if (__real_rename(from, to) == 0) return 0;
    const int refused = errno;
    if (!CaneSwitch::IsFile(from) || !CaneSwitch::IsFile(to))
    {
        errno = refused;
        return -1;
    }
    const std::string previous = std::string(to) + ".previous";
    std::remove(previous.c_str());
    if (__real_rename(to, previous.c_str()) != 0) return -1;
    if (__real_rename(from, to) != 0)
    {
        const int failed = errno;
        __real_rename(previous.c_str(), to);
        errno = failed;
        return -1;
    }
    std::remove(previous.c_str());
    return 0;
}
