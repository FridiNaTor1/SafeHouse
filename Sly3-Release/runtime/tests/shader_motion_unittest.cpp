// Standalone CPU regression. No disc, renderer, GPU, GL loader or guest code.
#include "shader_studio_motion.h"
#include <cstdio>
#include <stdexcept>
using namespace slyforge::packs::motion;
#define VERIFY(condition) do { if(!(condition)) throw std::runtime_error(#condition); } while(0)

namespace {
struct Draw {
    int kind=3;
    const GLOB *pglob{},*pglobGeom{};
    const M* pmat{};
    const std::vector<M>* pamatBone{};
    float alpha=1;
    const SCENEGLOBSET* psgs{};
    size_t iglob{};
};
struct Room {
    SCENE scene;
    SHD shader;
    std::shared_ptr<GLOBSET> asset=std::make_shared<GLOBSET>();
    std::vector<Draw> draws;
    std::vector<M> bones{M(1)};
    M vp{0};
    Tracker run;
    explicit Room(size_t n=1) {
        // Reversed Z. The W of each point is its distance on the +Z axis.
        vp[0].x=1; vp[1].y=1; vp[2].w=1; vp[3].z=1;
        shader.shdk=SHDK2_Plain;
        auto& g=asset->aglob.emplace_back();
        g.rtck=-1; g.sRadius=1.6f;
        g.asubglob.emplace_back().pshd=&shader;
        g.asubglob[0].indexCount=3;
        for(V p:{V(-1,-1,0),V(1,-1,.3f),V(0,1,.6f)}) {
            auto& v=g.avtx.emplace_back();
            v.pos=p; v.rgbaA=0x80808080u;
            g.aindex.push_back(unsigned(g.aindex.size()));
        }
        scene.aglobset.resize(n);
        for(auto& e:scene.aglobset) {
            // Same OID, same load offset and even the same shared mesh.
            e.oid=24; e.pglobset=asset;
            e.amatGlob.emplace_back(1.f)[3].z=5.f;
            e.posBounds={0,0,5}; e.fBounds=true; e.sBoundsRadius=1.5f;
            Draw d;
            d.psgs=&e; d.pmat=&e.amatGlob.front(); d.pglob=d.pglobGeom=&g;
            draws.push_back(d);
        }
    }
    void frame(bool valid) {
        run.arm(); run.capture(scene,draws,vp,1280,720);
        run.prepare(true,valid);
        run.commit();
    }
    M& model(size_t i=0) { return scene.aglobset[i].amatGlob[0]; }
    bool masked(int lane,glm::vec2 uv) const {
        const int x=int(uv.x*128),y=int(uv.y*36);
        return (run.packet.grid.tiles[(y/4)*16+x/8][lane] & (1u<<((y%4)*8+x%8)))!=0;
    }
};
glm::vec2 uv(H p) { return glm::vec2(p)*(.5f/p.w)+.5f; }
void displacement() {
    Room r(2);
    r.frame(false);
    VERIFY(!r.run.packet.stats.paired);
    r.vp[3].x=.15f;
    r.frame(true);
    VERIFY(r.run.packet.stats.paired && r.run.packet.stats.stationary==2 && !r.run.packet.stats.triangles);
    const M before=r.model(),vp=r.vp;
    r.model()[3].x=.6f;
    r.model()[3].z+=.4f;
    r.vp[3].x=.05f;
    r.frame(true);
    const auto& t=r.run.packet.stats;
    VERIFY(t.paired && t.rigid==1 && t.stationary==1 && t.triangles==1 && !t.rejected);
    const auto& a=r.run.packet.grid.data;
    const auto& g=r.asset->aglob[0];
    const V weights(.3f,.2f,.5f);
    V local(0),bary;
    for(int j=0;j<3;j++) {
        local+=g.avtx[j].pos*weights[j];
        const H current=r.vp*(r.model()*H(g.avtx[j].pos,1));
        bary[j]=weights[j]*current.w;
        VERIFY(glm::length(glm::vec2(a[j])-uv(current))<1.e-6f);
    }
    bary/=bary.x+bary.y+bary.z;
    const H p=r.vp*(r.model()*H(local,1));
    const auto side=glm::vec2(a[1]-a[0]),leg=glm::vec2(a[2]-a[0]),v=uv(p)-glm::vec2(a[0]);
    const auto cross=[](glm::vec2 x,glm::vec2 y){ return x.x*y.y-x.y*y.x; };
    const float b=cross(v,leg)/cross(side,leg),c=cross(side,v)/cross(side,leg);
    VERIFY(glm::length(bary-V(1.f-b-c,b,c))<1.e-6f);
    bary={1.f-b-c,b,c};
    // The shader interpolates current screen weights / current clip W.
    H q(0);
    float z=0;
    for(int j=0;j<3;j++) { q+=a[j+3]*a[j].w*bary[j]; z+=a[j].z*bary[j]; }
    const auto expected=uv(vp*(before*H(local,1)));
    VERIFY(glm::length(uv(q)-expected)<1.e-6f && std::abs(p.z/p.w-z)<1.e-6f);
    VERIFY(glm::length(uv(q)-uv(vp*(r.model()*H(local,1))))>.04f);
    const unsigned cell=unsigned(uv(p).x*16)+16*unsigned(uv(p).y*9);
    VERIFY(r.run.packet.grid.tiles[cell].x==1u && r.masked(3,uv(p)));
    VERIFY(r.masked(3,expected) && !r.masked(3,{.02f,.02f}));
    std::printf("camera + moving rigid + static instance: previous u=%.6f expected=%.6f, z=%.6f\n",uv(q).x,expected.x,z);
}
void masks() {
    Room r;
    r.frame(false);
    r.draws[0].pamatBone=&r.bones;
    r.model()[3].x=.1f;
    r.frame(true);
    VERIFY(!r.run.packet.stats.rigid && r.run.packet.stats.skinned==1);
    VERIFY(r.masked(1,{.5f,.5f}) && r.masked(2,{.5f,.5f}) && !r.masked(1,{.03f,.03f}));
    r.draws.clear();
    r.frame(true);
    VERIFY(r.run.packet.stats.revealed==1 && !r.masked(1,{.5f,.5f}) && r.masked(2,{.5f,.5f}));
    Room detail;
    detail.frame(false);
    detail.model()[3].x=.25f;
    detail.asset->aglob[0].avtx[0].pos.x+=.1f;
    detail.frame(true);
    VERIFY(detail.run.packet.stats.rejected==1 && !detail.run.packet.stats.triangles);
    detail.model()[3].x=.35f;
    detail.model()[3].z=.4f;
    detail.frame(true);
    VERIFY(detail.run.packet.stats.rejected==1 && !detail.run.packet.stats.triangles);
    Room glass;
    glass.draws[0].kind=5; glass.draws[0].alpha=.4f;
    glass.frame(false); glass.frame(true);
    VERIFY(glass.run.packet.stats.stationary==1 && !glass.run.protectedCells(1));
    glass.draws[0].alpha=.75f;
    glass.frame(true);
    VERIFY(glass.run.packet.stats.rejected==1 && glass.run.protectedCells(1)>0);
    VERIFY(glass.run.protectedCells(1)<4608 && !glass.run.packet.stats.triangles);
    Room duplicate;
    duplicate.frame(false);
    duplicate.scene.aglobset[0].pglobset=std::make_shared<GLOBSET>();
    duplicate.model()[3].x=.3f;
    duplicate.frame(true);
    VERIFY(duplicate.run.packet.stats.rejected==1 && !duplicate.run.packet.stats.rigid);
    std::puts("skin, removal, changed topology, near clip, glass and recycled ID: protected");
}
void materialFootprints() {
    Room r;
    SAA saa{};
    auto& mesh=r.asset->aglob[0];
    mesh.asubglob[0].psaa=&saa;
    mesh.sRadius=1000.f; // eye inside a large map batch
    r.frame(false);
    saa.du=7;
    r.frame(true);
    const auto& p=r.run.packet;
    VERIFY(p.stats.paired && p.stats.stationary==1 && p.stats.material==1 && p.stats.precise==1);
    VERIFY(p.stats.surfaceCells>0 && p.stats.surfaceCells<4608 && !p.stats.triangles);
    VERIFY(!r.run.protectedCells(1) && !r.run.protectedCells(2));
    unsigned marked=0;
    for(unsigned i=0;i<4608;++i) {
        const auto word=uint32_t(p.grid.data[192+i/96][(i/24)%4]);
        const bool uploaded=(word&(1u<<(i%24)))!=0;
        VERIFY(uploaded==bool(p.surface.words[i/32]&(1u<<(i%32))));
        marked+=uploaded;
    }
    VERIFY(marked==p.stats.surfaceCells);
    r.model()[3].x=.3f; // texture animation plus real motion must still reject
    r.frame(true);
    VERIFY(r.run.packet.stats.rejected==1 && !r.run.packet.stats.triangles);
    VERIFY(r.run.protectedCells(1)>0 && r.run.protectedCells(1)<4608);
    VERIFY(r.run.protectedCells(2)>0 && r.run.protectedCells(2)<4608);
    Room near;
    near.draws[0].kind=12;
    near.asset->aglob[0].sRadius=1000.f;
    near.asset->aglob[0].avtx[2].pos.z=-6.f; // behind the eye
    near.frame(false); near.frame(true);
    VERIFY(near.run.protectedCells(1)>0 && near.run.protectedCells(1)<4608);
    near.model()[3].z=-10.f;
    near.frame(true);
    VERIFY(near.run.protectedCells(1)==0 && near.run.protectedCells(2)>0);
    Room motion;
    motion.asset->aglob[0].sRadius=1000.f;
    motion.frame(false); motion.model()[3].x=.4f; motion.frame(true);
    VERIFY(motion.run.packet.stats.rigid==1);
    VERIFY(motion.run.protectedCells(3)>0 && motion.run.protectedCells(3)<4608);
    std::puts("UV animation, clipped particle and real rigid motion preserve the surrounding image");
}
void limits() {
    Room r(33);
    r.frame(false);
    for(size_t i=0;i<33;++i) r.model(i)[3].x=.2f;
    r.frame(true);
    VERIFY(r.run.packet.stats.rigid==32 && r.run.packet.stats.overflow==1);
    VERIFY(r.run.packet.grid.tiles[4*16+8].x==0xffffffffu && r.masked(1,{.5f,.5f}));
    r.draws.push_back(r.draws.front());
    r.frame(true);
    VERIFY(r.run.packet.stats.discard && !r.run.packet.stats.paired);
    r.draws.pop_back();
    r.frame(true);
    VERIFY(!r.run.packet.stats.paired);
    r.frame(false);
    VERIFY(!r.run.packet.stats.paired);
    r.run.arm(); // deliberately abandoned frame
    r.frame(true);
    VERIFY(!r.run.packet.stats.paired);
    r.run.prepare(false,true);
    VERIFY(!r.run.past.valid && !r.run.packet.stats.paired);
    std::puts("32+1, ambiguous instance, cut, abandoned and disabled frames: protected");
}
}
int main() try { displacement(); masks(); materialFootprints(); limits(); return 0; }
catch(const std::exception& e) { std::fprintf(stderr,"motion check failed: %s\n",e.what()); return 1; }
