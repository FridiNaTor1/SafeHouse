#include "regionids.h"

#include "disc.h"

#include <iterator>

namespace sly3
{
namespace
{
// The European build, on the European and Korean discs. Its tool run numbered three more objects in p_ext and one each in v_macro and v_ext; the other steps fall between
// ids no world uses (64658..64669, 64704..64729, 157856..157859, 163125..163268, 165002..165007).
constexpr IDRANGE s_aoidEurope[] = {
    {51504, 1}, {51506, 2}, {51508, 3}, {64670, 4}, {64730, 6}, {140114, 7}, {140841, 8}, {157860, 7}, {163269, 8}, {165008, 9},
};
// One option more before each of these; the private bindings above OPTID_LAST follow the last step.
constexpr IDRANGE s_aoptidEurope[] = {{219, 1}, {830, 2}};

static_assert(IdFromUsa(s_aoidEurope, std::size(s_aoidEurope), 51503) == 51503);
static_assert(IdFromUsa(s_aoidEurope, std::size(s_aoidEurope), 94447) == 94453);
static_assert(IdFromUsa(s_aoidEurope, std::size(s_aoidEurope), 150971) == 150979);
static_assert(IdFromUsa(s_aoidEurope, std::size(s_aoidEurope), 150972) == 150980);
static_assert(IdToUsa(s_aoidEurope, std::size(s_aoidEurope), 94453) == 94447);
static_assert(IdToUsa(s_aoidEurope, std::size(s_aoidEurope), 51504) == -1);
static_assert(IdToUsa(s_aoidEurope, std::size(s_aoidEurope), 140848) == -1);
static_assert(IdToUsa(s_aoidEurope, std::size(s_aoidEurope), 157867) == 157860);
static_assert(IdToUsa(s_aoptidEurope, std::size(s_aoptidEurope), 1002) == 1000);

struct REGIONIDS
{
    const IDRANGE* aoid; std::size_t coid;
    const IDRANGE* aoptid; std::size_t coptid;
};
constexpr REGIONIDS s_idsUsa{nullptr, 0, nullptr, 0};
constexpr REGIONIDS s_idsEurope{s_aoidEurope, std::size(s_aoidEurope), s_aoptidEurope, std::size(s_aoptidEurope)};

const REGIONIDS& Ids() { return g_disc.FEuropeanBuild() ? s_idsEurope : s_idsUsa; }
}  // namespace

int OidFromUsa(int oid) { const REGIONIDS& r = Ids(); return IdFromUsa(r.aoid, r.coid, oid); }
int OidToUsa(int oid) { const REGIONIDS& r = Ids(); return IdToUsa(r.aoid, r.coid, oid); }
int OptidFromUsa(int optid) { const REGIONIDS& r = Ids(); return IdFromUsa(r.aoptid, r.coptid, optid); }
int OptidToUsa(int optid) { const REGIONIDS& r = Ids(); return IdToUsa(r.aoptid, r.coptid, optid); }
}  // namespace sly3
