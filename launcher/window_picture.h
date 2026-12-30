#pragma once
// The launcher's picture in its window when the graphics driver's own way does not work. Some drivers start OpenGL without
// an error and then never draw into the window: it stays white (seen on an AMD Radeon 780M beside an NVIDIA card: the
// window's picture reads black right after it was cleared to blue, and showing it takes no time). The first frames check
// that the clear colour arrives; if it does not, the launcher draws into a texture and Windows copies that into the
// window (a child window over the whole area, as OpenGL owns the other one). Windows only.
// SAFEHOUSE_WINDOW_PICTURE=copy: always so; =blank: a driver that draws nothing (tests).
#include <cstdlib>
#include <cstring>
#include <vector>
#include "startup_log.h"

namespace cane {
class WindowPicture {
public:
    // Before the frame is drawn: where it goes.
    void bind([[maybe_unused]] int width, [[maybe_unused]] int height) {
#ifdef _WIN32
        if (m_copy && width > 0 && height > 0) target(width, height);
#endif
    }
    // After glClear with this colour, before anything else is drawn.
    void cleared([[maybe_unused]] GLFWwindow* window, [[maybe_unused]] int width, [[maybe_unused]] int height, [[maybe_unused]] float r,
                 [[maybe_unused]] float g, [[maybe_unused]] float b) {
#ifdef _WIN32
        if (m_checks >= 3 || width < 16 || height < 16 || !glfwGetWindowAttrib(window, GLFW_VISIBLE)) return;
        const char* test = std::getenv("SAFEHOUSE_WINDOW_PICTURE");
        if (test && !std::strcmp(test, "blank") && !m_copy) {
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        const bool arrived = holds(width, height, r, g, b);
        ++m_checks;
        m_missing += !arrived;
        if (m_checks < 3 && !(test && !std::strcmp(test, "copy"))) return;
        m_checks = 3;
        if (m_missing < 3 && !(test && !std::strcmp(test, "copy"))) return;
        startup::note("the driver draws nothing into the window (framebuffer status 0x%x)", glCheckFramebufferStatus(GL_FRAMEBUFFER));
        target(width, height);
        glClearColor(r, g, b, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        m_copy = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && holds(width, height, r, g, b) && cover(window);
        if (!m_copy) glBindFramebuffer(GL_FRAMEBUFFER, 0);
        startup::note(m_copy ? "it draws into a texture: Windows copies the picture into the window from now on"
                             : "it does not draw into a texture either: the window stays empty");
#endif
    }
    // Instead of glfwSwapBuffers.
    void show(GLFWwindow* window) {
#ifdef _WIN32
        if (m_copy) {
            startup::present(window, [&] { copy(window); });
            return;
        }
#endif
        startup::present(window, [&] { glfwSwapBuffers(window); });
    }
    // Before the window and its OpenGL go.
    void release() {
#ifdef _WIN32
        if (m_cover) DestroyWindow(m_cover);
        if (m_fbo) glDeleteFramebuffers(1, &m_fbo), glDeleteTextures(1, &m_color);
        m_cover = nullptr, m_fbo = m_color = 0, m_copy = false;
#endif
    }

private:
#ifdef _WIN32
    bool m_copy = false;
    int m_checks = 0, m_missing = 0, m_width = 0, m_height = 0;
    GLuint m_fbo = 0, m_color = 0;
    HWND m_cover = nullptr;
    std::vector<unsigned char> m_pixels;

    static bool holds(int width, int height, float r, float g, float b) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        const float want[3] = {r, g, b};
        for (int i = 1; i < 4; ++i) {
            unsigned char p[4]{};
            glReadPixels(width * i / 4, height * i / 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
            for (int c = 0; c < 3; ++c)
                if (std::abs(int(p[c]) - int(want[c] * 255 + 0.5f)) > 3) return false;
        }
        return true;
    }
    void target(int width, int height) {
        if (!m_fbo) {
            glGenFramebuffers(1, &m_fbo);
            glGenTextures(1, &m_color);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
        if (width == m_width && height == m_height) return;
        m_width = width, m_height = height;
        GLint before = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &before);
        glBindTexture(GL_TEXTURE_2D, m_color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_color, 0);
        glBindTexture(GL_TEXTURE_2D, GLuint(before));
    }
    // The last picture, bottom row first as OpenGL and Windows' bitmaps both have it.
    void draw(HDC dc) const {
        RECT area{};
        if (m_pixels.empty() || !GetClientRect(m_cover, &area)) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = m_width, info.bmiHeader.biHeight = m_height;
        info.bmiHeader.biPlanes = 1, info.bmiHeader.biBitCount = 32, info.bmiHeader.biCompression = BI_RGB;
        StretchDIBits(dc, 0, 0, area.right, area.bottom, 0, 0, m_width, m_height, m_pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
    }
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        const auto* self = reinterpret_cast<const WindowPicture*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        switch (message) {
        case WM_NCHITTEST: return HTTRANSPARENT;   // (the mouse belongs to the launcher's window)
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            if (self) self->draw(dc);
            EndPaint(window, &paint);
            return 0;
        }
        }
        return DefWindowProcW(window, message, w, l);
    }
    bool cover(GLFWwindow* window) {
        WNDCLASSW type{};
        type.lpfnWndProc = procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"SafeHousePicture";
        RegisterClassW(&type);
        HWND parent = glfwGetWin32Window(window);
        RECT area{};
        if (!parent || !GetClientRect(parent, &area)) return false;
        m_cover = CreateWindowExW(WS_EX_NOPARENTNOTIFY, type.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, area.right, area.bottom, parent, nullptr,
                                  type.hInstance, nullptr);
        if (m_cover) SetWindowLongPtrW(m_cover, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        return m_cover != nullptr;
    }
    void copy(GLFWwindow* window) {
        RECT area{}, now{};
        if (m_width > 0 && m_height > 0 && GetClientRect(glfwGetWin32Window(window), &area) && area.right > 0 && area.bottom > 0) {
            if (GetClientRect(m_cover, &now) && (now.right != area.right || now.bottom != area.bottom))
                SetWindowPos(m_cover, HWND_TOP, 0, 0, area.right, area.bottom, SWP_NOACTIVATE);
            m_pixels.resize(size_t(m_width) * size_t(m_height) * 4);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, m_width, m_height, GL_BGRA, GL_UNSIGNED_BYTE, m_pixels.data());
            if (HDC dc = GetDC(m_cover)) {
                draw(dc);
                ReleaseDC(m_cover, dc);
            }
        }
        // The screen's pace, which glfwSwapInterval gives otherwise.
        using Flush = HRESULT(WINAPI*)();
        static const auto flush = [] {
            HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
            return dwm ? reinterpret_cast<Flush>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmFlush"))) : nullptr;
        }();
        const auto before = std::chrono::steady_clock::now();
        if (flush) flush();
        if (std::chrono::steady_clock::now() - before < std::chrono::milliseconds(3)) Sleep(12);
    }
#endif
};
}  // namespace cane
