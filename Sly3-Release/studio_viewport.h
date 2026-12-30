#pragma once
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
#ifndef GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#endif
#include <GLFW/glfw3native.h>
#include <tlhelp32.h>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include "display.h"
#include "studio_input.h"

// A Studio-only session. The editor keeps its own graphics context and selection
// alive. The game has its own freshly built mod snapshot and disposable save.
namespace slyforge {
class StudioViewport {
    HWND surface_ = nullptr, view_ = nullptr;
    HANDLE token_ = nullptr;
    DWORD owner_ = 0;
    StudioInput input_;
    int w_ = 0, h_ = 0;

    static DWORD parentProcess() {
        const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return 0;
        PROCESSENTRY32W row{};
        row.dwSize = sizeof(row);
        DWORD parent = 0;
        if (Process32FirstW(snapshot, &row)) do {
            if (row.th32ProcessID == GetCurrentProcessId()) {
                parent = row.th32ParentProcessID;
                break;
            }
        } while (Process32NextW(snapshot, &row));
        CloseHandle(snapshot);
        return parent;
    }
    bool live() const {
        DWORD pid = 0;
        return owner_ && surface_ && token_ && GetWindowThreadProcessId(surface_, &pid) && pid == owner_ &&
            GetPropW(surface_, L"SlyForgePlayTarget") == token_;
    }
    bool resize() {
        RECT box{};
        if (!GetClientRect(surface_, &box)) return false;
        int w = box.right, h = box.bottom;
        if (w < 2 || h < 2 || (w == w_ && h == h_)) return true;
        if (!SetWindowPos(view_, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)) return false;
        w_ = w; h_ = h;
        return true;
    }

public:
    bool begin(bool windowed) {
        const char* text = std::getenv("SLY3_STUDIO_VIEWPORT");
        if (!windowed || !text || !*text) return true;
        const std::string_view s(text);
        const auto sep = s.find(':');
        if (sep == s.npos) return false;
        std::uintptr_t parent{}, token{};
        const auto first = std::from_chars(s.data(), s.data() + sep, parent);
        const auto last = std::from_chars(s.data() + sep + 1, s.data() + s.size(), token);
        if (first.ec != std::errc{} || first.ptr != s.data()+sep ||
            last.ec != std::errc{} || last.ptr != s.data()+s.size()) return false;
        surface_ = reinterpret_cast<HWND>(parent);
        token_ = reinterpret_cast<HANDLE>(token);
        owner_ = parentProcess();
        return live() && (GetWindowLongPtrW(surface_, GWL_STYLE) & WS_CHILD);
    }
    bool requested() const { return surface_ != nullptr; }
    bool attach(GLFWwindow* window) {
        if (!requested()) return true;
        if (!live() || !(view_ = glfwGetWin32Window(window))) return false;
        const auto style = (GetWindowLongPtrW(view_, GWL_STYLE) & ~(WS_POPUP | WS_OVERLAPPEDWINDOW)) |
                           WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        SetLastError(0);
        if (!SetWindowLongPtrW(view_, GWL_STYLE, style) && GetLastError()) return false;
        SetLastError(0);
        if (!SetParent(view_, surface_) && GetLastError()) return false;
        if (GetParent(view_) != surface_ || !resize()) return false;
        if (!input_.attach(window, view_)) return false;
        g_slyStudioViewport = window;
        ShowWindow(view_, SW_SHOWNOACTIVATE);
        if (GetForegroundWindow() == GetAncestor(surface_, GA_ROOT)) SetFocus(view_);
        std::printf("studio: level viewport ready %dx%d\n",w_,h_);
        return true;
    }
    bool tick(GLFWwindow* window) {
        if (!view_) return true;
        if (!live() || GetParent(view_) != surface_ || !resize()) return false;
        if (input_.stopRequested()) return false;
        if (!input_.hasFocus()) return true;
        const bool shift = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
            glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
        if (shift && glfwGetKey(window, GLFW_KEY_F1) == GLFW_PRESS) {
            input_.capture(false, false);
            SetFocus(GetAncestor(surface_, GA_ROOT));
            return true;
        }
        return !shift || glfwGetKey(window, GLFW_KEY_F5) != GLFW_PRESS;
    }
    ~StudioViewport() { if (view_) g_slyStudioViewport = nullptr; }
};
}
#endif
