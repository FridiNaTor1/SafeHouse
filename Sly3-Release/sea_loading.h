#pragma once

#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <vector>
// The game's own headers undefine this Win32 GDI constant.
#pragma push_macro("TRANSPARENT")
#ifndef TRANSPARENT
#define TRANSPARENT 1
#endif
#include "intro_frames.h"
#include "sea_intro_movie.h"

namespace sea_intro {

// The game thread owns the lifetime. All window, artwork and GDI resources
// belong to the worker. Neither thread dispatches the other's messages.
class Loading final {
    using Bytes = std::vector<uint8_t>;
    using Clock = std::chrono::steady_clock;
    static constexpr double duration = 6.8;
    static constexpr const wchar_t* className = L"SlyForge.OpenSeas.Loading.1";

    std::thread worker;
    HANDLE changed = nullptr;
    std::atomic<bool> ready{false}, cancelled{false};

    struct View {
        HINSTANCE module = GetModuleHandleW(nullptr);
        ATOM atom = 0;
        HWND hwnd = nullptr;
        HDC buffer = nullptr;
        HBITMAP image = nullptr;
        HGDIOBJ original = nullptr;
        HFONT label = nullptr;
        int width = 0, height = 0;
        bool skip = false, finalFrame = false;

        ~View()
        {
            if (hwnd) DestroyWindow(hwnd);
            if (atom) UnregisterClassW(className,module);
            if (original) SelectObject(buffer,original);
            if (buffer) DeleteDC(buffer);
            if (image) DeleteObject(image);
            if (label) DeleteObject(label);
        }

        static LRESULT CALLBACK messages(HWND handle, UINT message, WPARAM key, LPARAM value)
        {
            if (message == WM_NCCREATE)
                SetWindowLongPtrW(handle,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(
                    reinterpret_cast<const CREATESTRUCTW*>(value)->lpCreateParams));
            auto* view = reinterpret_cast<View*>(GetWindowLongPtrW(handle,GWLP_USERDATA));
            if (view) switch (message) {
                case WM_ERASEBKGND: return 1;
                case WM_PAINT: {
                    PAINTSTRUCT paint{};
                    HDC dc = BeginPaint(handle,&paint);
                    if (dc && view->buffer)
                        BitBlt(dc,0,0,view->width,view->height,view->buffer,0,0,SRCCOPY);
                    EndPaint(handle,&paint);
                    return 0;
                }
                case WM_KEYDOWN:
                    if (key != VK_ESCAPE && key != VK_SPACE && key != VK_RETURN) break;
                    [[fallthrough]];
                case WM_LBUTTONDOWN:
                case WM_MBUTTONDOWN:
                case WM_RBUTTONDOWN:
                    view->skip = true;
                    return 0;
                case WM_CLOSE:
                    // The title-bar close action dismisses only this optional window.
                    view->skip = true;
                    ShowWindow(handle,SW_HIDE);
                    return 0;
            }
            return DefWindowProcW(handle,message,key,value);
        }

        bool create()
        {
            WNDCLASSW cls{};
            cls.hInstance = module;
            cls.lpfnWndProc = messages;
            cls.hCursor = LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
            cls.lpszClassName = className;
            atom = RegisterClassW(&cls);
            if (!atom) return false;
            RECT work{};
            if (!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)) return false;
            const int w = work.right-work.left, h = work.bottom-work.top;
            const int scale = std::min({64,w/20,h/12});
            if (scale < 20) return false;
            width = 16*scale;
            height = 9*scale;
            RECT bounds{0,0,width,height};
            constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
            if (!AdjustWindowRectEx(&bounds,style,FALSE,0)) return false;
            const int outerW = bounds.right-bounds.left, outerH = bounds.bottom-bounds.top;
            hwnd = CreateWindowExW(0,className,L"Open Seas",style,
                work.left+(w-outerW)/2,work.top+(h-outerH)/2,outerW,outerH,
                nullptr,nullptr,module,this);
            if (!hwnd) return false;
            HDC dc = GetDC(hwnd);
            if (!dc) return false;
            buffer = CreateCompatibleDC(dc);
            image = CreateCompatibleBitmap(dc,width,height);
            ReleaseDC(hwnd,dc);
            if (!buffer || !image) return false;
            original = SelectObject(buffer,image);
            label = CreateFontW(-std::max(9,width/80),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,
                DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
                DEFAULT_PITCH,L"Segoe UI");
            return original != nullptr && original != HGDI_ERROR;
        }

