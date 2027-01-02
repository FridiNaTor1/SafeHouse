#pragma once
#include "studio_speech.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <array>

// Additive bind-space joints for the Khaki face. Both mesh palettes use the
// same local transforms before their original head, jaw and lip skinning.
// Order matches glob.vert. Never renumber or append to the actor's game bones.
namespace studio_face {
enum Joint {
    Jaw, Chin, Upper, UpperL, UpperR, Lower, LowerL, LowerR, CornerL, CornerR,
    CheekL, CheekR, LidL, LidR, LowerLidL, LowerLidR, KnitL, KnitR, ArchL, ArchR, Count
};
using Palette=std::array<glm::mat4,Count>;
inline Palette solve(const studio_speech::Sample& s,float focus) {
    const auto& p=s.pose;
    const auto unit=[](float x){ return std::clamp(x,0.f,1.f); };
    const float open=unit(p.lower/.58f), round=unit(-p.spread/.26f)*unit(p.forward/.15f);
    const float stretch=unit(p.spread/.11f), seal=unit(-p.lower/.045f);
    const float beat=s.accent, lead=s.lead, follow=s.follow;
    const glm::vec3 across(-.18076f,.98353f,0.f), up(0,0,1);
    const glm::mat4 rest(1.f);
    auto move=[&](float x,float z){return glm::translate(rest,x*across+z*up);};
    Palette b;
    // Small hinge rotation above the game's primary jaw excursion. The lower
    // lip can brush the upper lip independently during a consonant closure.
    const glm::vec3 pivot(10.f,-4.75f,68.f);
    b[Jaw]=glm::translate(glm::rotate(glm::translate(rest,pivot),.006f*open,across),-pivot);
    b[Chin]=b[Jaw]*move(0,-.045f*open+.035f*seal);
    b[Lower]=b[Jaw]*move(0,.045f*seal+.035f*round);
    b[Upper]=move(0,.024f*open-.020f*seal);
    for(int k=0;k<2;k++) {
        const float side=k ? 1.f : -1.f;
        const float lift=k ? p.right : p.left;
        const float arch=k ? .70f*beat+.30f*lead : .32f*beat+.68f*follow;
        const float squeeze=k ? .58f*beat+.42f*follow : .65f*beat+.35f*lead;
        const float smile=.18f*stretch+.11f*arch-.085f*round;
        b[UpperL+k]=move(side*(.10f*stretch-.09f*round),.048f*open+.058f*stretch-.014f*seal);
        b[LowerL+k]=b[Jaw]*move(side*(.10f*stretch-.13f*round),.052f*seal+.06f*round+.03f*stretch);
        b[CornerL+k]=move(side*(.22f*stretch-.16f*round+.06f*arch),
                         lift+smile+.25f*(lift-(k?p.left:p.right)));
        b[CheekL+k]=move(side*(.065f*focus+.055f*stretch),.22f*focus+.12f*squeeze+.07f*open+.37f*smile);
        // Unequal lid loops meet at a very narrow crease. Limit shear
        // independently where the outer brow crosses the upper eyelid.
        const float lidGain=k ? 1.20f : .60f;
        const float archGain=k ? .91f : .95f;
        b[LidL+k]=move(0,lidGain*(-.32f*focus-.10f*squeeze+.18f*arch));
        b[LowerLidL+k]=move(0,.125f*focus+.12f*squeeze+.27f*smile);
        const float knit=(k ? .48f : 1.f)*(.68f*focus+.08f*squeeze);
        b[KnitL+k]=move(-side*.29f*knit,-knit);
        b[ArchL+k]=move(archGain*side*.07f*arch,archGain*((k ? .64f : .32f)*arch-.13f*focus));
    }
    return b;
}
} // namespace studio_face
