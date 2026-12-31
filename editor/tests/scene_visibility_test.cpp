#include "../game/editor_scene_visibility.h"

#include <cstdio>
#include <limits>
#include <set>

// Build as a standalone C++17 console test. Object/Model deliberately mirror
// the LO::paloParent and LO::ploNs pointer types in the desktop editor.
namespace
{
struct Model;
struct Object
{
    int oid, oidInstance;
    Model* paloParent = nullptr;
    Object* ploNs = nullptr;
};
struct Model : Object {};
struct Entry
{
    bool pglobset = true, fTransform = true;
    int irtgt = -1;
    float gAlpha = 1.f;
};
using namespace edimpl::sceneview;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed at %d: %s\n", __LINE__, #test); return 1; } } while (false)

int Venice(int regionOffset)
{
    // Canal planter placements, including the two nested in an intersection.
    const int plant = 149284 + regionOffset, leaf = 149285 + regionOffset;
    Model tile{{149735 + regionOffset, 149735 + regionOffset}};
    Model first{{plant, 149615 + regionOffset}}, second{{plant, 149315 + regionOffset}};
    Model innerA{{plant, 149313 + regionOffset, &tile}}, innerB{{plant, 149315 + regionOffset, &tile}};
    Object a{leaf, -1, &first}, b{leaf, -1, &second}, c{leaf, -1, &innerA}, d{leaf, -1, &innerB};
    const std::set<std::uint64_t> ids{PlacementKey(&a), PlacementKey(&b), PlacementKey(&c), PlacementKey(&d)};
    CHECK(ids.size() == 4);
    CHECK(PlacementKey<Object>(&first) == ((std::uint64_t(plant) << 32) | std::uint32_t(first.oidInstance)));
    Model reloaded{{plant, first.oidInstance}};
    Object after{leaf, -1, &reloaded};
    CHECK(PlacementKey(&after) == PlacementKey(&a));

    // Some group members have no transform parent and only a namespace owner.
    Object left{leaf, -1, nullptr, &first}, right{leaf, -1, nullptr, &second};
    CHECK(PlacementKey(&left) != PlacementKey(&right));
    std::set<std::uint64_t> hidden{PlacementKey(&a)}, isolated;
    const auto visible = [&](const Object* p) {
        return !HiddenInView(p, !isolated.empty(),
            [&](const Object* q) { return hidden.count(PlacementKey(q)) != 0; },
            [&](const Object* q) { return isolated.count(PlacementKey(q)) != 0; });
    };
    CHECK(!visible(&a) && visible(&b) && visible(&first) && visible(&c));
    hidden.clear();
    isolated.insert(PlacementKey(&c));
    CHECK(visible(&c) && !visible(&innerA) && !visible(&tile) && !visible(&d));
    hidden.insert(PlacementKey<Object>(&tile));
    CHECK(!visible(&c));
    hidden.clear();
    isolated = {PlacementKey<Object>(&first)};
    CHECK(visible(&first) && visible(&a) && visible(&left) && !visible(&right));
    isolated.clear();
    CHECK(visible(&c) && visible(&d));
    return 0;
}
} // namespace

int main()
{
    CHECK(Venice(0) == 0);
    CHECK(Venice(8) == 0);
    CHECK(WorldModel(Entry{}));
    CHECK(!WorldModel((Entry{true, false})));
    CHECK(!WorldModel((Entry{false, true})));
    CHECK(!WorldModel((Entry{true, true, 0})));
    CHECK(!WorldModel((Entry{true, true, -1, 0.f})));
    CHECK(!WorldModel((Entry{true, true, -1, std::numeric_limits<float>::quiet_NaN()})));
    std::puts("Scene visibility regression tests passed.");
}
