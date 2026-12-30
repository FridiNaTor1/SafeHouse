#pragma once

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string_view>

#if __has_include("sly3_mesh_contract.h")
#include "sly3_mesh_contract.h"
#endif

#if defined(_WIN32) && __has_include(<dxgi1_4.h>)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// The game's forced Windows compatibility header removes this COM macro.
#pragma push_macro("interface")
#ifndef interface
#define interface struct
#endif
#include <dxgi1_4.h>
#pragma pop_macro("interface")
#include <memory>
#include <type_traits>
#endif

namespace sly3::quality {

struct Availability {
    bool meshEnabled = false;
    unsigned maxMesh = 0;
    unsigned minCinematicMiB = 0; // Extra geometry only. Zero means the pack has no estimate.
    bool budgetKnown = false;
    unsigned freeMiB = 0;

    constexpr bool cinematic() const noexcept {
        return meshEnabled && maxMesh >= 4 && (!budgetKnown || freeMiB >= minCinematicMiB);
    }
};

namespace detail {
constexpr Availability withBudget(Availability a, std::uint64_t budget, std::uint64_t usage) noexcept {
    if (!budget) return a;
    const auto mib = budget > usage ? (budget - usage) / (1024u * 1024u) : 0;
    constexpr auto limit = (std::numeric_limits<unsigned>::max)();
    a.freeMiB = mib > limit ? limit : static_cast<unsigned>(mib);
    a.budgetKnown = true;
    return a;
}

// One snapshot of the calling process. Only the runtime can budget individual
// objects against the active renderer as the scene changes.
inline Availability checkBudget(Availability a) noexcept {
#if defined(_WIN32) && __has_include(<dxgi1_4.h>) && defined(LOAD_LIBRARY_SEARCH_SYSTEM32)
    using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;
    const Module dll(LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), &FreeLibrary);
    if (!dll) return a;
    using Create = HRESULT(WINAPI*)(REFIID, void**);
    const auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(dll.get(), "CreateDXGIFactory1")));
    IDXGIFactory1* raw = nullptr;
    if (!create || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&raw))) || !raw) return a;
    struct Release { void operator()(IUnknown* p) const noexcept { p->Release(); } };
    const std::unique_ptr<IDXGIFactory1, Release> factory(raw);
    std::unique_ptr<IDXGIAdapter3, Release> gpu;
    for (UINT index = 0;; ++index) {
        IDXGIAdapter1* next = nullptr;
        const HRESULT hr = factory->EnumAdapters1(index, &next);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr) || !next) return a;
        const std::unique_ptr<IDXGIAdapter1, Release> adapter(next);
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) return a;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        // With several GPUs the launcher's adapter may differ from the game's.
        if (gpu || (desc.Flags & DXGI_ADAPTER_FLAG_REMOTE) || !desc.DedicatedVideoMemory) return a;
        IDXGIAdapter3* measured = nullptr;
        if (FAILED(adapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&measured))) || !measured)
            return a;
        gpu.reset(measured);
    }
    // On UMA the local segment is system memory. Require evidence of separate
    // pools and compare the pack's estimate only against the local headroom.
    DXGI_QUERY_VIDEO_MEMORY_INFO other{}, local{};
    if (gpu && SUCCEEDED(gpu->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &other)) &&
        other.Budget && SUCCEEDED(gpu->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
        return withBudget(a, local.Budget, local.CurrentUsage);
#endif
    return a;
}

#if __has_include("sly3_mesh_contract.h")
// Defer lookup of the v1 query and fields if an incompatible header is installed.
template<class Root>
inline Availability readMesh(const Root& root, std::string_view region) {
    using namespace ::sly3::mesh;
    if constexpr (ContractVersion == 1) {
        const auto caps = Query(root, region);
        if (caps.enabled) return {true, caps.maxQuality, caps.minCinematicMiB};
    }
    return {};
}
#endif
} // namespace detail

inline Availability Probe(const std::filesystem::path& modsRoot, std::string_view region) noexcept {
    if (modsRoot.empty() || (region != "pal" && region != "usa")) return {};
#if __has_include("sly3_mesh_contract.h")
    try {
        const auto a = detail::readMesh(modsRoot, region);
        return a.cinematic() && a.minCinematicMiB ? detail::checkBudget(a) : a;
    } catch (...) {
        return {};
    }
#else
    return {};
#endif
}

} // namespace sly3::quality
