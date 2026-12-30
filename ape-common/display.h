#pragma once

#include <string>

namespace agl { struct DisplayOptions; }

namespace ape::display {

struct Size {
    int width;
    int height;
};

// Centering is handled by presentation and input. A zero ratio selects the full framebuffer.
Size FitPicture(Size framebuffer, Size ratio);
float HudAspect(float pictureAspect, int placement);
Size InternalResolution(Size fittedPicture, int height);

inline constexpr int kUncappedFrameRate = 1000;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
inline constexpr int kMaxInternalHeight = 1080;   // (the Switch: up to its docked output)
#else
inline constexpr int kMaxInternalHeight = 2160;
#endif
// Direction is -1 or +1.
int StepFrameRate(int current, int direction);
int StepInternalHeight(int current, int direction);
int StepMsaa(int current, int direction);

struct RenderSettings {
    int internalHeight;
    bool msaaEnabled;
    int msaaSamples;
    bool upscale;
    int upscalePreset;
    int upscaleSharpness;
};

int EffectiveMsaa(bool enabled, int samples);
agl::DisplayOptions ToRenderOptions(const RenderSettings& settings);

// The host measures the active monitor and applies the resulting interval. The pacer uses
// the generation to reset its timing when the swap, cap, window mode or monitor changes.
class SwapPolicy {
public:
    void Configure(bool vsync, int frameRate, int refreshRate, int windowMode, const std::string& monitor);
    int Interval() const { return m_interval; }
    bool Paces() const { return m_paces; }
    unsigned Generation() const { return m_generation; }

private:
    int m_interval = -1;
    int m_refreshRate = -1;
    int m_frameRate = -1;
    int m_windowMode = -1;
    std::string m_monitor;
    bool m_paces = false;
    unsigned m_generation = 0;
};

} // namespace ape::display
