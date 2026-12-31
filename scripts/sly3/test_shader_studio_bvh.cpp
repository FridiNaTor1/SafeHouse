// Standalone C++17 regression. Run studio_bvh_decoder.py decoder.cpp and link
// the result with this file. No assets, device, world or profile are needed.
#include "../../Sly3-Release/shader_studio_bvh_scene.h"
#include <cstdio>
#include <cstdlib>

using namespace slyforge::packs::bvh;
#define CHECK(x) do { if (!(x)) { \
    std::fprintf(stderr,"BVH check failed on line %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)

namespace {
int object(const Tree& tree,Hit hit) {
    CHECK(hit.found && !hit.incomplete);
    return tree.triangles[hit.index].object;
}

void roomTest() {
    SceneCache cache;
    auto& t=cache.tree;
    const V centre(0,300,0);
    const V light(-105,-210,65), card(89,-150,-68);
    auto check=[&](int mode) {
        CHECK(cache.room(mode));
        CHECK(cache.stats.behind>=6 && cache.stats.offscreen>=14);
        CHECK(cache.stats.emitters==(mode==4 ? 0u:2u));
        CHECK(cache.atlas.changed);
        CHECK(cache.atlas.bytes.size()==Width*Height*4);
        const auto primary=t.trace(V(0),{0,1,0},600.f);
        CHECK(object(t,primary)==1 && primary.distance==300.f);
        CHECK(primary.normal==V(0,-1,0));
        CHECK(!t.trace(V(0),{0,1,0},290.f).found);
        CHECK(!t.trace(V(0),V(0),600.f).found);
        CHECK(t.trace(V(0),{0,1,0},600.f,1).incomplete);
        const V p=centre+primary.normal*.6f;
        const V source=mode==5 ? V(-light.x,light.y,light.z):light;
        auto hit=t.trace(p,source-p,800.f);
        CHECK(object(t,hit)==(mode==2 ? 8:7));
        const V energy=t.triangles[hit.index].emission;
        CHECK((peak(energy)>0.f)==(mode!=2 && mode!=4));
        // The entire rectangular emitter must be shadowed in mode 2.
        for (int x=-50;x<=50;x+=10) for (int z=-50;z<=50;z+=10) {
            const V shadow=source+V(x,0,z)-p;
            CHECK(t.trace(p,shadow,glm::length(shadow)-.1f).found==(mode==2));
        }
        // Mirror the card behind the camera through the wall. The eye ray
        // hits the wall first. Only the reflected ray can intersect the card.
        auto reflect=[&](float x) {
            V target(x,750,card.z);
            const auto eye=t.trace(V(0),target,1000.f);
            CHECK(object(t,eye)==1);
            const V q=eye.distance*unit(target)+.6f*eye.normal;
            return t.trace(q,glm::reflect(unit(target),eye.normal),900.f);
        };
        auto right=reflect(card.x), left=reflect(-card.x);
        CHECK((object(t,right)==9)==(mode!=3));
        CHECK((object(t,left)==9)==(mode==3));
        CHECK(t.triangles[mode==3 ? left.index:right.index].colour.r>.9f);
        std::printf("room %d: %u triangles, %u behind, shadow hit %d, emission %.2f %.2f %.2f, reflected IDs %d/%d\n",
            mode,cache.stats.triangles,cache.stats.behind,object(t,hit),energy.r,energy.g,energy.b,
            object(t,left),object(t,right));
    };
    check(1);
    const auto restored=cache.atlas.bytes;
    CHECK(cache.room(1) && !cache.atlas.changed);
    check(2); check(3); check(4); check(5); check(1);
    CHECK(restored==cache.atlas.bytes);
    CHECK(!cache.room(-1) && cache.atlas.bytes.empty());
}

glm::mat4 placement(V p) {
    glm::mat4 m(1);
    m[3]=glm::vec4(p,1);
    return m;
}

void sceneTest() {
    SCENE scene;
    SHD material;
    material.id=9001; material.shdk=SHDK2_Lit;
    material.unSelfIllum=4096; material.argba[0]=0x80808080;
    BMP bmp;
    bmp.id=100; bmp.dx=1; bmp.dy=1;
    bmp.pab=std::make_shared<std::vector<uint8_t>>(std::initializer_list<uint8_t>{255,128,64,128});
    material.atex.resize(1);
    material.atex.front().apbmp.push_back(&bmp);
    auto groups=std::make_shared<GLOBSET>();
    groups->aglob.resize(2);
    auto& mesh=groups->aglob[0];
    mesh.rp=3; mesh.rtck=-1;
    mesh.avtx.resize(3);
    mesh.avtx[0].pos={-25,0,-15}; mesh.avtx[1].pos={25,0,-15}; mesh.avtx[2].pos={0,0,25};
    for (auto& v:mesh.avtx) {
        v.normal=V(0,-1,0); v.aw[0]=128; v.aw[1]=127; v.abone[1]=1;
        v.rgbaA=0x80808080; v.rgbaSrc=0x80808080;
    }
    mesh.asubglob.resize(1);
    auto& sub=mesh.asubglob[0];
    sub.pshd=&material; sub.indexCount=3;
    mesh.aindex={0,1,2};
    groups->aglob[1].rp=4; groups->aglob[1].rtck=-1; groups->aglob[1].iglobTemplate=0;
    groups->asphereset.resize(1);
    for (int i=0;i<2;++i) {
        auto& sphere=groups->asphereset.front()[i];
        sphere.mask=uint8_t(i+1); sphere.kind=0; sphere.iglob=int16_t(i);
    }
    scene.aglobset.resize(1);
    auto& e=scene.aglobset.front();
    e.oid=52; e.pglobset=groups; e.fTransform=true;
    e.afVisible={1,1}; e.amatGlob={placement({0,110,0}),placement({0,500,0})};
    e.aamatBone.resize(2);
    e.aamatBone[1]={placement({0,-210,0}),placement({0,-230,0})};
    SceneCache c;
    glm::mat4 vp(0);
    vp[0][0]=1; vp[2][1]=1; vp[3][2]=1; vp[1][3]=1;
    auto snapshot=[&](unsigned serial=1,unsigned mask=3) { return c.capture(scene,vp,V(0),serial,mask); };
    for (int mode=0;mode<=3;++mode) {
        mesh.rtck=groups->aglob[1].rtck=int8_t(mode);
        CHECK(snapshot());
        CHECK(c.stats.billboards==1 && c.stats.unsupported==1);
        CHECK(c.stats.triangles==1 && c.stats.skinned==1);
    }
    mesh.rtck=groups->aglob[1].rtck=-1;
    CHECK(snapshot());
    CHECK(c.stats.triangles==2 && c.stats.behind==1 && c.stats.offscreenSkinned==1);
    CHECK(c.stats.materialIds==1 && c.stats.emitters==2);
    CHECK(c.tree.triangles[1].material==9001);
    CHECK(c.tree.triangles[1].emission.r>.21f && c.tree.triangles[1].emission.r<.22f);
    CHECK(c.tree.triangles[1].emission.g>.05f && c.tree.triangles[1].emission.g<.055f);
    CHECK(c.tree.trace(V(0),V(0,-1,0),1000.f).distance==220.f);
    CHECK(snapshot() && !c.atlas.changed);
    CHECK(snapshot(2) && c.atlas.changed);
    vp[1][3]=-1; // 180 degree turn does not remove previously visible geometry
    CHECK(snapshot(2) && !c.atlas.changed && c.stats.behind==1 && !c.stats.behindSkinned);
    for (auto& m:e.aamatBone[1]) m[3].x=110.f;
    CHECK(snapshot(2) && c.atlas.changed && !c.tree.trace(V(0),V(0,-1,0),1000.f).found);
    CHECK(snapshot(2,1) && c.stats.triangles==1 && !c.stats.skinned);
    CHECK(snapshot(2,2) && c.stats.triangles==1 && c.stats.skinned==1);
    // Distinct bone rotations catch the bind-pose and double-model errors.
    auto& joint=e.aamatBone[1][1];
    joint[0]={0,1,0,0}; joint[1]={-1,0,0,0};
    CHECK(snapshot(2,2) && c.stats.skinned==1);
    const auto& skin=c.tree.triangles.front();
    CHECK(glm::length(skin.n[0]-unit(V(127,-128,0)))<.0001f);
    CHECK(glm::length(skin.p[0]-V(97.5f,-232.5f,-15.f))<.26f);
    e.afVisible[1]=0;
    CHECK(!snapshot(2,2) && c.atlas.bytes.empty());
    e.fForeground=true;
    CHECK(!snapshot());
    e.fForeground=false;
    mesh.aindex[0]=4;
    CHECK(!snapshot() && c.stats.invalid==1);
    mesh.aindex[0]=0;
    // A red depth-writing palette plus a half-strength blue additive one.
    // Replacing a CLUT under the same ID must invalidate the cached tint.
    CLUT a,b;
    a.id=110; b.id=111; a.ccolor=b.ccolor=16;
    a.pargba=std::make_shared<std::vector<uint32_t>>(16,0x800000ffu);
    b.pargba=std::make_shared<std::vector<uint32_t>>(16,0x40ff0000u);
    bmp.psm=0x14;
    bmp.pab=std::make_shared<std::vector<uint8_t>>(1,0u);
    material.atex.front().apclut={&b,&a};
    for (auto& v:mesh.avtx) v.rgbaB=0x80808080;
    CHECK(snapshot() && c.stats.emitters==1);
    const auto mixed=c.tree.triangles.front();
    CHECK(mixed.colour.r==1 && mixed.colour.g==0 && mixed.colour.b>.21f && mixed.colour.b<.22f);
    CHECK(mixed.emission.r==0 && mixed.emission.b>.05f && mixed.emission.b<.055f);
    b.pargba=std::make_shared<std::vector<uint32_t>>(16,0x00ff0000u);
    CHECK(snapshot() && c.stats.emitters==0 && c.tree.triangles.front().colour==V(1,0,0));
    material.shdk=SHDK2_Plain;
    CHECK(!snapshot() && c.stats.cutout==1);
    b.pargba=std::make_shared<std::vector<uint32_t>>(16,0x80ff0000u);
    for (auto& v:mesh.avtx) v.rgbaA=0x80404040;
    CHECK(snapshot() && c.stats.emitters==0);
    const V plain=c.tree.triangles.front().colour;
    CHECK(plain.r==0 && plain.g==0 && plain.b>.21f && plain.b<.22f);
    bmp.psm=0;
    material.atex.front().apclut.clear();
    bmp.pab=std::make_shared<std::vector<uint8_t>>(4,0u);
    CHECK(!snapshot() && c.stats.cutout==1);
    CHECK(!c.capture(scene,glm::mat4(0),V(0),1) && c.stats.invalid==1);
    std::puts("SCENE: channel masks, template instance, weighted bones, live material, cutout, rotation, serial/reset PASS");
}

void boundsTest() {
    Tree t;
    t.reset(V(0));
    Stats stats;
    Triangle q;
    q.p[0]={-2,0,-1}; q.p[1]={2,0,-1}; q.p[2]={0,0,1};
    for (unsigned i=0;i<MaxTriangles;++i) {
        const float y=100.f+float(i/128)*6.f;
        const float x=-320.f+float(i%128)*5.f;
        Triangle tri=q;
        for (auto& p:tri.p) p+=V(x,y,0);
        CHECK(t.add(tri,stats));
    }
    CHECK(!t.add(q,stats) && stats.overflow==1);
    q.p[0].x=10000;
    CHECK(!t.add(q,stats) && stats.outOfGrid==1);
    q.p[0].x=std::numeric_limits<float>::quiet_NaN();
    CHECK(!t.add(q,stats) && stats.invalid==1);
    CHECK(t.build());
    CHECK(t.nodes.size()==8191 && t.nodes.front().end==8191);
    Atlas a;
    CHECK(a.encode(t,1,0,stats));
    auto word=[&](size_t k) { return unsigned(a.bytes[2*k])+256u*a.bytes[2*k+1]; };
    for (unsigned i=0;i<t.nodes.size();++i) {
        const auto& n=t.nodes[i];
        CHECK(word(i*8+6)==n.end && n.end<=t.nodes.size());
        CHECK((n.count>0)==(n.end==i+1));
        if (n.count) {
            CHECK(word(i*8+7)/4==n.first);
            CHECK(word(i*8+7)%4+1==n.count);
        }
    }
    for (int i=0;i<128;++i) {
        const V p(-320.f+i*5.f,0,0);
        const auto h=t.trace(p,{0,1,0},2000);
        CHECK(h.found && h.distance==100.f && h.index==unsigned(i));
    }
    std::puts("ATLAS: 16384 triangles, 8191 nodes, 128 nearest intersections, malformed data and overflow PASS");
}
}
int main() {
    roomTest();
    sceneTest();
    boundsTest();
}
