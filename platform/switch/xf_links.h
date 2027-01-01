#pragma once

#ifdef __SWITCH__
#include <atomic>
#endif

struct XF;

// The Switch transform scheduler caches the XF evaluation order. Object creation,
// reparenting and world changes are tracked by the game. A channel can also
// change an XF reference without reparenting.
namespace CaneXf
{
#ifdef __SWITCH__
inline std::atomic<bool> linksChanged{true};
inline void Invalidate() { linksChanged.store(true, std::memory_order_relaxed); }
#else
inline void Invalidate() {}
#endif

template <class SLOT>   // (XF*, on the Wii U lo.h's XFREF)
inline void SetRef(SLOT& slot, XF* value)
{
    if (slot != value) Invalidate();
    slot = value;
}
}
