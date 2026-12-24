#pragma once

// Windows Sly 3 only. The SDK owns the parent window and an isolated status directory;
// GLFW, the rendering context and all editor actions remain on Sly 3's existing editor thread.
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#undef GLFW_EXPOSE_NATIVE_WIN32

#include <charconv>
#include <string_view>
#include <utility>

namespace edimpl
{
enum class SdkEditorAction { None, Select, Move, Rotate, Scale, Frame, WorldTools, Help, Duplicate, Copy, Paste, Undo, Redo, Focus };
struct SdkEditorRequest { SdkEditorAction action = SdkEditorAction::None; int oid = 0; };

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
            {"help", SdkEditorAction::Help}, {"duplicate", SdkEditorAction::Duplicate}, {"copy", SdkEditorAction::Copy},
            {"paste", SdkEditorAction::Paste}, {"undo", SdkEditorAction::Undo}, {"redo", SdkEditorAction::Redo}
        };
        for (const auto& [name, action] : actions)
            if (token == name) return {action};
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
        SetLastError(ERROR_SUCCESS);
        if (!SetParent(m_window, m_parent) && GetLastError() != ERROR_SUCCESS) return false;
        Resize(SWP_FRAMECHANGED);
        ShowWindow(m_window, SW_SHOWNA);
        return GetParent(m_window) == m_parent;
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
        if (!m_ready)
            m_ready = WriteMarker("ready.txt", std::to_string(reinterpret_cast<std::uintptr_t>(m_window)));
    }

    void SignalDirty(bool dirty)
    {
        if (m_dirty == dirty) return;
        if (dirty)
        {
            if (WriteMarker("dirty.txt", "dirty")) m_dirty = true;
        }
        else
        {
            std::error_code ec;
            cane::fs::remove(m_directory / "dirty.txt", ec);
            if (!ec) m_dirty = false;
        }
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

    bool WriteMarker(const char* name, std::string_view message)
    {
        const auto temporary = m_directory / (std::string(name) + ".tmp");
        std::vector<uint8_t> bytes(message.begin(), message.end());
        bytes.push_back('\n');
        return ce::writeFile(temporary, bytes) && cane::atomicReplace(temporary, m_directory / name);
    }

    HWND m_parent = nullptr;
    HWND m_window = nullptr;
    cane::fs::path m_directory;
    int m_width = 0;
    int m_height = 0;
    bool m_ready = false;
    bool m_dirty = false;
    std::string_view m_tool;
    std::string m_language;
};
} // namespace edimpl
