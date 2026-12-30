#pragma once

// Windows Sly 3 only. The SDK owns the parent window and an isolated status directory;
// GLFW, the rendering context and all editor actions remain on Sly 3's existing editor thread.
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#undef GLFW_EXPOSE_NATIVE_WIN32

#include <charconv>
#include <future>
#include <string_view>
#include <utility>

namespace edimpl
{
enum class SdkEditorAction {
    None, Select, Move, Rotate, Scale, Frame, WorldTools, WorldPanel, CanvasOnly, CanvasWithPanels,
    Help, Duplicate, Copy, Paste, Undo, Redo, Focus, Top, TopFit, Perspective,
    WaterBounds, ReloadAtmosphere
};
struct SdkEditorRequest { SdkEditorAction action = SdkEditorAction::None; int oid = 0; int tab = 0; };
inline constexpr std::pair<std::string_view, int> kSdkWorldTabs[] = {
    {"world-create", 6}, {"world-prefabs", 15}, {"world-lighting", 12}, {"world-missions", 1}, {"world-scripts", 3}, {"world-water", 14}
};

class SdkEditorHost
{
public:
    bool Configure(const EDITOROPTS& options, std::string& error)
    {
        if (!options.sdkParentWindow && options.sdkDirectory.empty()) return true;
        m_parent = reinterpret_cast<HWND>(options.sdkParentWindow);
        if (!IsWindow(m_parent) || options.sdkDirectory.empty() || options.project.empty() || options.fHidden)
        {
            error = "SDK hosting needs a valid viewport HWND, status directory and editor project, with visible rendering enabled";
            return false;
        }
        m_directory = ce::pathOf(options.sdkDirectory);
        const auto project = ce::pathOf(options.project);
        std::error_code ec;
        if (!m_directory.is_absolute() || !project.is_absolute() || m_directory.lexically_normal() == project.lexically_normal() ||
            !cane::fs::is_directory(m_directory, ec))
        {
            error = "SDK hosting needs a fresh, empty absolute status directory and an absolute editor project path";
            return false;
        }
        for (cane::fs::directory_iterator it(m_directory, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename() != "close.txt" && it->path().filename() != "language.txt")
            {
                error = "SDK editor status directory already contains session data";
                return false;
            }
        if (ec) { error = "SDK editor status directory is unreadable: " + ec.message(); return false; }
        return true;
    }

    bool Active() const { return m_parent != nullptr; }
    bool Ready() const { return m_ready; }
    bool ParentAlive() const { return !Active() || IsWindow(m_parent); }
    bool ParentVisible() const { return IsWindowVisible(m_parent) && !IsIconic(GetAncestor(m_parent, GA_ROOT)); }

    std::string Language() const
    {
        if (!Active()) return {};
        auto code = ReadToken(m_directory / "language.txt");
        return code == "en" || code == "nl" ? code : std::string{};
    }

    SdkEditorRequest TakeAction()
    {
        if (!m_ready) return {};
        const auto claimed = m_directory / "action-reading.txt";
        if (!cane::atomicReplace(m_directory / "action.txt", claimed)) return {};
        const std::string token = ReadToken(claimed);
        std::error_code ec;
        cane::fs::remove(claimed, ec);
        static constexpr std::pair<std::string_view, SdkEditorAction> actions[] = {
            {"select", SdkEditorAction::Select}, {"move", SdkEditorAction::Move}, {"rotate", SdkEditorAction::Rotate},
            {"scale", SdkEditorAction::Scale}, {"frame", SdkEditorAction::Frame}, {"world-tools", SdkEditorAction::WorldTools},
            {"canvas-only", SdkEditorAction::CanvasOnly}, {"canvas-with-panels", SdkEditorAction::CanvasWithPanels},
            {"top", SdkEditorAction::Top}, {"top-fit", SdkEditorAction::TopFit}, {"perspective", SdkEditorAction::Perspective},
            {"water-bounds", SdkEditorAction::WaterBounds}, {"reload-atmosphere", SdkEditorAction::ReloadAtmosphere},
            {"help", SdkEditorAction::Help}, {"duplicate", SdkEditorAction::Duplicate}, {"copy", SdkEditorAction::Copy},
            {"paste", SdkEditorAction::Paste}, {"undo", SdkEditorAction::Undo}, {"redo", SdkEditorAction::Redo}
        };
        for (const auto& [name, action] : actions)
            if (token == name) return {action};
        for (const auto& [name, tab] : kSdkWorldTabs)
            if (token == name) return {SdkEditorAction::WorldPanel, 0, tab};
        constexpr std::string_view focusPrefix = "focus:";
        if (token.starts_with(focusPrefix))
        {
            int oid = 0;
            const auto* end = token.data() + token.size();
            const auto parsed = std::from_chars(token.data() + focusPrefix.size(), end, oid);
            if (parsed.ec == std::errc{} && parsed.ptr == end && oid > 0) return {SdkEditorAction::Focus, oid};
        }
        return {};
    }

    void SignalTool(std::string_view tool)
    {
        if (tool != m_tool && WriteMarker("tool.txt", tool)) m_tool = tool;
    }

    void SignalPanel(bool open, int tab)
    {
        std::string_view panel = open ? "world-tools" : "closed";
        if (open)
            for (const auto& [name, number] : kSdkWorldTabs)
                if (tab == number) { panel = name; break; }
        if (panel != m_panel && WriteMarker("panel.txt", panel)) m_panel = panel;
    }

    void SignalCanvas(bool canvasOnly)
    {
        const std::string_view canvas = canvasOnly ? "full" : "docked";
        if (canvas != m_canvas && WriteMarker("canvas.txt", canvas)) m_canvas = canvas;
    }

    void SignalProjection(bool top)
    {
        const std::string_view view = top ? "top" : "perspective";
        if (view != m_projection && WriteMarker("projection.txt", view)) m_projection = view;
    }

    // The WPF host owns save, build, launch and return to the same viewport.
    // Keep an unread request intact, even across a second physical click.
    bool RequestPlay()
    {
        if (!m_ready) return false;
        std::error_code ec;
        if (cane::fs::exists(m_directory / "play.request",ec)) return true;
        if (ec || !WriteMarker("play.request",std::to_string(m_playSerial+1),false)) return false;
        ++m_playSerial;
        return true;
    }

    void RequestFocusToggle()
    {
        WriteMarker("focus-request.txt", "toggle");
    }

    void RequestProjectSave()
    {
        WriteMarker("project-save-request.txt", "save");
    }

    void EnableChildInputFocus(GLFWwindow* window)
    {
        // GLFW captures the mouse on button press but only a top-level GLFW window gains focus automatically.
        // Install before ImGui so its mouse callback continues to receive every event.
        s_previousMouseButton = glfwSetMouseButtonCallback(window, [](GLFWwindow* child, int button, int action, int mods) {
            if (action == GLFW_PRESS)
            {
                const HWND handle = glfwGetWin32Window(child);
                if (GetFocus() != handle) SetFocus(handle);
            }
            if (s_previousMouseButton) s_previousMouseButton(child, button, action, mods);
        });
    }

    void SignalLanguage(const std::string& language)
    {
        if (language != m_language && WriteMarker("ui-language.txt", language)) m_language = language;
    }

    bool Attach(GLFWwindow* window)
    {
        m_window = glfwGetWin32Window(window);
        if (!m_window || !ParentAlive()) return false;
        const LONG_PTR style = GetWindowLongPtrW(m_window, GWL_STYLE);
        const LONG_PTR childStyle = (style & ~LONG_PTR(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU)) |
            WS_CHILD | WS_CLIPSIBLINGS;
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(m_window, GWL_STYLE, childStyle) && GetLastError() != ERROR_SUCCESS) return false;
        const LONG_PTR exStyle = GetWindowLongPtrW(m_window, GWL_EXSTYLE);
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(m_window, GWL_EXSTYLE, exStyle & ~LONG_PTR(WS_EX_APPWINDOW))
            && GetLastError() != ERROR_SUCCESS) return false;
        SetLastError(ERROR_SUCCESS);
        if (!SetParent(m_window, m_parent) && GetLastError() != ERROR_SUCCESS) return false;
        if (GetParent(m_window) != m_parent) return false;
        Resize(SWP_FRAMECHANGED);
        return true;
    }

