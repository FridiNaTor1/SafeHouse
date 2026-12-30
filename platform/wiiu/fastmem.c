// memcpy, memmove and memset for the Wii U. Defined here, they replace newlib's at link time (as fastmath.c's sqrtf).
// newlib's copy a word at a time, and every destination line is first read from memory only to be overwritten; memory
// is what a console frame waits for most (memcpy was a sixth of the game thread's time in a level). These go through
// the FPU's 64-bit registers (lfd / stfd move the bits unchanged; both want 4-byte alignment only), and whole 32-byte
// destination lines are claimed with dcbz instead of read.
//
// dcbz faults on uncached memory, so it is used in MEM2's application range only (not MEM1, the locked cache or
// registers). Each line's 32 source bytes are loaded before its dcbz: an exact overlap (GCC copies a struct onto itself
// with memcpy) and a copy downwards (memmove) stay right.
#include <stddef.h>
#include <stdint.h>

#pragma GCC optimize("no-tree-loop-distribute-patterns")   // (these loops must not become calls to themselves)

typedef double __attribute__((may_alias, aligned(4))) F64;
typedef uint32_t __attribute__((may_alias, aligned(1))) U32;

#ifdef FASTMEM_HOST_TEST
#define FN(name) test_##name
static int CanZero(const void* p) { (void)p; return 1; }
static void ZeroLine(uint8_t* p) { for (int i = 0; i < 32; ++i) ((volatile uint8_t*)p)[i] = 0; }
static void Touch(const uint8_t* p) { (void)p; }
#else
#define FN(name) name
static inline int CanZero(const void* p) { return (uintptr_t)p - 0x10000000u < 0x40000000u; }
static inline void ZeroLine(uint8_t* p) { __asm__ volatile("dcbz 0,%0" : : "r"(p) : "memory"); }
static inline void Touch(const uint8_t* p) { __asm__ volatile("dcbt 0,%0" : : "r"(p)); }
#endif

// Upwards; right too when the areas overlap with d <= s.
__attribute__((always_inline)) static inline void CopyUp(uint8_t* d, const uint8_t* s, size_t cb)
{
    if (cb >= 16 && (((uintptr_t)d | (uintptr_t)s) & 3) == 0)
    {
        if (cb >= 96)
        {
            while ((uintptr_t)d & 31)
            {
                *(U32*)d = *(const U32*)s;
                d += 4, s += 4, cb -= 4;
            }
            const int fZero = CanZero(d);
            for (size_t c = cb >> 5; c; --c)
            {
                if (c > 4) Touch(s + 128);
                const double a = ((const F64*)s)[0], b = ((const F64*)s)[1], e = ((const F64*)s)[2], f = ((const F64*)s)[3];
                if (fZero) ZeroLine(d);
                ((F64*)d)[0] = a, ((F64*)d)[1] = b, ((F64*)d)[2] = e, ((F64*)d)[3] = f;
                d += 32, s += 32;
            }
            cb &= 31;
        }
        for (; cb >= 16; cb -= 16, d += 16, s += 16)
        {
            const double a = ((const F64*)s)[0], b = ((const F64*)s)[1];
            ((F64*)d)[0] = a, ((F64*)d)[1] = b;
        }
    }
    else if (cb >= 16 && ((uintptr_t)d & 3))
        for (; (uintptr_t)d & 3; --cb) *d++ = *s++;
    // (an unaligned word load is done by the CPU itself)
    for (; cb >= 4; cb -= 4, d += 4, s += 4) *(U32*)d = *(const U32*)s;
    for (; cb; --cb) *d++ = *s++;
}

void* FN(memcpy)(void* restrict dst, const void* restrict src, size_t cb)
{
    CopyUp((uint8_t*)dst, (const uint8_t*)src, cb);
    return dst;
}

void* FN(memmove)(void* dst, const void* src, size_t cb)
{
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    if ((uintptr_t)d - (uintptr_t)s >= cb)   // (d below s, or past its end)
    {
        CopyUp(d, s, cb);
        return dst;
    }
    d += cb, s += cb;
    if ((((uintptr_t)d | (uintptr_t)s) & 3) == 0)
    {
        for (; cb >= 16; cb -= 16)
        {
            d -= 16, s -= 16;
            const double a = ((const F64*)s)[0], b = ((const F64*)s)[1];
            ((F64*)d)[1] = b, ((F64*)d)[0] = a;
        }
        for (; cb >= 4; cb -= 4)
        {
            d -= 4, s -= 4;
            *(U32*)d = *(const U32*)s;
        }
    }
    for (; cb; --cb) *--d = *--s;
    return dst;
}

void* FN(memset)(void* dst, int value, size_t cb)
{
    uint8_t* d = (uint8_t*)dst;
    const uint32_t v = (uint32_t)(uint8_t)value * 0x01010101u;
    if (cb >= 16)
    {
        for (; (uintptr_t)d & 3; --cb) *d++ = (uint8_t)value;
        if (cb >= 96)
        {
            for (; (uintptr_t)d & 31; cb -= 4, d += 4) *(U32*)d = v;
            const int fZero = CanZero(d);
            for (size_t c = cb >> 5; c; --c, d += 32)
            {
                if (fZero) ZeroLine(d);
                if (fZero && !v) continue;
                U32* w = (U32*)d;
                w[0] = v, w[1] = v, w[2] = v, w[3] = v, w[4] = v, w[5] = v, w[6] = v, w[7] = v;
            }
            cb &= 31;
        }
        for (; cb >= 4; cb -= 4, d += 4) *(U32*)d = v;
    }
    for (; cb; --cb) *d++ = (uint8_t)value;
    return dst;
}
