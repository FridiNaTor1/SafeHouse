#pragma once

// The ids in a disc's world data that move between the retail editions. The port's code names objects and options by the
// USA disc's ids, on every disc:
//  - an id the code looks up, compares or raises: OidFromUsa(id) (objects, alarms, shaders: one numbering, one table)
//  - an option or private binding id a script names: OptidToUsa(id), done once where scripts reach their options (bif.cpp
//    RefOptionOp, spliceglue.cpp), so everything behind it, and native code calling pfnRefOption, uses USA ids
// Text and dialog line ids are region.h's. Frame symbols, tasks, jobs and world points below 51504 are equal everywhere.
//
// Each edition's tables are ranges: from the USA id `first` on, add `delta`. tools/sly3-pal/region_ids.py derives them from
// two installations and checks them against every object, script and reference in all 39 worlds. An edition with the
// same numbering as another one shares its tables; a new numbering is one more row in regionids.cpp.

#include <cstddef>

namespace sly3
{
struct IDRANGE { int first, delta; };

constexpr int IdFromUsa(const IDRANGE* a, std::size_t c, int id)
{
    if (id < 0) return id;   // (-1: none)
    std::size_t i = c;
    while (i > 0 && a[i - 1].first > id) --i;
    return i ? id + a[i - 1].delta : id;
}
// -1: this edition added the id, the USA disc has none
constexpr int IdToUsa(const IDRANGE* a, std::size_t c, int id)
{
    if (id < 0) return id;
    for (std::size_t i = c; i > 0; --i)
        if (const int idUsa = id - a[i - 1].delta; idUsa >= a[i - 1].first) return i == c || idUsa < a[i].first ? idUsa : -1;
    return c && id >= a[0].first ? -1 : id;
}

int OidFromUsa(int oid);
int OidToUsa(int oid);
int OptidFromUsa(int optid);
int OptidToUsa(int optid);
}  // namespace sly3
