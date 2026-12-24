// SlyForge hosts this entry on a dedicated Win32 window thread, with one session per loaded DLL.
#if defined(_WIN32) && SLY3_EDITOR && SLY3_SDK_EDITOR_MODULE

#include "disc.h"
#include "editor.h"
#include "langstore.h"
#include "region.h"
#include "texmod.h"
#include "../platform/platform.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <string_view>

int EditorMain(const EDITOROPTS& options, std::string* sdkError);

namespace
{
enum class Session { Fresh, Running, Finished };
constinit std::atomic<Session> g_session = Session::Fresh;

void WriteError(char* output, std::size_t capacity, std::string_view message) noexcept
{
    if (!output || capacity == 0) return;
    std::size_t n = std::min(capacity - 1, message.size());
    if (n < message.size())
        while (n > 0 && (static_cast<unsigned char>(message[n]) & 0xc0) == 0x80) --n;
    if (n) std::memcpy(output, message.data(), n);
    output[n] = '\0';
}

bool UnderDirectory(const cane::fs::path& path, const cane::fs::path& directory)
{
    auto it = path.begin();
    for (const auto& parent : directory)
    {
        if (it == path.end() || CompareStringOrdinal(it->c_str(), -1, parent.c_str(), -1, TRUE) != CSTR_EQUAL) return false;
        ++it;
    }
    return true;
}

bool Required(const char* value) { return value && *value; }
} // namespace

extern "C" __declspec(dllexport) uint32_t __cdecl SlyForgeEditorVersion() noexcept { return 1; }

extern "C" __declspec(dllexport) int __cdecl SlyForgeEditorRun(int32_t world, const char* data, const char* profile,
    const char* project, uintptr_t hwnd, const char* link, const char* script, char* error, size_t errorCapacity) noexcept
{
    WriteError(error, errorCapacity, {});
    const auto fail = [&](std::string_view message, int code = 1) {
        WriteError(error, errorCapacity, message);
        return code;
    };
    if (world < 0 || !Required(data) || !Required(profile) || !Required(project) || !Required(link) || !hwnd)
        return fail("A world, installation, SDK profile, project, viewport and status directory are required.", 2);

    DWORD parentProcess = 0;
    const DWORD parentThread = GetWindowThreadProcessId(reinterpret_cast<HWND>(hwnd), &parentProcess);
    if (!parentThread || parentProcess != GetCurrentProcessId() || parentThread == GetCurrentThreadId())
        return fail("The SDK viewport must belong to this process's separate UI thread.", 2);

    Session expected = Session::Fresh;
    if (!g_session.compare_exchange_strong(expected, Session::Running))
        return fail(expected == Session::Running ? "This editor DLL already has an active session."
                     : "Load a fresh editor DLL to start another graphics session.", 2);
    struct Finish { ~Finish() { g_session.store(Session::Finished); } } finish;

    try
    {
        const auto installRoot = cane::path(data);
        const auto profileRoot = cane::path(profile);
        const auto projectRoot = cane::path(project);
        const auto statusRoot = cane::path(link);
        if (!installRoot.is_absolute() || !profileRoot.is_absolute() || !projectRoot.is_absolute() || !statusRoot.is_absolute())
            return fail("The installation, profile, project and status paths must be absolute.", 2);
        const auto stock = cane::fs::weakly_canonical(installRoot);
        const auto sessionProfile = cane::fs::weakly_canonical(profileRoot);
        const auto sessionProject = cane::fs::weakly_canonical(projectRoot);
        const auto sessionLink = cane::fs::weakly_canonical(statusRoot);
        if (!cane::fs::is_directory(stock)) return fail("Select an extracted Sly 3 installation directory.", 2);
        if (UnderDirectory(sessionProfile, stock) || UnderDirectory(sessionProject, stock) || UnderDirectory(sessionLink, stock))
            return fail("Keep the SDK profile, project and status files outside the original installation.", 2);
        if (!cane::fs::is_directory(sessionLink) || UnderDirectory(sessionLink, sessionProject))
            return fail("Create the private status directory outside the native editor project before starting.", 2);
        if (cane::fs::is_regular_file(sessionLink / "close.txt")) return 0;

        cane::fs::create_directories(sessionProfile);
        cane::userOverride = sessionProfile;
        cane::dataOverride = stock;
        UseSynchronousEditorTextureMods();
        SetTexturePackDirectory({});

        // Same installation bootstrap used by the desktop editor, with only the SDK project's overlay enabled.
        g_disc.SetModsDirectory({});
        g_disc.SetModPackages(false, {});
        const auto languages = stock.parent_path() / "sly3-languages";
        g_disc.SetLanguagesDirectory(cane::fs::is_directory(languages) ? cane::utf8(languages) : std::string{});
        std::string message;
        if (!g_disc.FOpen(cane::utf8(stock), message)) return fail(message);
        InitLanguageStore();
        InitLanguage();

        EDITOROPTS options;
        options.record = world;
        options.project = cane::utf8(sessionProject);
        options.sdkParentWindow = hwnd;
        options.sdkDirectory = cane::utf8(sessionLink);
        if (script) options.script = script;
        RECT area{};
        if (!GetClientRect(reinterpret_cast<HWND>(hwnd), &area)) return fail("The SDK viewport closed during editor startup.");
        options.width = std::max(320L, area.right - area.left);
        options.height = std::max(200L, area.bottom - area.top);

        const int result = EditorMain(options, &message);
        if (result != 0) WriteError(error, errorCapacity, message.empty() ? "The native editor could not open the world." : message);
        return result;
    }
    catch (const std::exception& exception) { return fail(exception.what()); }
    catch (...) { return fail("The native editor stopped due to an unexpected error."); }
}

#endif