    void Resize(UINT flags = 0)
    {
        RECT area{};
        if (!GetClientRect(m_parent, &area)) return;
        const int width = area.right - area.left;
        const int height = area.bottom - area.top;
        if (width <= 0 || height <= 0 || (width == m_width && height == m_height)) return;
        if (SetWindowPos(m_window, nullptr, 0, 0, width, height, flags | SWP_NOZORDER | SWP_NOACTIVATE))
        {
            m_width = width;
            m_height = height;
        }
    }

    void SignalReady()
    {
        if (m_ready || !ParentAlive() || GetParent(m_window) != m_parent) return;
        // The editor loop calls this after its first buffer swap. Until then the child stays hidden.
        ShowWindow(m_window, SW_SHOWNA);
        WriteMarker("recovery-version.txt", "1");
        WriteMarker("environment-link.txt","1",false);
        m_ready = WriteMarker("ready.txt", std::to_string(reinterpret_cast<std::uintptr_t>(m_window)));
    }

    void SignalWaterBounds(std::string_view payload)
    {
        if (!WriteMarker("water-bounds.json",payload,false))
            WriteMarker("water-bounds.json","{}",false);
    }

    void SignalEnvironmentReloaded(bool ok)
    {
        WriteMarker("atmosphere-loaded.txt",ok ? "ok" : "error",false);
    }

