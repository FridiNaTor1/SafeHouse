#include "../shader_studio_weather.h"

#include <limits>

using namespace slyforge::packs::weather;

int main() {
    // Match the exact submitted material, not unrelated particles in the
    // same emitter hierarchy. All IDs have already been converted to USA.
    Frame f{};
    f.record=35;
    f.strength=1.f;
    if (f.identify(39427,22872,1)!=Kind::rain ||
        f.identify(39427,22872,2)!=Kind::dry ||
        f.identify(39427,22871,1)!=Kind::dry) return 1;
    f.skyFade(32233,39.f);
    if (f.flash!=0.f) return 2;
    f.inSky=true;
    f.skyFade(32233,39.f);
    if (f.flash!=1.f) return 3;
    StormComposite post;
    if (post.alpha(32235,60.f)!=60.f) return 19;
    post.submitted(f,false);
    if (post.alpha(32235,60.f)!=60.f) return 20;
    post.submitted(f,true);
    if (post.alpha(32235,60.f)!=0.f || post.alpha(32233,39.f)!=39.f ||
        post.alpha(32236,60.f)!=60.f) return 21;
    Frame partial=f;
    partial.strength=.5f;
    post.submitted(partial,true);
    if (post.alpha(32235,60.f)!=30.f) return 22;
    partial.flash=0.f;
    post.submitted(partial,true);
    if (post.alpha(32235,60.f)!=60.f) return 23;
    partial=f;
    partial.record=15;
    post.submitted(partial,true);
    if (post.alpha(32235,60.f)!=60.f) return 24;
    f.record=15;
    if (f.identify(116025,22872,1)!=Kind::rain ||
        f.identify(39427,22872,1)!=Kind::dry) return 4;
    f.record=21;
    if (f.identify(96619,22872,1)!=Kind::rain ||
        f.identify(96618,22872,1)!=Kind::dry) return 5;

    Lens glass{};
    f.drops=100;
    if (f.precipitation()!=1.f || glass.age(f,1,1.f)!=0.f ||
        glass.age(f,1,1.5f)!=0.f || glass.visibility()!=0.f) return 6;
    f.recon=true;
    if (glass.age(f,1,2.f)!=0.f || glass.age(f,1,2.5f)!=.5f ||
        glass.visibility()!=1.f) return 7;
    // Simulation pause, then a short emitter gap and dry air.
    f.drops=0;
    if (glass.age(f,1,2.5f)!=.5f || glass.age(f,1,2.9f)<=0.f ||
        !(glass.visibility()>0.f && glass.visibility()<1.f)) return 8;
    if (glass.age(f,1,3.2f)!=0.f || glass.visibility()!=0.f) return 9;

    f.record=23;
    f.flakes=48;
    if (f.identify(91464,11856,2)!=Kind::snow || f.precipitation()!=-1.f ||
        glass.age(f,2,3.3f)!=0.f || glass.age(f,2,3.9f)>=0.f) return 10;
    f.recon=false;
    if (glass.age(f,2,4.f)!=0.f || glass.visibility()!=0.f) return 11;
    f.recon=true;
    if (glass.age(f,2,4.1f)!=0.f || glass.age(f,2,4.5f)>=0.f ||
        glass.age(f,3,4.6f)!=0.f || glass.age(f,3,4.2f)!=0.f ||
        glass.age(f,3,6.f)!=0.f) return 12;
    if (glass.age(f,3,std::numeric_limits<float>::quiet_NaN())!=0.f ||
        glass.visibility()!=0.f) return 13;
    if (glass.age(f,3,7.f)!=0.f || glass.age(f,3,7.3f)>=0.f) return 14;
    f.strength=0.f;
    if (glass.age(f,3,7.4f)!=0.f || glass.visibility()!=0.f) return 15;
    f.strength=1.f;
    if (glass.age(f,3,7.5f)!=0.f || glass.age(f,3,7.9f)>=0.f ||
        glass.age(f,3,8.7f)!=0.f) return 16;
    struct Point { float x,y,w; };
    Point off[4]={{2,0,1},{3,0,1},{2,1,1},{3,1,1}};
    if (inViewport(off)) return 17;
    off[0].x=.9f;
    if (!inViewport(off)) return 18;
    return 0;
}
