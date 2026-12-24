#pragma once
#include <glm/glm.hpp>

// Compatibility artwork for definitions that predate guest-provided icons.
namespace sly3::legacy {
template<class Polygon> void paintIcon(Polygon polygon)
{
    // Two tilted fuel tanks and a blue harness, cut into flat facets like the retail gadget artwork.
    constexpr glm::vec4 outline(18, 19, 53, 128), shadow(77, 74, 133, 128), steel(147, 147, 201, 128);
    constexpr glm::vec4 highlight(214, 218, 241, 128), blue(20, 72, 196, 128), lightBlue(57, 134, 255, 128);
    constexpr glm::vec4 orange(255, 120, 0, 128), gold(255, 215, 0, 128);
    polygon(orange, {{-27, 12}, {-12, 14}, {-10, 25}, {-26, 34}, {-21, 22}, {-30, 26}});
    polygon(orange, {{12, 14}, {27, 12}, {30, 26}, {21, 22}, {26, 34}, {10, 25}});
    polygon(gold, {{-25, 16}, {-14, 18}, {-21, 29}, {-21, 22}});
    polygon(gold, {{14, 18}, {25, 16}, {21, 22}, {21, 29}});
    polygon(outline, {{-33, -22}, {-20, -32}, {-9, -23}, {-6, 12}, {-16, 21}, {-29, 15}});
    polygon(outline, {{20, -32}, {33, -22}, {29, 15}, {16, 21}, {6, 12}, {9, -23}});
    polygon(steel, {{-29, -21}, {-20, -27}, {-13, -21}, {-10, 11}, {-16, 16}, {-25, 12}});
    polygon(steel, {{20, -27}, {29, -21}, {25, 12}, {16, 16}, {10, 11}, {13, -21}});
    polygon(shadow, {{-29, -21}, {-22, -19}, {-19, 6}, {-25, 12}});
    polygon(shadow, {{29, -21}, {25, 12}, {19, 6}, {22, -19}});
    polygon(highlight, {{-22, -24}, {-17, -23}, {-14, 0}, {-18, -4}});
    polygon(highlight, {{17, -23}, {22, -24}, {18, -4}, {14, 0}});
    polygon(outline, {{0, -26}, {16, -16}, {17, 7}, {10, 22}, {-10, 22}, {-17, 7}, {-16, -16}});
    polygon(blue, {{0, -21}, {12, -13}, {13, 6}, {8, 17}, {-8, 17}, {-13, 6}, {-12, -13}});
    polygon(lightBlue, {{0, -18}, {10, -12}, {5, 0}, {-5, 0}, {-10, -12}});
    polygon(highlight, {{-4, -11}, {4, -11}, {0, -4}});
}
}
