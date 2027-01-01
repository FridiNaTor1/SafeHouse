#pragma once

#ifndef __WIIU__
#include <atomic>
#endif

struct XF;

// Switch and cutscene fast-forward cache the XF evaluation order. Object creation,
// reparenting and world changes are tracked by the game. A channel can also
// change an XF reference without reparenting.
namespace CaneXf
{
#ifndef __WIIU__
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
