#pragma once
#include "style.h"
#include "menu.h"

// Optional behavior.2 vehicle card. Request DefineGarage with AddToMenu
// during Register only when supportsGarage(frame) is true. This requires
// ui.menu. Reply once to GarageProfile at dt=0, before the first MenuLayout.
// Category and name are plain UTF-8. A category groups cards in the chooser.
// The vehicle's physics and available actions are independent of this label.
namespace slyforge::behavior {
inline constexpr auto GarageProfile = static_cast<Phase>(20);
inline constexpr unsigned SupportsGarage = 1024, DefineGarage = 1024;
inline bool supportsGarage(const VehicleFrame& in) {
    return in.header.kind == Vehicle && in.header.phase == Register && (in.health & SupportsGarage);
}

struct GarageResult {
    Header header;
    char category[32], name[48];
    unsigned accent; // 0xRRGGBBAA, nonzero alpha
    unsigned count;
    IconLayer layers[20];

    // Paint 1..20 layers back to front. Supply 3..7 corners per triangle
    // fan, clockwise on screen, relative to the icon centre. X grows right
    // (-36..36) and Y grows down (-34..34).
    template<class... Points>
    bool polygon(unsigned rgba, Points... points) {
        static_assert(sizeof...(points) >= 3 && sizeof...(points) <= 7);
        if (count >= 20 || !(rgba & 255)) return false;
        IconLayer layer{rgba, sizeof...(points), {points...}};
        for (unsigned i = 0; i < layer.count; ++i) {
            const auto p = layer.corners[i];
            if (p.x < -36 || p.x > 36 || p.y < -34 || p.y > 34) return false;
        }
        layers[count++] = layer;
        return true;
    }
};
static_assert(sizeof(GarageResult) == 496);

namespace garage {
// Icon choice is independent of the category, GLB and control policy.
enum class Shape { Car, Ship, Bike, Plane, Helicopter, Rocket };

namespace detail {
template<class... XY>
inline void layer(GarageResult& card, unsigned color, XY... xy) {
    constexpr unsigned n = sizeof...(xy);
    static_assert(n >= 6 && n <= 14 && n % 2 == 0);
    const int coordinates[]{xy...};
    if (card.count >= 20) return;
    auto& layer = card.layers[card.count++];
    layer.rgba = color;
    layer.count = n / 2;
    for (unsigned i = 0; i < layer.count; ++i)
        layer.corners[i] = {static_cast<signed char>(coordinates[i*2]),
                            static_cast<signed char>(coordinates[i*2+1])};
}
} // namespace detail

// Both colours use 0xRRGGBBAA. Replace this call with your own GarageResult
// and polygon() calls for a different silhouette.
inline GarageResult icon(Header header, Shape shape, const char* category, const char* name,
                         unsigned accent = 0xf3bd59ff, unsigned paint = 0x228fa5ff) {
    GarageResult card{};
    card.header = header;
    if (!MenuResult::text(card.category, category) || !MenuResult::text(card.name, name)
        || !(accent & 255) || !(paint & 255)) return card;
    card.accent = accent;
    switch (shape) {
#define SLY_GARAGE_SHAPE(type) case Shape::type:
#define SLY_GARAGE_LAYER(...) detail::layer(card, __VA_ARGS__);
#define SLY_GARAGE_END break;
#include "detail/garage_icons.h"
#undef SLY_GARAGE_END
#undef SLY_GARAGE_LAYER
#undef SLY_GARAGE_SHAPE
    }
    return card;
}

inline GarageResult car(Header header, const char* category, const char* name,
                        unsigned accent = 0xf3bd59ff, unsigned paint = 0x228fa5ff) {
    return icon(header, Shape::Car, category, name, accent, paint);
}
} // namespace garage
} // namespace slyforge::behavior
