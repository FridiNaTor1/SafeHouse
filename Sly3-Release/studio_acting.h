#pragma once
#include "studio_speech.h"
#include <array>
#include <cstdlib>
#include <cstring>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// Render-only attitude, independent of the phoneme trajectory. No mutation
// of the game's animation state, skeleton, audio clock or mesh.
namespace studio_acting {
struct Drive {
    float brow{}, mouth{}, emphasis{};
    bool visible() const { return brow!=0.f || mouth!=0.f; }
};
enum class Mode { Auto, Neutral, Angry, Happy };
inline Mode mode() {
    const char* m=std::getenv("SLY3_CARMELITA_MOOD");
    if (m && std::strcmp(m,"neutral")==0) return Mode::Neutral;
    if (m && std::strcmp(m,"angry")==0) return Mode::Angry;
    if (m && std::strcmp(m,"happy")==0) return Mode::Happy;
    return Mode::Auto;
}
inline Drive target(const studio_speech::Sample& s, Mode m) {
    if (!s.active || m==Mode::Neutral) return {};
    // Authored face gestures are a change of emphasis. Their IDs describe
    // poses, not the sentiment of a line. Unmarked lines retain their native performance.
    const float mood=m==Mode::Angry ? -1.f : m==Mode::Happy ? 1.f :
                     s.direction;
    const float beat=std::clamp(.65f*s.emphasis+.35f*s.accent,0.f,1.f);
    return {mood*(.77f+.23f*beat),mood*(.82f+.18f*beat),s.emphasis};
}
inline void update(Drive& d,const studio_speech::Sample& s,float dt,Mode m) {
    const Drive goal=target(s,m);
    if(dt==0.f) return;
    if(dt<0.f || dt>.20f) { d=goal; return; }
    // Faster attack upstairs. Carry the attitude across consonant closures
    // and relax on a cut or at the end of speech. Leave the visemes unfiltered.
    auto ease=[dt](float x,float y,float rate) {
        float v=y+(x-y)*std::exp(-dt*rate);
        return (y==0.f && std::abs(v)<.00025f) ? 0.f : v;
    };
    d.brow=ease(d.brow,goal.brow,s.active?19.f:14.f);
    d.mouth=ease(d.mouth,goal.mouth,s.active?13.f:16.f);
    d.emphasis=ease(d.emphasis,goal.emphasis,14.f);
}

// F (forward), L (across), Z (up), expressed in the actor's current head
// frame. These paired joints follow skinning. Each scale is about a local
// pivot. Changing lip span never enlarges the entire face or pushes it out.
enum Joint { GatherL, GatherR, ArchL, ArchR, OrbitL, OrbitR, MalarL, MalarR,
             PullL, PullR, LipL, LipR, Count };
using Palette=std::array<glm::mat4,Count>;
inline Palette solve(const Drive& d) {
    Palette out;
    const glm::mat4 I(1.f);
    out.fill(I);
    if(!d.visible()) return out;
    const float anger=std::max(0.f,-d.brow), joy=std::max(0.f,d.brow);
    const float smile=std::max(0.f,d.mouth), press=std::max(0.f,-d.mouth);
    for(int k=0;k<2;k++) {
        const float side=k ? 1.f:-1.f;
        const float lead=1.f+side*(.06f-.13f*d.emphasis);
        auto pose=[&](Joint j,float centre,float z,float x,float lift,
                      float width,float height,float tilt) {
            glm::vec3 pivot(0,side*centre,z);
            auto m=glm::translate(I,pivot+glm::vec3(0,side*x,lift));
            m=glm::rotate(m,side*tilt,glm::vec3(1,0,0));
            m=glm::scale(m,glm::vec3(1,width,height));
            out[j+k]=glm::translate(m,-pivot);
        };
        // AU4 versus AU1+2. The inner and outer arcs rotate independently.
        pose(GatherL,5.6f,82.6f,-.58f*anger+.15f*joy,
             lead*(-1.95f*anger+1.50f*joy),1.f-.05f*anger,1.f,.138f*anger-.09f*joy);
        pose(ArchL,10.f,83.f,-.12f*anger+.22f*joy,
             lead*(.34f*anger+.96f*joy),1.f+.045f*joy,1.f,.08f*anger-.08f*joy);
        // AU7 lid tension vs AU6 cheek lift. Scale the orbital pad locally
        // while preserving the original gaze and the native blink track.
        pose(OrbitL, k ? 7.58f:6.46f,k ? 78.66f:78.43f,0.f,-.12f*anger+.38f*joy,
             1.f-.024f*anger,1.f-.18f*anger-.14f*joy,.125f*anger-.048f*joy);
        pose(MalarL,8.f,72.f,.13f*anger+.25f*joy,.25f*anger+1.43f*joy,
             1.f+.037f*joy,1.f-.038f*joy,0.f);
        // AU12 lip corner pull, or tightened lips. Use exactly the same
        // transform at the midline on both sides to avoid a central notch.
        pose(PullL,5.45f,65.4f,1.08f*smile+.22f*press,
             lead*(2.18f*smile-.85f*press),1.f+.063f*smile,1.f-.06f*press,
             .082f*smile-.046f*press);
        pose(LipL,0.f,65.3f,0.f,.06f*smile+.02f*press,
             1.f+.105f*smile+.015f*press,1.f-.07f*press,0.f);
    }
    return out;
}
} // namespace studio_acting
