// PS4 VideoOut bring-up. No game data, saves, input or network required.
// The host build only links this probe. Both checks below need real hardware.
#include "gl_vulkan.h"
#include "ps4_vk_wsi.h"
#include "ps4/usb_discs.h"
#include <cstdio>

int main()
{
    const std::atomic<bool> stop{false};
    const auto discs = cane::ps4::scanUsb(stop);
    std::printf("USB: %zu recognized disc images\n", discs.size());
    for (const auto& disc : discs)
        std::printf("%s (%s)\n", disc.identity.label.c_str(), disc.identity.bootFile.c_str());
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
    CaneVk::Shutdown();
    return result;
}
