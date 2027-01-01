#pragma once
// The game's data is little-endian (the PS2's, and every PC the ports ran on). On a big-endian host (the Wii U's
// PowerPC) each multi-byte value read from it is swapped; elsewhere these are no-ops the compiler removes.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define CANE_BIG_ENDIAN 1
#else
#define CANE_BIG_ENDIAN 0
#endif

namespace cane::endian
{
inline constexpr bool kBig = CANE_BIG_ENDIAN != 0;

inline uint16_t Swap16(uint16_t v) { return uint16_t((v >> 8) | (v << 8)); }
inline uint32_t Swap32(uint32_t v) { return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24); }
inline uint64_t Swap64(uint64_t v) { return (uint64_t(Swap32(uint32_t(v))) << 32) | Swap32(uint32_t(v >> 32)); }

// A little-endian value of an arithmetic type (or an enum), as read from the data, in the host's order.
template <typename T>
inline T FromLe(T v)
{
    static_assert(std::is_trivially_copyable_v<T>);
    if constexpr (!kBig || sizeof(T) == 1)
        return v;
    else if constexpr (sizeof(T) == 2)
    {
        uint16_t u;
        std::memcpy(&u, &v, 2);
        u = Swap16(u);
        std::memcpy(&v, &u, 2);
        return v;
    }
    else if constexpr (sizeof(T) == 4)
    {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        u = Swap32(u);
        std::memcpy(&v, &u, 4);
        return v;
    }
    else
    {
        static_assert(sizeof(T) == 8);
        uint64_t u;
        std::memcpy(&u, &v, 8);
        u = Swap64(u);
        std::memcpy(&v, &u, 8);
        return v;
    }
}

// count 16 / 32-bit words at pv, read as little-endian, put in the host's order (in place).
inline void FixLe16(void* pv, std::size_t count)
{
    if constexpr (kBig)
    {
        auto* p = static_cast<uint8_t*>(pv);
        for (std::size_t i = 0; i < count; ++i, p += 2) { const uint8_t t = p[0]; p[0] = p[1]; p[1] = t; }
    }
    else { (void)pv; (void)count; }
}
inline void FixLe32(void* pv, std::size_t count)
{
    if constexpr (kBig)
    {
        auto* p = static_cast<uint8_t*>(pv);
        for (std::size_t i = 0; i < count; ++i, p += 4)
        {
            uint32_t u;
            std::memcpy(&u, p, 4);
            u = Swap32(u);
            std::memcpy(p, &u, 4);
        }
    }
    else { (void)pv; (void)count; }
}
// cb little-endian bytes from the data into *pdst, a value or an array of arithmetic values, put in the host's
// order: memcpy(pdst, pv, cb) where the data's byte order does not matter. cb is a multiple of sizeof(T).
template <typename T>
inline void LoadLe(T* pdst, const void* pv, std::size_t cb)
{
    static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "LoadLe: swap a structure field by field");
    std::memcpy(pdst, pv, cb);
    if constexpr (sizeof(T) == 2) FixLe16(pdst, cb / 2);
    else if constexpr (sizeof(T) == 4) FixLe32(pdst, cb / 4);
    else if constexpr (sizeof(T) == 8)
    {
        if constexpr (kBig)
            for (std::size_t i = 0; i < cb / 8; ++i) pdst[i] = FromLe(pdst[i]);
    }
}
}  // namespace cane::endian
