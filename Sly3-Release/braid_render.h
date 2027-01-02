#pragma once
#include "braid_sim.h"
#include "scene.h"
#include <cstdio>
#include <cstdlib>

namespace studio_braid {
using Mat=glm::mat4;
inline Vec point(const Mat& m, Vec pos) { return Vec(m*glm::vec4(pos,1)); }
inline Vec rotateBetween(Vec from,Vec to,Vec v) {
    Vec axis=glm::cross(from,to);
    float c=std::clamp(glm::dot(from,to),-1.f,1.f);
    if(c<-.9999f) {
        Vec ortho=direction(glm::cross(from,std::abs(from.x)<.75f ? Vec(1,0,0):Vec(0,1,0)),Vec(0,0,1));
        return 2.f*glm::dot(v,ortho)*ortho-v;
    }
    return v+glm::cross(axis,v)+glm::cross(axis,glm::cross(axis,v))/(1+c);
}
// The 13-material Atelier skin has a private hair/face palette. Match its full
// layout before touching it. Neither the original actor nor other skins qualify.
struct Slots { int hair=-1, body=-1, tail=-1, face=-1; };
template <size_t N> inline bool isPalette(const GLOB& g,const int (&ids)[N]) {
    if(g.abone.size()!=N) return false;
    for(size_t i=0;i<N;i++) if(g.abone[i].ibone!=ids[i] || g.abone[i].oid!=28) return false;
    return true;
}
inline bool matches(const SCENEGLOBSET& s,Slots& slots) {
    if(s.oid!=28 || !s.pglobset || s.pglobset->aglob.size()!=s.aamatBone.size()) return false;
    const int hairJoints[]={87,86,85,82,96,93,90,57};
    const int bodyJoints[]={8,11,13,16,106,107,104,105,26,52,57,43,45,47,50,49,48,29,32,34,40,38,36,19,67,71,75,79,100,103};
    const int tailJoints[]={16,19,20,21,22,23,104,106};
    const int faceJoints[]={57,100,103,79,75,71,67,26,52,60,63,90,93,96};
    // Region-specific group order changes between PAL and USA.
    for(size_t i=0;i<s.aamatBone.size();++i) {
        const auto& g=s.pglobset->aglob[i];
        if(s.aamatBone[i].size()!=g.abone.size()) continue;
        if(g.aindex.size()==3*138180 && isPalette(g,hairJoints)) slots.hair=int(i);
        if(g.aindex.size()==3*49689 && isPalette(g,bodyJoints)) slots.body=int(i);
        if(g.aindex.size()==3*22386 && isPalette(g,tailJoints)) slots.tail=int(i);
        if(g.aindex.size()==3*39533 && isPalette(g,faceJoints)) slots.face=int(i);
    }
    return slots.hair>=0 && slots.body>=0 && slots.tail>=0 && slots.face>=0;
}
inline glm::quat rotation(const Mat& m) {
    const Vec x=direction(Vec(m[0]),Vec(1,0,0));
    const Vec z=direction(glm::cross(x,Vec(m[1])),Vec(0,0,1));
    return glm::normalize(glm::quat_cast(glm::mat3(x,glm::cross(z,x),z)));
}
// Preserve hip animation and the complete native swing. Filter the orientation
// of the distal joints and reconstruct each pivot from the previous segment.
inline float followTail(State& s,std::vector<Mat>& tail,float now,float scale) {
    const Chain rest={{Vec(-13.93f,0,138.85f),Vec(-53.45f,0,104.03f),Vec(-99.39f,0,87.91f),
                       Vec(-106.90f,0,42.56f),Vec(-134.12f,0,31.84f)}};
    const Vec origin(11.867f,0,154);
    const Vec tip=Vec(-180,0,37)-origin;
    Vec base=point(tail[1],rest[0]-origin),nativeTip=point(tail[5],tip);
    const float dt=now-s.tailTime;
    const bool reset=std::abs(scale-s.tailScale)>.15f*scale || s.tailTime<0 || dt<0 || dt>.15f || square(base-s.tailRoot)>110*110*scale*scale;
    s.tailTime=now; s.tailScale=scale; s.tailRoot=base;
    Vec pivot=point(tail[2],rest[1]-origin);
    for(int j=1;j<=4;j++) {
        auto& m=tail[1+j];
        glm::quat wanted=rotation(m);
        auto& frame=s.tailRotation[j-1];
        auto& last=s.tailPrevious[j-1];
        if(reset) frame=wanted;
        else if(dt>0) {
            const int steps=std::clamp(int(std::round(dt*120.f)),1,18);
            const float a=1.f-std::exp(-dt/(steps*(.019f+.014f*j)));
            const float limit=.11f+.066f*j;
            for(int i=1;i<=steps;++i) {
                const auto target=glm::normalize(glm::slerp(last,wanted,float(i)/steps));
                frame=glm::normalize(glm::slerp(frame,target,a));
                const float angle=2*std::acos(std::min(1.f,std::abs(glm::dot(target,frame))));
                const float width=limit*.32f, start=limit-width;
                if(angle>start) {
                    const float u=(angle-start)/width;
                    const float soft=start+width*u/std::sqrt(1.f+u*u);
                    frame=glm::normalize(glm::slerp(target,frame,soft/angle));
                }
            }
        }
        if(reset || dt>0) last=wanted;
        glm::mat3 correction=glm::mat3_cast(frame*glm::conjugate(wanted));
        Vec next=pivot;
        if(j<4) next+=correction*(point(tail[j+2],rest[j+1]-origin)-point(m,rest[j]-origin));
        glm::mat3 basis=correction*glm::mat3(m);
        m=Mat(basis);
        m[3]=glm::vec4(pivot-basis*(rest[j]-origin),1);
        pivot=next;
    }
    return glm::length(point(tail[5],tip)-nativeTip);
}

inline void draw(SCENEGLOBSET& s,float t,const void* actor) {
    Slots slots;
    if(!matches(s,slots)) return;
    static const bool off=std::getenv("SLY3_NO_BRAID")!=nullptr;
    static const bool trace=std::getenv("SLY3_BRAID_TRACE")!=nullptr;
    if(!s.braid) s.braid=std::make_shared<State>();
    else if(s.braid.use_count()!=1) s.braid=std::make_shared<State>(*s.braid);
    State& st=*s.braid;
    st.faceGroup=slots.face;
    st.bodyGroup=slots.body;
    st.speech=studio_speech::current(actor);
    if(trace && st.speech.active && st.t!=t) {
        const auto& q=st.speech;
        const auto& p=q.pose;
        std::printf("lips: t=%.5f clock=%.5f from=%d to=%d blend=%.5f rig=%.5f %.5f %.5f %.5f %.5f %.5f %.5f\n",
             t,q.time,q.from,q.to,q.mix,p.upper,p.lower,p.left,p.right,p.spread,p.forward,p.chin);
    }
    // The game's discrete mouth goals jump 1-3 frames AFTER their audio
    // markers. Retarget only vertical travel in head space. Retain the game's
    // rotations, lateral gesture and gaze, and match the two sides of the seam.
    if(st.speech.active) st.lastSpeech=t;
    const float elapsed=t-st.lastSpeech;
    if(st.lastSpeech>=0.f && elapsed>=0.f && elapsed<.075f) {
        auto& bodyPose=s.aamatBone[slots.body];
        auto& facePose=s.aamatBone[slots.face];
        const Mat& headPose=bodyPose[10];
        const glm::mat3 basis(headPose);
        if(std::abs(glm::determinant(basis))>1.e-7f) {
            const glm::mat3 local=glm::inverse(basis);
            const float blend=1.f-glm::smoothstep(.043f,.075f,elapsed);
            const Vec anchor(22.f,-3.f,64.f);
            for(int j=0;j<2;j++) {
                Mat& m=bodyPose[28+j];
                const Vec offset=local*(point(m,anchor)-point(headPose,anchor));
                const float drop=st.speech.pose.nativeDrop*(j ? .96f : .89f);
                m[3]+=headPose[2]*((-drop-offset.z)*blend);
                facePose[1+j]=m;
            }
        }
    }
    if(off) return;
    auto& hair=s.aamatBone[slots.hair];
    const auto& body=s.aamatBone[slots.body];
    const Vec hairOrigin(11.867f,0,154), bodyOrigin(0,0,126.120804f);
    const Chain rest={{Vec(-16.28f,5.65f,210.77f),Vec(-52.32f,.89f,187.07f),Vec(-77.40f,-1.44f,175.09f),
                       Vec(-98.23f,-1.44f,164.99f),Vec(-122.f,-2,152)}};
    auto joint=[&](int slot,Vec p) { return point(body[slot],p-bodyOrigin); };
    const Mat& head=hair[7];
    Pose pose{};
    float scale=pose.scale=glm::length(Vec(body[8][0]));
    if(!(scale>.01f && scale<100.f)) return;
    Vec back=pose.back=direction(-Vec(body[8][0]),Vec(-1,0,0));
    pose.guide[0]=point(head,rest[0]-hairOrigin);
    for(int j=1;j<=4;j++) {
        Vec d=rest[j]-rest[j-1];
        // Head rotation drives the root. The animated spine guides the free end.
        Vec guide=glm::mix(glm::mat3(head)*d,glm::mat3(body[8])*d,j==1 ? .35f : .8f);
        pose.guide[j]=pose.guide[j-1]+direction(guide,back)*(glm::length(d)*scale);
    }
    const Vec left=joint(17,{-1,-21.3f,180.6f}),right=joint(11,{.82f,19.08f,180.6f});
    const Vec le=joint(18,{-5.7f,-63.2f,170.9f}),re=joint(12,{-3.8f,61.6f,171.8f});
    const Vec hip=joint(3,{7.27f,0,139.58f}),mid=joint(8,{8.73f,-1.11f,150.07f});
    pose.body={{
        {joint(10,{0,-1,207}),joint(10,{0,-1,216}),32*scale},
        {joint(9,{2.18f,-1,181.29f}),joint(10,{2.82f,-.79f,191.94f}),13*scale},
        {mid,joint(8,{8,-1,170}),22*scale},
        {joint(8,{8,-13,169}),joint(8,{8,11,169}),21*scale},
        {hip,mid,22*scale},
        {left,right,15*scale},
        {left,le,14*scale}, {right,re,14*scale},
        {le,joint(19,{-5.4f,-97.8f,163.6f}),11*scale},
        {re,joint(13,{-3.8f,96.4f,166.1f}),11*scale},
        {joint(6,{4.8f,-15.88f,125.12f}),joint(4,{4.8f,15.88f,125.12f}),21*scale},
        {hip,joint(23,{-13.9f,0,138.8f}),19*scale}
    }};
    for(const Vec& x:pose.guide) if(!std::isfinite(square(x))) return;
    for(const auto& cap:pose.body) if(!std::isfinite(square(cap.a)+square(cap.b))) return;
    const bool newTime=st.t!=t;
    auto& tails=s.aamatBone[slots.tail];
    const float tailLag=followTail(st,tails,t,scale);
    // Use this frame's *rendered* tail, not a second spring or the unfiltered rig.
    // These radii come from the five rest-space sections of material 12.
    const std::array<Vec,6> tailPath={{Vec(-13.93f,0,138.85f),Vec(-53.45f,0,104.03f),
        Vec(-99.39f,0,87.91f),Vec(-106.90f,0,42.56f),Vec(-134.12f,0,31.84f),Vec(-180,0,37)}};
    const float tailRadii[]={17.f,23.f,26.f,20.f,12.f};
    Vec start=point(tails[1],tailPath[0]-hairOrigin);
    for(int j=0;j<5;++j) {
        Vec end=point(tails[std::min(j+2,5)],tailPath[j+1]-hairOrigin);
        pose.body[12+j]={start,end,tailRadii[j]*scale};
        start=end;
    }
    advance(st,pose,t);
    // Construct a rotation-minimizing frame. Keep the four rest-space pivots
    // continuous. Only this entry's render palette is written, never the pose.
    glm::mat3 basis(head);
    for(int j=0;j<4;j++) {
        Vec a=direction(basis*(rest[j+1]-rest[j]),back);
        Vec b=direction(st.x[j+1]-st.x[j],a);
        for(int i=0;i<3;i++) basis[i]=rotateBetween(a,b,basis[i]);
        Mat m(basis);
        m[3]=glm::vec4(st.x[j]-basis*(rest[j]-hairOrigin),1);
        hair[3-j]=m;
    }
    if(trace && newTime) {
        // QA only. Record the matrices passed to skinning, never any mesh data.
        auto logPalette=[](const char* key,const std::vector<Mat>& matrices) {
            std::printf("braid %s:",key);
            for(const auto& m:matrices)
                for(int c=0;c<4;c++)
                    std::printf(" %.8g %.8g %.8g",m[c].x,m[c].y,m[c].z);
            std::printf("\n");
        };
        logPalette("hair",hair);
        logPalette("body",body);
        logPalette("tail",s.aamatBone[slots.tail]);
        logPalette("collar",s.aamatBone[slots.face]);
        std::printf("tail lag: %.3f\n",tailLag);
        float gap=1e5f,err=0;
        for(int j=1;j<=4;j++) {
            err=std::max(err,std::abs(glm::length(st.x[j]-st.x[j-1])-scale*glm::length(rest[j]-rest[j-1])));
            for(int k=0;k<=8;k++) {
                Vec v=glm::mix(st.x[j-1],st.x[j],k/8.f);
                if(j==1 && k<4) continue;
                for(size_t i=1;i<=5;i++)
                    gap=std::min(gap,glm::length(separation(v,pose.body[i]))-pose.body[i].radius);
            }
        }
        std::printf("braid: t=%.5f contacts=%u gap=%.3f lenError=%.3f swing=%.2f scale=%.2f\n",
                    t,st.contacts,gap,err,glm::length(st.x[4]-pose.guide[4]),scale);
    }
}
} // namespace studio_braid