        template<class Art>
        void draw(Art& art, double seconds, bool waiting)
        {
            if (!finalFrame) {
                const int state = SaveDC(buffer);
                art.draw(buffer,width,height,waiting ? duration : seconds);
                if (state) RestoreDC(buffer,state);
                finalFrame = waiting;
            }
            // Keep the caption inside the artwork's lower-right safe area.
            RECT badge{width*80/100,height*91/100,width*96/100,height*97/100};
            const int saved = SaveDC(buffer);
            if (saved) {
                SelectObject(buffer,GetStockObject(DC_BRUSH));
                SelectObject(buffer,GetStockObject(NULL_PEN));
                SetDCBrushColor(buffer,RGB(14,32,45));
                RoundRect(buffer,badge.left,badge.top,badge.right,badge.bottom,9,9);
                if (waiting) {
                    const int step = std::max(6,width/80);
                    for (int i=0;i<3;++i) {
                        SetDCBrushColor(buffer,int(seconds*4)%3 == i ? RGB(255,230,161) : RGB(110,153,161));
                        const int x=(badge.left+badge.right)/2+(i-1)*step, y=(badge.top+badge.bottom)/2;
                        Ellipse(buffer,x-3,y-3,x+4,y+4);
                    }
                } else {
                    if (label) SelectObject(buffer,label);
                    SetBkMode(buffer,TRANSPARENT);
                    SetTextColor(buffer,RGB(244,235,203));
                    // A client click works even if the launcher still has focus.
                    // Measure the shortcut hint so a fallback font cannot clip it.
                    const int cx = std::max(7,width/80), cy = cx + cx/3;
                    const int gap = std::max(4,cx/2);
                    const wchar_t* hint = L"Esc \u00b7 Enter \u00b7 Space";
                    SIZE size{};
                    if (!GetTextExtentPoint32W(buffer,hint,lstrlenW(hint),&size) ||
                        size.cx + cx + gap*3 > badge.right-badge.left) {
                        hint = L"Esc";
                        GetTextExtentPoint32W(buffer,hint,lstrlenW(hint),&size);
                    }
                    const int x=(badge.left+badge.right-size.cx-cx-gap)/2;
                    const int y=(badge.top+badge.bottom-cy)/2;
                    SetDCBrushColor(buffer,RGB(244,235,203));
                    RoundRect(buffer,x,y,x+cx+1,y+cy+1,cx,cx);
                    SetDCBrushColor(buffer,RGB(14,32,45));
                    RoundRect(buffer,x+1,y+1,x+cx,y+cy,cx-2,cx-2);
                    SetDCBrushColor(buffer,RGB(255,201,101));
                    RoundRect(buffer,x+1,y+1,x+cx/2+1,y+cy/2+1,3,3);
                    badge.left=x+cx+gap;
                    DrawTextW(buffer,hint,-1,&badge,
                        DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);
                }
                RestoreDC(buffer,saved);
            }
            InvalidateRect(hwnd,nullptr,FALSE);
            UpdateWindow(hwnd);
        }
    };

    template<class Art>
    void play(Art& art)
    {
        View view;
        if (cancelled || !view.create()) return;
        view.draw(art,0,false);
        if (cancelled) return;
        // A normal, movable window. No topmost flag, focus request, global
        // keyboard polling, input grabs, owner window or GLFW/GL calls.
        if (!SetWindowPos(view.hwnd,HWND_TOP,0,0,0,0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) return;
        const auto start = Clock::now();
        constexpr auto cadence = std::chrono::microseconds(1000000/30);
        auto next = start+cadence;
        bool held = false;
        std::fprintf(stderr,"sea intro: playing %dx%d\n",view.width,view.height);
        while (!cancelled) {
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message == WM_QUIT || cancelled) return;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            const auto now = Clock::now();
            const double seconds = std::chrono::duration<double>(now-start).count();
            const bool waiting = view.skip || seconds >= duration;
            if (waiting && ready) {
                std::fprintf(stderr,"sea intro: %s after %.2f s, world ready\n",
                    view.skip ? "skipped" : "finished",seconds);
                return;
            }
            if (now >= next || waiting != held) {
                if (waiting && !held) std::fputs("sea intro: waiting for world\n",stderr);
                held = waiting;
                if (IsWindowVisible(view.hwnd) && !IsIconic(view.hwnd)) view.draw(art,seconds,waiting);
                if (waiting) next = now + std::chrono::milliseconds(125);
                else do next += cadence; while (next <= now);
            }
            auto delay = std::chrono::ceil<std::chrono::milliseconds>(next-Clock::now()).count();
            if (MsgWaitForMultipleObjectsEx(1,&changed,static_cast<DWORD>(std::max<decltype(delay)>(0,delay)),
                    QS_ALLINPUT,MWMO_INPUTAVAILABLE) == WAIT_FAILED) return;
        }
    }

    void join(bool abandon) noexcept
    {
        if (!worker.joinable()) return;
        if (abandon) cancelled = true;
        else ready = true;
        SetEvent(changed);
        worker.join();
        CloseHandle(changed);
        changed = nullptr;
    }

public:
    Loading() = default;
    Loading(const Loading&) = delete;
    Loading& operator=(const Loading&) = delete;
    ~Loading() { join(true); }

    bool start(const Bytes& chart, const Bytes& ports, const Bytes& mini, const Bytes& video = {}) noexcept
    {
        if (worker.joinable()) return false;
        ready = false;
        cancelled = false;
        changed = CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if (!changed) return false;
        try {
            // Own bounded copies. Package discovery, execution and unload stay
            // entirely on the game thread while the introduction is playing.
            worker = std::thread([this,chart,ports,mini,video] {
                try {
                    if (cancelled) return;
                    if (!video.empty()) {
                        Movie movie;
                        if (movie.init(video)) {
                            std::fputs("sea intro: decoding approved loading.m2v\n",stderr);
                            play(movie);
                            return;
                        }
                        std::fputs("sea intro: invalid movie, trying chart\n",stderr);
                    }
                    FrameArt art;
                    if (!cancelled && !chart.empty() && art.init(chart,ports,mini)) play(art);
                }
                catch (...) { std::fputs("sea intro: artwork unavailable\n",stderr); }
            });
            return true;
        } catch (...) {
            CloseHandle(changed);
            changed = nullptr;
            return false;
        }
    }

    // Only successful starts wait for the remaining frames. Returning early
    // from RunGame cancels immediately and joins via the destructor instead.
    void finish() noexcept { join(false); }
};

} // namespace sea_intro
#pragma pop_macro("TRANSPARENT")
#endif
