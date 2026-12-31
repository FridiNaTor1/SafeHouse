#pragma once
// V2 only. The lock has two real, opaque, independently visible water meshes.
// The dam, water sensors and nearby ground are deliberately not water probes.
#include "disc.h"
#include "regionids.h"
#include "scene.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace slyforge::packs::waterLayers {
using Pass = std::array<glm::vec4,112>;
struct Layer {
    int owner,group;
    unsigned triangles,edges,start;
};
inline constexpr unsigned MaxEdges=77;
inline constexpr float Step=1.125f; // maximum XY error < 0.80 cm; shader excludes a 1 cm bank
static_assert(77+34 <= (96-68)*4);

// Follow the tree's active channels. Skip group ids not reachable from the
// root, including the case of a disabled camera channel. The depth test in
// the shader still decides whether the surface is visible at a given pixel.
inline bool reachable(const GLOBSET& gs,size_t group,unsigned channels) {
    if (gs.asphereset.empty()) return true;
    std::array<int,256> path{};
    size_t count=1;
    size_t budget=gs.asphereset.size();
    while (count && budget--) {
        const auto i=size_t(path[--count]);
        if (i>=gs.asphereset.size()) continue;
        for (const auto& s:gs.asphereset[i]) {
            if (!(s.mask&channels)) continue;
            if (s.kind==0 && size_t(s.iglob)==group) return true;
            if (s.kind==1 && count<path.size()) path[count++]=s.iset;
        }
    }
    return false;
}

using Point=glm::vec2;
inline bool less(Point a,Point b) { return a.x<b.x || (a.x==b.x && a.y<b.y); }
inline double area(Point a,Point b) { return double(a.x)*b.y-double(a.y)*b.x; }
struct Edge {
    Point a,b;
    bool operator<(const Edge& e) const { return less(a,e.a) || (a==e.a && less(b,e.b)); }
};

// Cancel shared triangle edges, then require a single closed exterior ring.
// No scene pointers, masks or camera-dependent order survive the frame.
inline bool encode(Pass& out,unsigned layer,const Layer& spec,const GLOB& mesh,
                   const glm::mat4& model,const glm::vec3& eye) {
    if (mesh.meshk!=MESHK_Strips || !mesh.pgl || mesh.rp!=3 || !mesh.abone.empty() ||
        mesh.fHistoryWorld || (mesh.grfMesh&8) || mesh.pwrbg || mesh.rtck!=-1 ||
        mesh.aindex.size()!=3u*spec.triangles || mesh.aindex.size()>441u || mesh.asubglob.empty()) return false;
    size_t first=0;
    for (const auto& sub:mesh.asubglob) {
        if (!sub.pshd || sub.ishdFile!=234u || sub.firstIndex!=first || sub.indexCount%3u ||
            sub.indexCount>mesh.aindex.size()-first) return false;
        first+=sub.indexCount;
    }
    if (first!=mesh.aindex.size()) return false;
    std::array<Edge,441> edges;
    glm::vec3 lo(0.f),hi(0.f);
    double triangleArea=0.;
    for (size_t i=0;i<first;i+=3) {
        Point p[3];
        for (unsigned j=0;j<3;++j) {
            const auto v=size_t(mesh.aindex[i+j]);
            if (v>=mesh.avtx.size()) return false;
            const auto q=model*glm::vec4(mesh.avtx[v].pos,1.f);
            if (!(q.w==1.f && std::isfinite(glm::dot(q,q)))) return false;
            const glm::vec3 xyz(q);
            if (i+j==0) lo=hi=xyz;
            lo=glm::min(lo,xyz);
            hi=glm::max(hi,xyz);
            p[j]=Point(q);
        }
        const double a=std::abs(area(p[1]-p[0],p[2]-p[0]));
        if (!(a>1.)) return false;
        triangleArea+=a;
        for (unsigned j=0;j<3;++j) {
            const auto a0=p[j],b0=p[(j+1)%3];
            edges[i+j]=less(a0,b0)?Edge{a0,b0}:Edge{b0,a0};
        }
    }
    if (hi.z-lo.z>.5f || !(eye.z>hi.z+.5f)) return false;
    std::sort(edges.begin(),edges.begin()+first);
    size_t n=0;
    for (size_t i=0;i<first;) {
        size_t end=i+1;
        while (end<first && edges[end].a==edges[i].a && edges[end].b==edges[i].b) ++end;
        if (end-i==1) edges[n++]=edges[i];
        if (end-i>2) return false;
        i=end;
    }
    if (n!=spec.edges || n>MaxEdges || !n || spec.start+n>112) return false;
    std::array<Point,MaxEdges> ring;
    ring[0]=edges[0].a;
    auto point=edges[0].b;
    double ringArea=area(ring[0],point);
    for (size_t i=1;i<n;++i) {
        if (point==ring[0]) return false;
        ring[i]=point;
        size_t match=n;
        for (size_t j=i;j<n;++j) {
            if (edges[j].a!=point && edges[j].b!=point) continue;
            if (match!=n) return false;
            match=j;
        }
        if (match==n) return false;
        std::swap(edges[i],edges[match]);
        point=edges[i].a==point?edges[i].b:edges[i].a;
        ringArea+=area(ring[i],point);
    }
    if (point!=ring[0] || std::abs(std::abs(ringArea)-triangleArea)>triangleArea*1.e-5) return false;
    // Two 15-bit coordinates in an ordinary finite, normal binary32 value.
    // Explicit bias avoids NaN, infinity and subnormal bit patterns on both APIs.
    static_assert(sizeof(float)==sizeof(uint32_t));
    if (hi.x-lo.x>32767.f*Step || hi.y-lo.y>32767.f*Step) return false;
    for (unsigned i=0;i<n;++i) {
        const auto q=glm::uvec2((ring[i]-Point(lo))/Step+.5f);
        const uint32_t bits=0x20000000u+q.x+(q.y<<15u);
        const unsigned k=spec.start+i;
        std::memcpy(&out[68u+k/4u][k%4u],&bits,sizeof(bits));
    }
    out[66u+layer]={lo.x,lo.y,(lo.z+hi.z)*.5f,float(n)};
    return true;
}