    void SignalDirty(bool dirty, bool level)
    {
        // Keep the original marker for older clients. A library-only change still
        // needs autosave and Ctrl+S, but must not reroute F5 or be exported.
        const std::string_view kind = !dirty ? "" : level ? "dirty" : "authoring";
        if (m_dirty == kind) return;
        if (dirty)
        {
            if (WriteMarker("dirty.txt", kind)) m_dirty = kind;
        }
        else
        {
            std::error_code ec;
            cane::fs::remove(m_directory / "dirty.txt", ec);
            if (!ec) m_dirty = {};
        }
    }

    // Only the editor thread reads project state. The writer owns detached part bytes
    // and a private manifest, and cannot commit the current project or clear its dirty flag.
    template<class Prepare>
    void PumpRecovery(const ce::Project& project, const ce::Installation& installation, bool pendingScript, Prepare prepare)
    {
        if (m_checkpoint.valid() && m_checkpoint.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            WriteMarker(m_checkpointResponse.c_str(), m_checkpoint.get());
        if (project.editing()) return;
        if (project.dirty() && project.revision() != m_lastRevision &&
            WriteMarker("recovery-revision.txt", std::to_string(project.revision())))
            m_lastRevision = project.revision();
        if (m_checkpoint.valid()) return;
        const auto request = m_directory / "recovery.txt";
        std::error_code ec;
        if (!cane::fs::exists(request, ec)) return;
        const std::string nonce = ReadToken(request);
        if (!cane::fs::remove(request, ec) || nonce.size() != 24 || nonce.find_first_not_of("0123456789abcdef") != std::string::npos) return;
        const std::string folder = "recovery-" + nonce;
        const std::string response = folder + ".result";
        if (pendingScript)
        {
            WriteMarker(response.c_str(), "The native script contains unapplied changes.");
            return;
        }
        if (!project.dirty())
        {
            WriteMarker(response.c_str(), "clean");
            return;
        }
        try
        {
            auto metadata = project.manifest;
            prepare(metadata);
            metadata.dir = m_directory / folder;
            const auto paths = project.changedParts();
            std::vector<std::vector<uint8_t>> parts(paths.size());
            for (std::size_t n = 0; n < paths.size(); ++n)
                if (!project.readPart(paths[n], parts[n]))
                    throw std::runtime_error("Cannot read a changed world part.");
            // Templates also exist in projects with no placed instances. Snapshot their
            // bytes on this thread so the worker cannot see a later save or a closed session.
            auto templates = CaptureTemplates(project.dir / "prefabs");
            m_checkpointResponse = response;
            m_checkpoint = std::async(std::launch::async,
                [installation, paths, metadata = std::move(metadata), parts = std::move(parts),
                 templates = std::move(templates)]() mutable -> std::string {
                    try
                    {
                        if (!cane::fs::create_directory(metadata.dir))
                            throw std::runtime_error("Recovery directory already exists.");
                        metadata.worlds = ce::worldsOfParts(installation, paths);
                        for (std::size_t n = 0; n < paths.size(); ++n)
                            if (!ce::writeFile(metadata.dir / cane::mods::kFilesFolder / ce::pathOf(paths[n]), parts[n]))
                                throw std::runtime_error("Cannot write a world recovery part.");
                        for (const auto& [name, bytes] : templates)
                            if (!ce::writeFile(metadata.dir / "prefabs" / name, bytes))
                                throw std::runtime_error("Cannot write a prefab checkpoint.");
                        std::string error;
                        if (!cane::mods::writeManifest(metadata, error)) throw std::runtime_error(error);
                        return "ready";
                    }
                    catch (const std::exception& e) { return e.what(); }
                });
        }
        catch (const std::exception& e) { WriteMarker(response.c_str(), e.what()); }
    }

    bool TakeSaveRequest()
    {
        if (!m_ready) return false;
        std::error_code ec;
        return cane::fs::remove(m_directory / "save.txt", ec);
    }

    bool TakeCloseRequest()
    {
        std::error_code ec;
        return Active() && cane::fs::remove(m_directory / "close.txt", ec);
    }

    bool FinishSave(bool success, std::string_view message)
    {
        return WriteMarker(success ? "saved.txt" : "save-error.txt", message);
    }

private:
    using TemplateFiles = std::vector<std::pair<cane::fs::path, std::vector<uint8_t>>>;

    static TemplateFiles CaptureTemplates(const cane::fs::path& directory)
    {
        TemplateFiles entries;
        if (!cane::fs::exists(directory)) return entries;
        const auto plain = [](const cane::fs::path& path) {
            const DWORD flags = GetFileAttributesW(path.c_str());
            return flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_REPARSE_POINT);
        };
        if (!plain(directory)) throw std::runtime_error("Invalid project prefab directory.");
        std::uintmax_t remaining = 512u * 1024 * 1024;
        for (const auto& entry : cane::fs::directory_iterator(directory))
        {
            const auto& path = entry.path();
            const auto name = ce::utf8(path.filename());
            if (!plain(path) || !entry.is_regular_file() ||
                !(name.ends_with(".prefab.json") || name.ends_with(".png")))
                throw std::runtime_error("Unexpected entry in the project prefab directory.");
            const auto size = entry.file_size();
            if (size > 16u * 1024 * 1024 || size > remaining || entries.size() >= 8192)
                throw std::runtime_error("Project prefab checkpoint exceeds the project limits.");
            std::vector<uint8_t> bytes;
            if (!ce::readFile(path, bytes) || bytes.size() != size)
                throw std::runtime_error("Cannot read a prefab for recovery.");
            entries.emplace_back(path.filename(), std::move(bytes));
            remaining -= size;
        }
        return entries;
    }

