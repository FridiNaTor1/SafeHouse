#pragma once
// Render-only secondary motion. All positions are in world space, in game centimetres.
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include "studio_acting.h"
#include <cmath>

namespace studio_braid {
using Vec = glm::vec3;
using Chain = std::array<Vec,5>;
struct Capsule { Vec a,b; float radius; };
struct Pose {
    Chain guide;
    std::array<Capsule,17> body;
    Vec back;
    float scale;
};
struct State {
    Chain x{}, v{};
    int faceGroup=-1, bodyGroup=-1;
    float focus=0, focusTime=-1, lastSpeech=-1;
    studio_speech::Sample speech{};
    studio_acting::Drive expression{};
    Pose last{};
    float t = -1;
    unsigned contacts = 0;
    float tailTime = -1, tailScale=0;
    std::array<glm::quat,4> tailPrevious{};
    Vec tailRoot{};
    std::array<glm::quat,4> tailRotation{};
};
inline float square(Vec x) { return glm::dot(x,x); }
inline Vec direction(Vec d,Vec fallback) {
    float q = square(d);
    return q > 1e-8f ? d / std::sqrt(q) : fallback;
}
inline Vec limited(Vec v,float limit) {
    const float d2 = square(v);
    return d2 > limit*limit ? v * (limit/std::sqrt(d2)) : v;
}
inline Vec separation(Vec x,const Capsule& c) {
    Vec ab = c.b - c.a;
    return x - (c.a + ab * std::clamp(glm::dot(x-c.a,ab)/std::max(1e-7f,square(ab)),0.f,1.f));
}
inline Pose between(const Pose& a,const Pose& b,float w) {
    Pose p=b;
    for(int i=0;i<5;i++) p.guide[i]=glm::mix(a.guide[i],b.guide[i],w);
    for(size_t i=0;i<p.body.size();i++){
        p.body[i].a=glm::mix(a.body[i].a,b.body[i].a,w);
        p.body[i].b=glm::mix(a.body[i].b,b.body[i].b,w);
    }
    p.back=direction(glm::mix(a.back,b.back,w),b.back);
    return p;
}
// Project interior samples as well as end points. Only the free portion clears the scalp.
inline void project(State& s,const Pose& p) {
    auto& x=s.x;
    const float radii[5]={14.f,10.f,8.5f,8.f,13.f};
    for(int j=1;j<=4;j++) {
        Vec rest=p.guide[j]-p.guide[j-1];
        float length=glm::length(rest);
        Vec d=direction(x[j]-x[j-1],p.back);
        Vec guide=direction(rest,p.back);
        // Keep the rooted lock behind the skull and avoid a folded joint at the clasp.
        Vec axis=j==1 ? guide : direction(x[j-1]-x[j-2],guide);
        const float cone=j==1 ? .88f : .45f;
        float dp=glm::dot(d,axis);
        if(dp<cone) {
            Vec side=d-axis*dp;
            d=direction(axis*cone+direction(side,Vec(0))*std::sqrt(1-cone*cone),axis);
        }
        x[j]=x[j-1]+length*d;
        for(int k=1;k<=8;k++) {
            float u=.125f*k;
            if(j==1 && k<4) continue;
            float radius=glm::mix(radii[j-1],radii[j],u)*p.scale;
            for(size_t b=0;b<p.body.size();b++) {
                if(p.body[b].radius<=0.f || (j==1 && b==0 && k<8)) continue;
                Vec delta=separation(glm::mix(x[j-1],x[j],u),p.body[b]);
                float minDist=radius+p.body[b].radius+.38f*p.scale;
                float r2=square(delta);
                if(r2>=minDist*minDist) continue;
                Vec n=direction(delta,p.back);
                // A fast turn can leave a node on the wrong side of the chest.
                if(b>=1 && b<=5 && glm::dot(n,p.back)<-.1f) n=p.back;
                Vec push=n*(minDist-std::sqrt(r2)+.01f*p.scale);
                float wa=j==1 ? 0.f : 1-u;
                push/=wa*wa+u*u;
                x[j-1]+=wa*push;
                x[j]+=u*push;
                ++s.contacts;
            }
        }
    }
}
inline void advance(State& s,const Pose& pose,float now) {
    const float elapsed=now-s.t;
    const float scale=pose.scale;
    bool reset=s.t<0 || elapsed<0 || elapsed>.15f ||
        square(pose.guide[0]-s.last.guide[0])>square(Vec(110*scale,0,0)) ||
        std::abs(scale-s.last.scale)>.15f*scale;
    // Additional views, outline passes and pause frames never advance the simulation.
    if(!reset && elapsed==0 && square(s.x[0]-pose.guide[0])<1e-7f) return;
    if(reset) {
        s.x=pose.guide;
        s.last=pose;
        s.v.fill(Vec(0));
    }
    s.contacts=0;
    int steps=reset ? 1 : std::clamp(int(std::ceil(elapsed*120.f)),1,18);
    float h=reset ? 0.f : elapsed/steps;
    for(int step=1;step<=steps;step++) {
        Pose p=step==steps ? pose : between(s.last,pose,float(step)/steps);
        Chain prev=s.x;
        s.x[0]=p.guide[0];
        for(int j=1;j<=4;j++) {
            float k=115.f-18.f*j;
            Vec accel=(p.guide[j]-s.x[j])*k + Vec(0,0,-685.f*scale);
            s.v[j]=(s.v[j]+h*accel)*std::exp(-h*(12.f-1.4f*j));
            s.x[j]+=s.v[j]*h;
        }
        for(int i=0;i<7;i++) project(s,p);
        for(int j=1;j<=4;j++) s.v[j]=h>1e-6f ? limited((s.x[j]-prev[j])/h,760.f*scale) : Vec(0);
    }
    s.last=pose;
    s.t=now;
}
} // namespace studio_braid
