#pragma once
#include <GLFW/glfw3.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace slyforge {
#ifdef _WIN32
// In the Win32 GLFW backend both GLFW_FOCUSED and the cursor-mode switch
// compare against GetActiveWindow(). That can only be the top-level editor,
// never its game child. Keep the exception local to a validated F5 surface.
class StudioInput {
    HWND view_ = nullptr;
    GLFWwindow* window_ = nullptr;
    WNDPROC original_ = nullptr;
    bool relative_ = false, raw_ = false, sampled_ = false;
    bool tracking_ = false, moved_ = false, stop_ = false;
    POINT anchor_{}, last_{}, restore_{};
    bool haveRestore_ = false;
    double rawX_ = 0, rawY_ = 0;
    inline static StudioInput* current_ = nullptr;

    bool focused() const {
        return view_ && GetFocus() == view_ && GetForegroundWindow() == GetAncestor(view_, GA_ROOT) &&
            IsWindowVisible(view_) && !IsIconic(GetAncestor(view_, GA_ROOT));
    }

    void reset() {
        rawX_ = rawY_ = 0;
        sampled_ = moved_ = false;
    }

    bool center() {
        RECT clip{};
        if (!GetClientRect(view_, &clip) || clip.right < 2 || clip.bottom < 2) return false;
        POINT pt{clip.right / 2, clip.bottom / 2};
        if (!ClientToScreen(view_, &pt) || !focused() || !SetCursorPos(pt.x, pt.y)) return false;
        anchor_ = {clip.right / 2, clip.bottom / 2};
        return true;
    }

    void release(bool restore) {
        if (raw_) {
            RAWINPUTDEVICE mouse{1, 2, RIDEV_REMOVE, nullptr};
            RegisterRawInputDevices(&mouse, 1, sizeof(mouse));
            raw_ = false;
        }
        if (relative_ && restore && focused()) {
            if (haveRestore_) {
                RECT box{};
                if (GetClientRect(view_, &box) && PtInRect(&box, restore_)) {
                    POINT point = restore_;
                    if (ClientToScreen(view_, &point)) SetCursorPos(point.x, point.y);
                }
            }
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))); // IDC_ARROW
        }
        relative_ = tracking_ = haveRestore_ = false;
        reset();
    }

    static LRESULT CALLBACK receive(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto& self = *current_;
        auto old = self.original_;
        switch (m) {
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
            self.release(false);
            break;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
            if (GetFocus() != h) {
                SetFocus(h);
                // The click reacquires the viewport. It must not also attack.
                return 0;
            }
            break;
        case WM_KEYDOWN:
            if ((w == VK_F1 || w == VK_F5) && (GetKeyState(VK_SHIFT) & 0x8000) && self.focused()) {
                if (w == VK_F5) self.stop_ = true;
                else {
                    self.release(true);
                    SetFocus(GetAncestor(h, GA_ROOT));
                }
                return 0;
            }
            break;
        case WM_SETCURSOR:
            if (self.relative_ && LOWORD(l) == HTCLIENT && self.focused()) {
                SetCursor(nullptr);
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE:
            if (self.relative_) {
                self.last_ = {static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l))};
                self.moved_ = true;
            }
            break;
        case WM_INPUT:
            if (self.raw_ && GET_RAWINPUT_CODE_WPARAM(w) == RIM_INPUT && self.focused()) {
                RAWINPUT event{};
                UINT n = sizeof(event);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &event, &n,
                        sizeof(RAWINPUTHEADER)) == n && event.header.dwType == RIM_TYPEMOUSE &&
                        !(event.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                    self.rawX_ += event.data.mouse.lLastX;
                    self.rawY_ += event.data.mouse.lLastY;
                    self.sampled_ = true;
                }
            }
            break;
        case WM_NCDESTROY:
            self.detach();
            break;
        }
        return CallWindowProcW(old, h, m, w, l);
    }

public:
    bool attach(GLFWwindow* window, HWND view) {
        if (current_ || !window || !view || GetWindowThreadProcessId(view, nullptr) != GetCurrentThreadId()) return false;
        original_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(view, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&receive)));
        if (!original_) return false;
        current_ = this;
        window_ = window;
        view_ = view;
        return true;
    }
    void detach() {
        if (!view_) return;
        release(false);
        SetWindowLongPtrW(view_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original_));
        current_ = nullptr;
        view_ = nullptr;
        window_ = nullptr;
    }
    ~StudioInput() { detach(); }

    static StudioInput* forWindow(GLFWwindow* window) {
        return current_ && current_->window_ == window ? current_ : nullptr;
    }
    bool hasFocus() const { return focused(); }
    bool stopRequested() const { return stop_; }
    void capture(bool enable, bool preferRaw) {
        if (!enable || !focused()) { release(true); return; }
        if (relative_) return;
        relative_ = true;
        haveRestore_ = GetCursorPos(&restore_) && ScreenToClient(view_, &restore_);
        tracking_ = center();
        SetCursor(nullptr);
        if (preferRaw) {
            // Foreground only, in the standalone playtest process. No input
            // sink, no global hooks and no change to the editor's devices.
            RAWINPUTDEVICE mouse{1, 2, 0, view_};
            raw_ = RegisterRawInputDevices(&mouse, 1, sizeof(mouse)) == TRUE;
        }
    }
    void sample(bool preferRaw, float& x, float& y) {
        capture(true, preferRaw);
        if (!relative_) return;
        if (sampled_) {
            x = float(rawX_); y = float(rawY_);
        } else if (tracking_ && moved_) {
            x = float(last_.x - anchor_.x);
            y = float(last_.y - anchor_.y);
        }
        if (moved_ && (!tracking_ || last_.x != anchor_.x || last_.y != anchor_.y)) {
            // Client coordinates also work for tablets / remote desktops.
            // If recentering is unavailable, integrate actual moves instead.
            if (!center()) anchor_ = last_;
            tracking_ = true;
        }
        reset();
    }
};
#endif

inline bool InputFocused(GLFWwindow* window) {
#ifdef _WIN32
    if (auto* view = StudioInput::forWindow(window)) return view->hasFocus();
#endif
    return window && glfwGetWindowAttrib(window, GLFW_FOCUSED) == GLFW_TRUE;
}
}
