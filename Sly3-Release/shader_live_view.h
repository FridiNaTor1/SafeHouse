#pragma once

// CPU-only pieces of the live game camera. No control, animation or save data.
#include "render.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace slyforge::live::view {

inline bool finitePoint(const glm::vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// A camera owned by an extension or a test-world editor takes precedence.
// Compare all presentation fields the existing overrides are allowed to set.
inline bool followView(const CAMERA& c,const CAMERA& original) {
    return c.fMat && original.fMat && c.ieye3==0 && c.sEyeShift3==0.f &&
        c.fovY>0 && c.fovY<180.f && c.sNear>0 && c.sNear<c.sFar &&
        finitePoint(c.pos) && c.mat==original.mat && c.pos==original.pos &&
        c.yaw==original.yaw && c.pitch==original.pitch &&
        c.fovY==original.fovY && c.sNear==original.sNear && c.sFar==original.sFar;
}

// The original PS2 widescreen mode crops vertically. Pre-compensate its
// tangent ratio for an explicit vertical angle only, never for Authored.
inline void lens(CAMERA& c,int degrees,float tangentScale) {
    if (degrees<=0 || !(tangentScale>0.f) || !std::isfinite(tangentScale)) return;
    const float fov=float(std::clamp(degrees,40,100));
    c.fovY=tangentScale==1.f ? fov :
        glm::degrees(2.f*std::atan(std::tan(glm::radians(fov)*.5f)/tangentScale));
}

// The camera stays inside the actor's footprint even if the animated head
// swings far forward. Test both the eye path and the actual near rectangle
// against the native camera hulls. If blocked, try above the body centre,
// otherwise keep the entire third-person view, including its near plane.
template<class Clear>
bool eye(CAMERA& c,const glm::vec3& centre,const glm::vec3& head,
         float verticalRadians,float aspect,Clear clear) {
    if (!finitePoint(centre) || !finitePoint(head) || !(glm::distance(head,centre)<250.f)
        || !(verticalRadians>0.f && verticalRadians<3.12f) || !(aspect>0 && aspect<16.f)) return false;
    constexpr float nearCm=3.f;
    const glm::vec3 front=c.mat[0]*nearCm;
    const glm::vec3 up=c.mat[2]*(nearCm*std::tan(verticalRadians*.5f));
    const glm::vec3 left=c.mat[1]*(glm::length(up)*aspect);
    if (!finitePoint(front) || !finitePoint(up) || !finitePoint(left)) return false;
    const auto safe=[&](glm::vec3 p) {
        if (!clear(centre,p) || !clear(p,p+front)) return false;
        for (float dx:{-1.f,1.f})
            for (float dy:{-1.f,1.f})
                if (!clear(p,p+front+left*dx+up*dy)) return false;
        return true;
    };
    const glm::vec3 vertical(centre.x,centre.y,head.z);
    const auto offset=head-vertical;
    auto p=vertical+offset*(18.f/std::max(18.f,glm::length(offset)));
    if (!safe(p)) {
        if (p==vertical || !safe(vertical)) return false;
        p=vertical;
    }
    c.pos=p;
    c.sNear=nearCm;
    return true;
}

// Keep the caller's per-glob masks (including already hidden clothing).
// Store indices, not pointers: later draw scopes may grow scene.aglobset.
class Visibility {
    SCENE& scene;
    std::vector<std::pair<size_t,std::vector<uint8_t>>> saved;
public:
    explicit Visibility(SCENE& s) : scene(s) {}
    Visibility(const Visibility&)=delete;
    Visibility& operator=(const Visibility&)=delete;
    void hide(size_t index) {
        auto& e=scene.aglobset[index];
        if (!e.pglobset || e.irtgt>=0) return; // independent monitor portrait
        saved.emplace_back(index,e.afVisible);
        e.afVisible.assign(e.pglobset->aglob.size(),0);
    }
    size_t count() const { return saved.size(); }
    ~Visibility() {
        for (auto it=saved.rbegin();it!=saved.rend();++it)
            scene.aglobset[it->first].afVisible.swap(it->second);
    }
};
}
