#pragma once

// Sly 3's text and dialog line ids by disc (a dialog line has its subtitle's id: one numbering). The European and
// Korean builds left out a few of the USA build's strings, so their ids are the USA ids moved by a few. The ranges in
// textids.inc are generated and checked from the discs' own world files: tools/sly3-lang/text-ids.py.
//
// The port's constants, the languages folder and its users speak USA ids; region.h IdText / IdTextUsa translate.

#include <cstddef>
#include <iterator>

namespace sly3ids
{
struct TEXTIDRANGE { int idUsa, did; };   // from this USA id to the next range's: the other build's id = USA id + did
struct MOVIEIDRANGE { int idUsa, cid, did; };

#include "textids.inc"
#include "lineids.inc"

// the European id of a USA id (-1: that build has no such string)
constexpr int IdEuropeOfUsa(int idUsa)
{
    if (idUsa < 0 || idUsa >= c_idUsaMax) return -1;
    for (int id : c_aidUsaOnly)
        if (id == idUsa) return -1;
    int did = 0;
    for (const TEXTIDRANGE& r : c_aidrEurope)
        if (idUsa >= r.idUsa) did = r.did;
    return idUsa + did;
}

// the USA id of a European id (-1: none)
constexpr int IdUsaOfEurope(int id)
{
    if (id < 0 || id >= c_idEuropeMax) return -1;
    for (int i = int(std::size(c_aidrEurope)) - 1; i >= 0; --i)
        if (const int idUsa = id - c_aidrEurope[i].did; idUsa >= c_aidrEurope[i].idUsa && IdEuropeOfUsa(idUsa) == id) return idUsa;
    return -1;
}

// the movies' file ids ("Movie 343"): the same movie on the USA disc (-1: none)
template <std::size_t c> constexpr int IdMovieUsaOf(const MOVIEIDRANGE (&a)[c], int id)
{
    for (const MOVIEIDRANGE& r : a)
        if (id - r.did >= r.idUsa && id - r.did < r.idUsa + r.cid) return id - r.did;
    return -1;
}
// (USA line ids) an English line of which the European disc has another recording than the USA disc
constexpr bool FLineRecordedAgain(int idUsa)
{
    for (int id : c_aidLineRecordedAgain)
        if (id == idUsa) return true;
    return false;
}

constexpr int IdMovieUsaOfEurope(int id) { return IdMovieUsaOf(c_amovierEurope, id); }

// Every number of either build has its partner or is listed as one without: checked as this compiles.
constexpr bool FTextIdsOneToOne()
{
    for (int id : c_aidUsaOnly)
        if (IdEuropeOfUsa(id) != -1) return false;
    for (int id : c_aidEuropeUnused)
        if (IdUsaOfEurope(id) != -1) return false;
    int cUsa = 0;
    int cEurope = 0;
    for (int id = 0; id < c_idUsaMax; ++id)
        if (const int idEurope = IdEuropeOfUsa(id); idEurope >= 0)
        {
            if (idEurope >= c_idEuropeMax || IdUsaOfEurope(idEurope) != id) return false;
            ++cUsa;
        }
    for (int id = 0; id < c_idEuropeMax; ++id)
        if (const int idUsa = IdUsaOfEurope(id); idUsa >= 0)
        {
            if (IdEuropeOfUsa(idUsa) != id) return false;
            ++cEurope;
        }
    return cUsa == cEurope && cUsa == c_idUsaMax - int(std::size(c_aidUsaOnly)) && cEurope == c_idEuropeMax - int(std::size(c_aidEuropeUnused));
}
}  // namespace sly3ids