inline void capture(Pass& out,const SCENE& scene,int record,unsigned serial,unsigned channels,
                    const glm::vec3& eye) {
    // StudioGraph::stage already clears the entire block, even on a bypass.
    if (record<=0 || record!=g_disc.IworldFromName("h_ext") ||
        (g_disc.Region()!=DISCREGION::Europe && g_disc.Region()!=DISCREGION::Usa)) return;
    // The local disc's ids mirror native_water::waterGroups. In particular
    // 110166 must never be treated as the lower channel on a PAL disc.
    const Layer layers[]={{1,sly3::OidFromUsa(110171),147,77,0},
                          {sly3::OidFromUsa(93946),sly3::OidFromUsa(110166),32,34,77}};
    const bool log=std::getenv("SLYFORGE_STUDIO_WATER_TRACE")!=nullptr;
    for (unsigned layer=0;layer<2;++layer) {
        const auto& spec=layers[layer];
        unsigned matched=0;
        for (const auto& obj:scene.aglobset) {
            if (obj.oid!=spec.owner || !obj.fTransform || !obj.pglobset || obj.irtgt>=0 ||
                obj.fForeground || !(obj.gAlpha>=.999f)) continue;
            const auto& gs=*obj.pglobset;
            for (size_t i=0;i<gs.aglob.size();++i) {
                const auto& mesh=gs.aglob[i];
                if (mesh.n0!=spec.group || i>=obj.amatGlob.size() || i>=obj.afVisible.size() ||
                    !obj.afVisible[i] || (i<obj.aamatBone.size() && !obj.aamatBone[i].empty()) ||
                    !reachable(gs,i,channels)) continue;
                if (++matched==1) encode(out,layer,spec,mesh,obj.amatGlob[i],eye);
            }
        }
        auto& row=out[66u+layer];
        if (matched!=1) row=glm::vec4(0.f);
        if (log)
            std::printf("studio-water: record=%d serial=%u region=%s owner=%d group=%d matched=%u "
                        "edges=%u z=%.4f eye=%.1f,%.1f,%.1f\n",
                        record,serial,g_disc.Region()==DISCREGION::Usa?"usa":"pal",spec.owner,spec.group,
                        matched,unsigned(row.w),row.z,eye.x,eye.y,eye.z);
    }
}
} // namespace slyforge::packs::waterLayers
