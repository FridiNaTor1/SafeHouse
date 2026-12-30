#pragma once

#include "world_tile.h"
#include "port_models.h"
#include "../bsp.h"
#include "../lo.h"
#include "../scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string_view>

namespace slyforge::commands::atlasApi::harbour {

using V = glm::vec3;

// The bearing is relative to each native waterfront, not to the world
// origin. Offsets and nominal deck levels are metres in the sailing map.
struct Approach {
    std::string_view code;
    float dx, dy, height;
};
inline constexpr Approach approaches[] = {
    {"p_ext", -13, -22, 2.1f},
    {"v_ext", 14, -15, 1.9f},
    {"h_ext", 5, 24, 1.5f},
    {"c_ext", 8, -19, 3.4f},
    {"o_ext", -12, -26, 1.9f},
    {"m_ext", -20, -15, 4.2f},
};

struct Site {
    V point{}, normal{};
    float gap = 1e6f;
    bool valid = false;
};

// Validate on the source's native solids, already baked to world cm. The
// height hint is not a substitute for checking for a floor on this tile.
inline bool groundAt(std::span<const SOE> ground, V p, Site& site) {
    const V a(p.x,p.y,p.z+220.f), b(p.x,p.y,std::max(40.f,p.z-220.f));
    site.point = b;
    for (const auto& entry : ground) {
        const BSPREF ref(entry.bsp,entry.geomWorld);
        LSG hit;
        if (!ClipSegmentBsp(ref,0,ref.cnode,a,b,1,&hit)) continue;
        if (!hit.psurf0) return false; // Already inside a closed volume at head height.
        if (hit.pos0.z <= site.point.z) continue;
        site.point = hit.pos0;
        site.normal = V(hit.plane0);
    }
    return site.normal.z > .76f;
}

// Reject invisible barriers and collision plates with no corresponding
// render surface. Test just the vertical line through the landing point.
inline float surfaceGap(const SCENE& scene, V p) {
    float gap = 1e6f;
    for (const auto& draw : scene.aglobset) {
        const auto& groups = draw.pglobset->aglob;
        for (size_t i=0;i<groups.size();++i) {
            if (!draw.afVisible[i]) continue;
            const auto& g = groups[i].iglobTemplate < 0 ? groups[i] : groups[size_t(groups[i].iglobTemplate)];
            if (g.meshk != MESHK_Strips) continue;
            const auto& mat = draw.amatGlob[i];
            auto relative = [&](uint32_t j) { return V(mat * glm::vec4(g.avtx[j].pos,1)) - p; };
            for (size_t j=0; j+2<g.aindex.size(); j+=3) {
                const auto ia=g.aindex[j], ib=g.aindex[j+1], ic=g.aindex[j+2];
                if (std::max({ia,ib,ic})>=g.avtx.size()) continue;
                const V a=relative(ia), b=relative(ib), c=relative(ic);
                if (std::min({a.x,b.x,c.x})>0 || std::max({a.x,b.x,c.x})<0 ||
                    std::min({a.y,b.y,c.y})>0 || std::max({a.y,b.y,c.y})<0) continue;
                const float u=b.x*c.y-b.y*c.x, v=c.x*a.y-c.y*a.x, w=a.x*b.y-a.y*b.x;
                if (std::min({u,v,w})<0 && std::max({u,v,w})>0) continue;
                if (std::abs(u+v+w)<.01f) continue;
                gap=std::min(gap,std::abs((u*a.z+v*b.z+w*c.z)/(u+v+w)));
                if (gap<1.f) return gap;
            }
        }
    }
    return gap;
}

inline Site landing(const DockPlacement& dock, const SCENE& scene, std::span<const SOE> ground) {
    const V out(dock.outX,dock.outY,0), right(-out.y,out.x,0);
    const V target = 100.f*(V(dock.x,dock.y,dock.height)-dock.landing*out);
    Site site;
    if (!groundAt(ground,target,site)) return site;
    site.gap = surfaceGap(scene,site.point);
    if (site.gap>75.f) return site;
    for (V step : {right,-right,-out}) {
        Site nearby;
        if (!groundAt(ground,site.point+step*95.f,nearby) ||
            std::abs(nearby.point.z-site.point.z)>62.f) return site;
    }
    site.valid = true;
    return site;
}

inline SHD& vertexColor() {
    static SHD shader = [] {
        SHD s;
        auto& pass=s.apass.emplace_back();
        pass.test=0x50000;
        pass.fTextured=pass.fBlend=false;
        s.cregs=1;
        return s;
    }();
    return shader;
}

// The native stern's wood is a two-pass repeating material. Borrow only
// the shader from the same streamed vessel; the ramp owns its vertices.
inline SHD* deckMaterial(const SCENE& ship) {
    for (const auto& draw : ship.aglobset) {
        const auto& groups=draw.pglobset->aglob;
        if (groups.size()<=2) continue;
        for (const auto& sub : groups[2].asubglob) {
            auto* s=sub.pshd;
            if (s && s->id==48225 && s->shdk==SHDK2_Lit && !s->psaa && !sub.psaa &&
                s->apass.size()==2 && s->atex.size()==1 && !(s->atex[0].grftex&3) &&
                !s->atex[0].apbmp.empty()) return s;
        }
    }
    return nullptr;
}

struct Walkway {
    V shore, crown, deck, half;
};

// end is the aft collision edge at local Y=505. The visible stern extends
// past Y=1050 and the coaming rises above the deck. Turn over that rail,
// then descend behind it between the wheel and the outer row of cannons.
// The two spans share a transverse axis so the full join is watertight.
inline Walkway route(V shore,V end,V right) {
    const V aft=glm::normalize(right);
    const V out(-aft.y,aft.x,0.f);
    return {shore, end+aft*70.f-out*645.f+V(0,0,188), end+out*125.f,
            aft*131.f-out*92.f};
}

inline SCENEGLOBSET gangway(V shore,V end,V right,SHD* wood,const HarbourArt& art) {
    const auto path=route(shore,end,right);
    const V points[]{V(0),path.crown-shore,path.deck-shore};
    const V down(0,0,12.f), seam(0,0,1.3f), half=path.half;
    SCENEGLOBSET draw;
    draw.pglobset=std::make_shared<GLOBSET>();
    auto& model=*draw.pglobset;
    auto& g=model.aglob.emplace_back();
    g.rp3=2;
    g.rp=Rp2FromRp3(g.rp3);
    g.rtck=-1;
    g.uFog=1.f;
    g.sMRD=1e10f;
    g.fDraw=true;
    if (art && art->entries[Models::Ramp]) {
        g.grfMesh=0x10; g.grfMesh3=0x80;
        g.posCenter=model.posCenter=(points[2]-down)*.5f;
        for(int j=0;j<2;++j) {
            const glm::mat3 span(points[j]-points[j+1],half*2.f,down);
            art->emit(Models::Ramp,g,span,(points[j]+points[j+1])*.5f-down,art->modules(span[0],span[1]));
        }
        model.sRadius=g.sRadius;
        draw.fTransform=draw.fBounds=true;
        draw.posBounds=shore+g.posCenter;
        draw.sBoundsRadius=g.sRadius;
        draw.amatGlob.emplace_back(1.f)[3]=glm::vec4(shore,1.f);
        draw.afVisible.push_back(1);
        draw.apglInst.push_back(nullptr);
        return draw;
    }
    auto quad=[&](V a,V b,V c,V d,uint32_t color,uint32_t lit=0,glm::vec2 uv=glm::vec2(0)) {
        const auto i=uint32_t(g.avtx.size());
        const V normal=glm::normalize(glm::cross(b-a,c-a));
        for (V pos : {a,b,c,d}) {
            const size_t k=g.avtx.size()-i;
            auto& v=g.avtx.emplace_back();
            v.pos=pos;
            v.normal=normal;
            v.uv={(k==0 || k==3) ? 0.f : 1.18f, k>=2 ? uv.y : uv.x};
            v.rgbaA=v.rgbaSrc=color;
            v.rgbaB=lit ? lit : color;
        }
        g.aindex.insert(g.aindex.end(),{i,i+1,i+2,i,i+2,i+3});
    };
    for (int j=0;j<2;++j) {
        const V a=points[j]-half,b=points[j]+half,c=points[j+1]+half,d=points[j+1]-half;
        if (!j) quad(a-down,b-down,b,a,0x80213347u);
        quad(b-down,c-down,c,b,0x801d2e40u);
        if (j) quad(c-down,d-down,d,c,0x80213347u);
        quad(d-down,a-down,a,d,0x801d2e40u);
        quad(d-down,c-down,b-down,a-down,0x80152131u);
        quad(a-seam,b-seam,c-seam,d-seam,0x80191e25u);
    }
    // At the inboard end the aft deck curves 24–46 cm below the walking
    // surface. Seat the last plank on a recessed timber sill.
    const V sillBack=points[2]+(points[1]-points[2])*.05f-down;
    const V sillFront=points[2]-down;
    const V inset=half*.96f, drop(0,0,50.f);
    const V sill[]{sillBack-inset,sillBack+inset,sillFront+inset,sillFront-inset};
    for (int i=0;i<4;++i) {
        const V a=sill[i], b=sill[(i+1)%4];
        quad(a-drop,b-drop,b,a,0x801c2b3du);
    }
    auto& trim=g.asubglob.emplace_back();
    trim.pshd=&vertexColor();
    trim.cvtx=uint32_t(g.avtx.size());
    trim.indexCount=uint32_t(g.aindex.size());
    float v0=0;
    for (int j=0;j<2;++j) {
        const V delta=points[j+1]-points[j];
        const float run=glm::length(delta);
        if (!(run>10.f && run<10000.f)) return {};
        const int count=int(std::ceil(run/34.f));
        const float stride=run/(count*322.f);
        for (int i=0;i<count;++i) {
            const V a=points[j]+delta*(float(i)/count);
            const V b=points[j]+delta*(float(i+1)/count-(i+1<count ? 1.4f/run : 0.f));
            const uint32_t tint=(i*3+i/4)%5;
            if (wood) {
                quad(a-half,a+half,b+half,b-half,0x80535f68u+0x00030303u*tint,
                     0x50616970u+0x00020202u*tint,{v0,v0+stride});
                v0+=stride;
            } else {
                const uint32_t color=0x802f455au+0x00020204u*tint;
                const V band=b-a;
                const float grain=.31f+.09f*(i%4);
                const V g0=a+band*grain,g1=a+band*(grain+.05f),edge=b-band*.08f;
                quad(a-half,a+half,g0+half,g0-half,color);
                quad(g0-half,g0+half,g1+half,g1-half,color-0x05080a);
                quad(g1-half,g1+half,edge+half,edge-half,color+0x020304);
                quad(edge-half,edge+half,b+half,b-half,color+0x070b0e);
            }
        }
    }
    g.posCenter=model.posCenter=(points[2]-down)*.5f;
    for (const auto& v:g.avtx) g.sRadius=std::max(g.sRadius,glm::distance(g.posCenter,v.pos));
    model.sRadius=g.sRadius;
    auto& sub=g.asubglob.emplace_back();
    sub.pshd=wood ? wood : &vertexColor();
    sub.ivtxFirst=g.asubglob.front().cvtx;
    sub.firstIndex=g.asubglob.front().indexCount;
    sub.cvtx=uint32_t(g.avtx.size())-sub.ivtxFirst;
    sub.indexCount=uint32_t(g.aindex.size())-sub.firstIndex;
    draw.fTransform=draw.fBounds=true;
    draw.posBounds=shore+g.posCenter;
    draw.sBoundsRadius=g.sRadius;
    auto& pose=draw.amatGlob.emplace_back(1.f);
    pose[3]=glm::vec4(shore,1.f);
    draw.afVisible.push_back(1);
    draw.apglInst.push_back(nullptr);
    return draw;
}

// Two short amber strokes sit just over the real floor. They have no
// physical volume and cannot bridge a gap or hide a missing coast.
inline SCENEGLOBSET mark(const Site& site, const DockPlacement& dock) {
    SCENEGLOBSET draw;
    draw.pglobset=std::make_shared<GLOBSET>();
    auto& model=*draw.pglobset;
    auto& g=model.aglob.emplace_back();
    g.rp3=2;
    g.rp=Rp2FromRp3(g.rp3);
    g.rtck=-1;
    g.uFog=1.f;
    g.sMRD=1e10f;
    g.fDraw=true;
    const V inland(-dock.outX,-dock.outY,0);
    const V right=glm::normalize(glm::cross(inland,site.normal));
    const V up=glm::cross(site.normal,right);
    for (float side : {-1.f,1.f}) {
        const V a=site.normal*5.f+up*60.f, b=site.normal*5.f+right*(side*83.f)+up*16.f;
        const V n=glm::normalize(glm::cross(site.normal,b-a))*8.f;
        const auto i=uint32_t(g.avtx.size());
        for (V pos : {a-n,b-n,b+n,a+n}) {
            auto& v=g.avtx.emplace_back();
            v.pos=pos;
            v.normal=site.normal;
            v.uv={0,0};
            v.rgbaA=v.rgbaB=v.rgbaSrc=0x8048beffu;
        }
        g.aindex.insert(g.aindex.end(),{i,i+1,i+2,i,i+2,i+3});
    }
    g.sRadius=model.sRadius=100.f;
    auto& sub=g.asubglob.emplace_back();
    sub.pshd=&vertexColor();
    sub.cvtx=uint32_t(g.avtx.size());
    sub.indexCount=uint32_t(g.aindex.size());
    draw.fTransform=draw.fBounds=true;
    draw.posBounds=site.point;
    draw.sBoundsRadius=g.sRadius;
    auto& pose=draw.amatGlob.emplace_back(1.f);
    pose[3]=glm::vec4(site.point,1.f);
    draw.afVisible.push_back(1);
    draw.apglInst.push_back(nullptr);
    return draw;
}

// Optional QA view of the static BSP. Values are decimetres above the
// source origin plus 16384, high bit for a walkable normal. Zero is void.
inline void survey(const char* code, V origin, std::span<const SOE> ground) {
    const char* trace = std::getenv("SLY3_PORT_SURVEY");
    if (!trace || *trace != '1') return;
    struct Tree { BSPREF bsp; V lo, hi; };
    std::vector<Tree> trees;
    for (const auto& entry : ground) {
        const auto& g = entry.geomWorld;
        if (g.apos.empty()) continue;
        V lo = g.apos.front(), hi = lo;
        for (const V p : g.apos) {
            lo = glm::min(lo,p);
            hi = glm::max(hi,p);
        }
        trees.push_back({BSPREF(entry.bsp,g),lo,hi});
    }
    constexpr char digits[] = "0123456789abcdef";
    for (int y=-250;y<=250;y+=2) {
        char row[251*4+1]{};
        int j = 0;
        for (int x=-250;x<=250;x+=2) {
            const V a=origin+V(x*100,y*100,30000), b=origin+V(x*100,y*100,-15000);
            int sample=0;
            float z=b.z;
            for (const auto& tree:trees) {
                if (a.x<tree.lo.x || a.x>tree.hi.x || a.y<tree.lo.y || a.y>tree.hi.y || tree.hi.z<z) continue;
                LSG hit;
                if (!ClipSegmentBsp(tree.bsp,0,tree.bsp.cnode,a,b,1,&hit) || hit.pos0.z<=z) continue;
                z=hit.pos0.z;
                sample=int(std::round((z-origin.z)*.1f))+16384+(hit.plane0.z>.76f ? 32768 : 0);
            }
            for (int bit=12;bit>=0;bit-=4) row[j++]=digits[(sample>>bit)&15];
        }
        std::printf("atlas: coast %s %d %s\n",code,y,row);
    }
    std::fflush(stdout);
}

} // namespace slyforge::commands::atlasApi::harbour
