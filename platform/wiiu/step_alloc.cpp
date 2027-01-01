// The game step's small allocations: kept in lists of the step thread's own (core 2) when it gives them back, so most of
// its new / delete take no heap lock (3 % of the step). Every block is an ordinary one of the heap, so blocks may come from
// and go to any thread. (nostepalloc.txt turns it off)
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <malloc.h>
#include <new>
#include "wiiu_runtime.h"

namespace
{
constexpr size_t kUnit = 16, kClasses = 17, kKeep = 48;   // (blocks of 16..256 bytes, at most 48 of a size)
struct FREEBLOCK { FREEBLOCK* next; };
FREEBLOCK* s_afree[kClasses];
unsigned s_ac[kClasses];
volatile bool s_fOn = false;
}
namespace CaneWiiU { void StepAllocOn() { s_fOn = true; } }   // (the step thread is known)

void* operator new(std::size_t cb)
{
    if (cb == 0) cb = 1;
    if (cb <= (kClasses - 1) * kUnit)
    {
        const size_t i = (cb + kUnit - 1) / kUnit;
        if (s_fOn && CaneWiiU::OnStepThread())
        {
            if (FREEBLOCK* const p = s_afree[i])
            {
                s_afree[i] = p->next;
                --s_ac[i];
                return p;
            }
            cb = i * kUnit;   // (whole units, so that it comes back to this list)
        }
    }
    for (;;)
    {
        if (void* p = std::malloc(cb)) return p;
        const std::new_handler pfn = std::get_new_handler();
        if (!pfn) throw std::bad_alloc();
        pfn();
    }
}
void operator delete(void* p) noexcept
{
    if (!p) return;
    if (s_fOn && CaneWiiU::OnStepThread())
    {
        const size_t i = malloc_usable_size(p) / kUnit;
        // (malloc gives blocks of 64 bytes and more on a cache line of their own: kept so)
        if (i > 0 && i < kClasses && s_ac[i] < kKeep && (i < 4 || !(uintptr_t(p) & 63)))
        {
            FREEBLOCK* const pf = static_cast<FREEBLOCK*>(p);
            pf->next = s_afree[i];
            s_afree[i] = pf;
            ++s_ac[i];
            return;
        }
    }
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
