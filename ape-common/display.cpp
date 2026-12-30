#include "display.h"

#include "agl/agl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ape::display {
namespace {

constexpr std::array kFrameRates{30, 60, 90, 120, 144, 240, kUncappedFrameRate};
#if defined(__SWITCH__) && !defined(__SWITCH2__)
constexpr std::array kInternalHeights{0, 360, 480, 720, 1080};
#else
constexpr std::array kInternalHeights{0, 360, 480, 720, 1080, 1440, 2160};
#endif
static_assert(kInternalHeights.back() == kMaxInternalHeight);
constexpr std::array kMsaaChoices{0, 2, 4, 8};

template <std::size_t N>
int StepChoice(const std::array<int, N>& choices, int current, int direction) {
    auto selected = std::find(choices.begin(), choices.end(), current);
    const int index = selected == choices.end() ? 0 : int(selected - choices.begin());
    return choices[(index + direction + int(N)) % int(N)];
}

} // namespace

Size FitPicture(Size framebuffer, Size ratio) {
    const int width = std::max(1, framebuffer.width);
    const int height = std::max(1, framebuffer.height);
    if (ratio.width <= 0 || ratio.height <= 0) return {width, height};
    const double aspect = double(ratio.width) / ratio.height;
    const double fittedHeight = std::round(width / aspect);
    if (fittedHeight <= height) return {width, std::max(1, int(fittedHeight))};
    return {std::max(1, int(std::lround(height * aspect))), height};
}

float HudAspect(float pictureAspect, int placement) {
    switch (placement) {
    case 0: return std::min(pictureAspect, 4.0f / 3.0f);
    case 1: return std::min(pictureAspect, 16.0f / 9.0f);
    case 2: return std::min(pictureAspect, 16.0f / 10.0f);
    default: return pictureAspect;
    }
}

Size InternalResolution(Size picture, int height) {
    if (height <= 0) return picture;
    const float width = float(height) * float(picture.width) / float(picture.height) + 0.5f;
    return {int(std::min(double(width), double(std::numeric_limits<int>::max()))), height};
}

int StepFrameRate(int current, int direction) {
    auto selected = std::lower_bound(kFrameRates.begin(), kFrameRates.end(), current);
    const int last = int(kFrameRates.size()) - 1;
    const int index = std::min(int(selected - kFrameRates.begin()), last);
    return kFrameRates[std::clamp(index + direction, 0, last)];
}

int StepInternalHeight(int current, int direction) { return StepChoice(kInternalHeights, current, direction); }
int StepMsaa(int current, int direction) { return StepChoice(kMsaaChoices, current, direction); }

int EffectiveMsaa(bool enabled, int samples) { return enabled && samples > 1 ? samples : 0; }

agl::DisplayOptions ToRenderOptions(const RenderSettings& settings) {
    return {
        .internalHeight = std::min(settings.internalHeight, kMaxInternalHeight),   // (a larger one set before the choices stopped there)
        .upscale = settings.upscale,
        .upscalePreset = settings.upscalePreset,
        .upscaleSharpness = settings.upscaleSharpness,
        .msaa = EffectiveMsaa(settings.msaaEnabled, settings.msaaSamples),
    };
}

void SwapPolicy::Configure(bool vsync, int frameRate, int refreshRate, int windowMode, const std::string& monitor) {
    const int rate = vsync ? refreshRate : 0;
    const bool truncated = rate < 100 && rate % 10 == 9; // Windows can report 59.94 Hz as 59.
    const bool halfRate = rate > 0 && std::int64_t(frameRate) * 2 == rate;
    const int interval = vsync ? (halfRate ? 2 : 1) : 0;
    m_paces = halfRate || (rate > 0 && frameRate >= rate && !truncated);

    if (interval == m_interval && rate == m_refreshRate && frameRate == m_frameRate &&
        windowMode == m_windowMode && monitor == m_monitor) return;

    m_interval = interval;
    m_refreshRate = rate;
    m_frameRate = frameRate;
    m_windowMode = windowMode;
    m_monitor = monitor;
    ++m_generation;
}

} // namespace ape::display
