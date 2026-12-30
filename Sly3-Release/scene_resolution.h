#pragma once

// Flat scene only. Keep the requested settings separate from this frame's
// render targets. The picture is already fitted inside the output rectangle.
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sly3::resolution {

struct Size { int w = 0, h = 0; };
struct Target { Size size; int samples = 0; };
struct Limits {
    Size maximum;
    unsigned sampleMask = 0; // 2 | 4 | 8 | 16, not necessarily contiguous
    std::uint64_t bytes = 0; // zero means no software budget
};

inline constexpr bool same(Size a, Size b) { return a.w == b.w && a.h == b.h; }
inline constexpr bool valid(Size a) { return a.w > 0 && a.h > 0; }
inline constexpr bool fits(Size a, Size b) { return a.w <= b.w && a.h <= b.h; }
inline constexpr std::uint64_t pixels(Size a) {
    return valid(a) ? std::uint64_t(a.w) * std::uint64_t(a.h) : 0;
}
inline int dimension(double n) {
    // Sanitize oversized command line heights before narrowing to int. The
    // renderer imposes its actual per-axis limits on both dimensions together.
    return int(std::clamp(std::floor(n + .5), 1.0, 2147483647.0));
}
inline Size multiply(Size a, double scale) {
    return {dimension(a.w * scale), dimension(a.h * scale)};
}
inline Size choose(Size picture, int percent, bool allowScale, bool upscale, Size fsr,
                   int height, bool ceiling) {
    // FSR owns its input, even if a stored percentage also exists. Preserve
    // the previous fallback to the fixed-height setting on unsupported hosts.
    if (upscale && valid(fsr)) return fsr;
    if (height > 0) {
        const int h = ceiling ? std::min(height, picture.h) : height;
        return {dimension(double(h) * picture.w / std::max(1, picture.h)), h};
    }
    if (!upscale && allowScale && percent >= 50 && percent <= 200)
        return {dimension(double(picture.w) * percent / 100.0),
                dimension(double(picture.h) * percent / 100.0)};
    return picture;
}

inline constexpr unsigned sampleRange(int maximum) {
    return (maximum >= 2 ? 2u : 0u) | (maximum >= 4 ? 4u : 0u) |
           (maximum >= 8 ? 8u : 0u) | (maximum >= 16 ? 16u : 0u);
}
inline constexpr int supported(int requested, unsigned mask) {
    for (int n = 16; n >= 2; n /= 2)
        if (n <= requested && (mask & unsigned(n))) return n;
    return 0;
}

// An unsupported stored preference still has well-defined neighbours.
// The pause arrows stop at the ends. Confirm (direction == 0) wraps.
inline constexpr int nextSample(int stored, int direction, unsigned mask) {
    const int current = stored > 1 ? stored : 0;
    if (direction < 0) return supported(current - 1, mask);
    for (int n = 2; n <= 16; n *= 2)
        if (n > current && (mask & unsigned(n))) return n;
    return direction == 0 ? 0 : current;
}

// Approximate uncompressed storage for RGBA8 + D32F/S8, including the
// single-sample resolve. Driver alignment, post effects and delayed frees
// need additional headroom. Allocation success is checked independently.
inline constexpr std::uint64_t bytesPerPixel(int samples) {
    return 12u * (1u + unsigned(samples > 1 ? samples : 0));
}
inline constexpr std::uint64_t mib = 1024ull * 1024ull;
inline constexpr std::uint64_t budget(bool mobile, bool known, unsigned freeMiB,
                                      std::uint64_t deviceHeap) {
    // This is a per-target policy, never a claimed measurement of free VRAM.
    // Unknown budgets still allow a 1080p 2x scene on desktop with 4x MSAA.
    std::uint64_t cap = (mobile ? 192 : known ? 1536 : 512) * mib;
    if (known) cap = std::min(cap, std::uint64_t(freeMiB) * mib / 2);
    if (deviceHeap) cap = std::min(cap, deviceHeap / 4);
    return std::max(std::uint64_t(1), cap);
}
inline Size fit(Size wanted, Size maximum, std::uint64_t maxPixels) {
    const double ratio = std::min({1.0, double(maximum.w) / wanted.w,
                                    double(maximum.h) / wanted.h,
                                    std::sqrt(double(maxPixels) / double(pixels(wanted)))});
    Size result = multiply(wanted, ratio);
    if (pixels(result) > maxPixels) {
        // Rounding both axes up can exceed a tight budget. Keep the same ratio.
        result = {std::max(1, int(std::floor(wanted.w * ratio))),
                  std::max(1, int(std::floor(wanted.h * ratio)))};
        if (pixels(result) > maxPixels) {
            if (result.w > result.h) result.w = int(maxPixels / result.h);
            else result.h = int(maxPixels / result.w);
        }
    }
    return result;
}
inline Target plan(Size wanted, int request, Limits limits, std::uint64_t reserve = 0) {
    if (!valid(wanted) || !valid(limits.maximum)) return {};
    std::uint64_t bytes = limits.bytes ? limits.bytes : ~std::uint64_t(0);
    if (reserve >= bytes || bytes - reserve < bytesPerPixel(0)) return {};
    bytes -= reserve;
    auto size = fit(wanted, limits.maximum, bytes / bytesPerPixel(0));
    int samples = supported(request, limits.sampleMask);
    // Retain requested spatial resolution before spending on multisampling.
    while (samples && pixels(size) > bytes / bytesPerPixel(samples))
        samples = supported(samples - 1, limits.sampleMask);
    return {size, samples};
}
inline Target retry(Target failed, Size picture, unsigned mask) {
    if (failed.samples) return {failed.size, supported(failed.samples - 1, mask)};
    // On allocation failure, retry the same aspect at native, 75%, then 50%.
    for (int p : {100, 75, 50}) {
        const Size next = multiply(picture, p * .01);
        if (fits(next, failed.size) && !same(next, failed.size)) return {next, 0};
    }
    return {};
}

} // namespace sly3::resolution
