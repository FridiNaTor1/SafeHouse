// Standalone camera regression. No user profile, game assets or GPU needed.
#include "shader_live_view.h"
#include <cstdio>
#include <limits>
#include <stdexcept>
using namespace slyforge::live::view;
#define VERIFY(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (0)

namespace {
void lenses() {
    CAMERA c;
    c.fMat=true;
    c.fovY=32.75f;
    const CAMERA original=c;
    VERIFY(followView(c,original));
    lens(c,0,.7f);
    VERIFY(followView(c,original));
    lens(c,34,1);
    VERIFY(c.fovY==40);
    lens(c,145,1);
    VERIFY(c.fovY==100);
    VERIFY(!followView(c,original)); // another camera has claimed the lens
    constexpr float scale=(512.f/394.24f)/(16.f/9.f);
    for (int angle:{40,72,100}) {
        lens(c,angle,scale);
        const float actual=glm::degrees(2.f*std::atan(std::tan(glm::radians(c.fovY)*.5f)*scale));
        VERIFY(std::abs(actual-float(angle))<.001f);
    }
    c=original;
    c.pos.y+=5;
    VERIFY(!followView(c,original));
    c=original;
    c.mat[0].x=-1;
    VERIFY(!followView(c,original));
    c=original;
    c.fMat=false;
    VERIFY(!followView(c,original));
    c=original;
    c.sEyeShift3=1;
    VERIFY(!followView(c,c));
    c=original;
    c.fovY=-100; // orthographic editor view
    VERIFY(!followView(c,c));
}

void poses() {
    CAMERA original;
    original.fMat=true;
    original.pos={100,350,230};
    original.sNear=100;
    original.fovY=80;
    const glm::vec3 centre(4,8,75),head(12,9,142);
    const auto fov=glm::radians(original.fovY);
    CAMERA c=original;
    int checks=0;
    VERIFY(eye(c,centre,head,fov,1.8f,[&](auto,auto){++checks;return true;}));
    VERIFY(checks==6 && c.pos==head && c.sNear==3);
    VERIFY(c.fovY==original.fovY && c.mat==original.mat && c.sFar==original.sFar);
    // Only the top edge of the near rectangle enters the low beam.
    c=original;
    VERIFY(eye(c,centre,head,fov,1.8f,[](auto,auto end){return end.x<12 || end.z<=143;}));
    VERIFY(c.pos==glm::vec3(centre.x,centre.y,head.z));
    c=original;
    VERIFY(!eye(c,centre,head,fov,1.8f,[](auto,auto end){return end.z<120;}));
    VERIFY(followView(c,original));
    auto free=[](auto,auto){return true;};
    VERIFY(!eye(c,centre,glm::vec3(std::numeric_limits<float>::infinity()),fov,1.8f,free));
    VERIFY(!eye(c,centre,head+glm::vec3(0,0,500),fov,1.8f,free));
    VERIFY(!eye(c,centre,head,fov,0.f,free));
    VERIFY(followView(c,original));
    VERIFY(eye(c,centre,head+glm::vec3(82,0,0),fov,1.8f,free));
    VERIFY(glm::distance(glm::vec2(c.pos),glm::vec2(centre))<=18.001f);
}

void masks() {
    SCENE scene;
    auto mesh=std::make_shared<GLOBSET>();
    mesh->aglob.resize(3);
    scene.aglobset.resize(3);
    const std::vector<uint8_t> visible{1,0,1};
    for (auto& entry:scene.aglobset) {
        entry.pglobset=mesh;
        entry.afVisible=visible;
    }
    scene.aglobset[1].irtgt=1;
    {
        Visibility mask(scene);
        mask.hide(0);
        mask.hide(1);
        scene.aglobset.reserve(40);
        VERIFY(mask.count()==1 && scene.aglobset[0].afVisible==std::vector<uint8_t>(3,0));
        VERIFY(scene.aglobset[1].afVisible==visible && scene.aglobset[2].afVisible==visible);
    }
    VERIFY(scene.aglobset[0].afVisible==visible);
    VERIFY(scene.aglobset[0].pglobset==mesh && scene.aglobset[1].irtgt==1);
}
}

int main() {
    try { lenses(); poses(); masks(); }
    catch (const std::exception& e) { std::fprintf(stderr,"camera: %s\n",e.what()); return 1; }
    std::puts("camera: lens, original view, head placement, clearance and visibility passed");
    return 0;
}
