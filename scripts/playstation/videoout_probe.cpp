// PS4 display and USB diagnostic. Never modifies disc images or saves.
// The host build only links this probe. Both checks below need real hardware.
#include "gl_vulkan.h"
#include "ps4_vk_wsi.h"
#include "ps4/usb_discs.h"
#include <cstdio>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <chrono>
#include "usb_panel.h"
#include "probe_font.h"

static int browser()
{
    probe::Panel view;
    if (!stbtt_InitFont(&view.font, probe_font, 0)) return 5;
#define LOAD(type, name) auto name = reinterpret_cast<type>(CaneVk::ProcAddress("gl" #name)); if (!name) return 6
    LOAD(PFNGLGENTEXTURESPROC, GenTextures);
    LOAD(PFNGLBINDTEXTUREPROC, BindTexture);
    LOAD(PFNGLTEXIMAGE2DPROC, TexImage2D);
    LOAD(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers);
    LOAD(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer);
    LOAD(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D);
    LOAD(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus);
    LOAD(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer);
    LOAD(PFNGLGETINTEGERVPROC, GetIntegerv);
#undef LOAD
    GLuint texture = 0, buffer = 0;
    GLint viewport[4]{};
    GetIntegerv(GL_VIEWPORT, viewport);
    if (viewport[2] <= 1 || viewport[3] <= 1) return 7;
    GenTextures(1, &texture);
    GenFramebuffers(1, &buffer);
    const bool ownUser = sceUserServiceInitialize(nullptr) == 0;
    scePadInit();
    int user = -1, pad = -1, status = 0;
    uint32_t previous = 0;
    bool connected = false, dirty = true, rescan = true;
    size_t index = 0;
    std::vector<cane::ps4::UsbDisc> discs;
    using Clock = std::chrono::steady_clock;
    auto lastInput = Clock::now(), retry = lastInput;
    while (Clock::now() - lastInput < std::chrono::seconds(90)) {
        if (pad < 0 && Clock::now() >= retry) {
            if (sceUserServiceGetInitialUser(&user) == 0)
                pad = scePadOpen(user, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
            retry = Clock::now() + std::chrono::seconds(1);
        }
        OrbisPadData data{};
        const bool ok = pad >= 0 && scePadReadState(pad, &data) == 0 && data.connected;
        if (ok != connected) { dirty = true; connected = ok; }
        const uint32_t buttons = ok ? data.buttons : 0;
        const auto pressed = buttons & ~previous;
        previous = buttons;
        if (pressed & ORBIS_PAD_BUTTON_CIRCLE) break;
        if (pressed) { lastInput = Clock::now(); dirty = true; }
        if (pressed & ORBIS_PAD_BUTTON_TRIANGLE) rescan = true;
        if ((pressed & ORBIS_PAD_BUTTON_DOWN) && index + 1 < discs.size()) ++index;
        if ((pressed & ORBIS_PAD_BUTTON_UP) && index) --index;
        if (dirty) {
            view.draw(discs, index, connected, rescan);
            BindTexture(GL_TEXTURE_2D, texture);
            TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, view.width, view.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, view.pixels.data());
            BindFramebuffer(GL_READ_FRAMEBUFFER, buffer);
            FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
            if (CheckFramebufferStatus(GL_READ_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { status = 8; break; }
            dirty = false;
        }
        BindFramebuffer(GL_READ_FRAMEBUFFER, buffer);
        BlitFramebuffer(0, view.height, view.width, 0, 0, 0, viewport[2], viewport[3], GL_COLOR_BUFFER_BIT, GL_LINEAR);
        BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        CaneVk::Present();
        if (rescan) {
            const std::atomic<bool> stop{false};
            discs = cane::ps4::scanUsb(stop);
            index = 0;
            dirty = true;
            rescan = false;
            lastInput = Clock::now();
        }
    }
    if (pad >= 0) scePadClose(pad);
    if (ownUser) sceUserServiceTerminate();
    return status;
}

int main()
{
    CaneVk::Options options;
    options.singleThread = true;
    std::string error;
    if (!CaneVk::Initialize(nullptr, options, &error))
    {
        std::fprintf(stderr, "VideoOut initialization failed: %s\n", error.c_str());
        return 1;
    }
    const auto color = reinterpret_cast<PFNGLCLEARCOLORPROC>(CaneVk::ProcAddress("glClearColor"));
    const auto clear = reinterpret_cast<PFNGLCLEARPROC>(CaneVk::ProcAddress("glClear"));
    int result = 2;
    if (color && clear)
    {
        const auto start = ps4kit_flip_count();
        bool correct = true;
        for (int i = 0; i < 180; ++i)
        {
            // Check both dark and lit frames to catch stale or missing output.
            const bool lit = i >= 2;
            if (lit) color(0.08f, 0.52f, 0.72f, 1.0f);
            else color(0, 0, 0, 1);
            clear(GL_COLOR_BUFFER_BIT);
            if (i == 1 || i == 3)
                correct &= CaneVk::SampleWindowPicture() == int(lit);
            CaneVk::Present();
        }
        const auto flips = ps4kit_flip_count() - start;
        std::printf("VideoOut submitted %llu flips, readback %s\n", flips, correct ? "ok" : "failed");
        result = !correct ? 3 : flips < 2 ? 4 : 0;
    }
    if (!result) result = browser();
    CaneVk::Shutdown();
    return result;
}