    static std::string ReadToken(const cane::fs::path& path)
    {
        // A WPF-side atomic replacement can proceed even while this handle reads the previous marker.
        const HANDLE input = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (input == INVALID_HANDLE_VALUE) return {};
        char bytes[32];
        DWORD length = 0;
        const bool read = ReadFile(input, bytes, sizeof(bytes), &length, nullptr) != FALSE;
        CloseHandle(input);
        if (!read || length == sizeof(bytes)) return {};
        std::string_view word(bytes, length);
        const auto end = word.find_last_not_of(" \t\r\n");
        return end == std::string_view::npos ? std::string{} : std::string(word.substr(0, end + 1));
    }

    bool WriteMarker(const char* name, std::string_view message, bool newline=true)
    {
        const auto temporary = m_directory / (std::string(name) + ".tmp");
        std::vector<uint8_t> bytes(message.begin(), message.end());
        if (newline) bytes.push_back('\n');
        return ce::writeFile(temporary, bytes) && cane::atomicReplace(temporary, m_directory / name);
    }

    inline static thread_local GLFWmousebuttonfun s_previousMouseButton = nullptr;
    HWND m_parent = nullptr;
    HWND m_window = nullptr;
    cane::fs::path m_directory;
    int m_width = 0;
    int m_height = 0;
    bool m_ready = false;
    std::string_view m_dirty;
    std::string_view m_tool;
    std::string_view m_panel;
    std::string_view m_canvas;
    std::string_view m_projection;
    uint64_t m_playSerial=0;
    std::string m_language;
    uint64_t m_lastRevision = 0;
    std::string m_checkpointResponse;
    // The async writer joins before the SDK removes the session scratch directory.
    std::future<std::string> m_checkpoint;
};
} // namespace edimpl
