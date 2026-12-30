#pragma once
// Main camera only, after frustum/volume selection and before the GPU draws.
// The resolved target has depth, but no object ID. Store a bounded subset of
// the actual, unchanged rigid triangles, then require a unique depth match.
// Nothing in these snapshots keeps a scene, ALO or GPU resource alive.
#include "scene.h"
#include "shader_light_grid.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <memory>
#include <vector>

namespace slyforge::packs::motion {
using V=glm::vec3;
using H=glm::vec4;
using M=glm::mat4;
using Face=std::array<V,3>;
constexpr unsigned MaxDraws=8192, MaxLocal=16384, MaxFaces=32;
static_assert(lightgrid::Columns==16 && lightgrid::Rows==9 && 6*MaxFaces<=2*lightgrid::MaxLights);

struct Stats {
    unsigned stationary{},changed{},rigid{},triangles{},skinned{},rejected{},overflow{},revealed{};
    unsigned material{},surfaceCells{},precise{},broad{},eligible{};
    bool paired{},discard{};
};
struct Rect {
    glm::vec2 lo{1.e30f},hi{-1.e30f};
    bool visible() const { return lo.x<=hi.x && lo.y<=hi.y; }
    void add(glm::vec2 p) { lo=glm::min(lo,p); hi=glm::max(hi,p); }
    void expand(glm::vec2 margin) { lo=glm::max(lo-margin,glm::vec2(0)); hi=glm::min(hi+margin,glm::vec2(1)); }
};
inline bool finite(H p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.w);
}
inline Rect bounds(const M& vp,V c,float radius,glm::vec2 margin) {
    Rect box;
    if(!(radius>0.f) || !std::isfinite(radius)) return {{0,0},{1,1}};
    unsigned behind=0;
    for(int i=0;i<8;i++) {
        const V axis(i&1?1.f:-1.f,i&2?1.f:-1.f,i&4?1.f:-1.f);
        const H h=vp*H(c+axis*radius,1);
        if(!finite(h)) return {{0,0},{1,1}};
        if(h.w<=1e-5f) { ++behind; continue; }
        box.add(glm::vec2(h)*(.5f/h.w)+.5f);
    }
    if(behind==8) return {};
    if(behind) return {{0,0},{1,1}};
    box.expand(margin);
    return box;
}

// Reproject alone receives this copy of the light block. The ordinary grid,
// its layout and all other passes (including the denoisers) are untouched.
// X selects candidate faces. Y and Z protect current and previous uncertain
// pixels. W protects the covered and uncovered footprints of tracked movers
// wherever exact triangle reprojection was inconclusive. Each mask word is
// an 8 by 4 subdivision in the same UV orientation as caneTile.
// Store only the 128 x 36 cells touched by a visible part of a triangle.
// A map batch's coarse bounding sphere can easily contain the camera.
static_assert(MaxFaces==32 && 192+48<=2*lightgrid::MaxLights);
struct Footprint {
    std::array<uint32_t,lightgrid::TileCount> words{};
    void span(int y,int left,int right) {
        for(int x=left;x<=right;++x) words[(y/4)*16+x/8]|=1u<<((y%4)*8+x%8);
    }
    void box(Rect r) {
        if(!r.visible()) return;
        const auto cells=[](glm::vec2 p) {
            return glm::min(glm::ivec2(p*glm::vec2(128,36)),glm::ivec2(127,35));
        };
        const auto a=cells(r.lo),b=cells(r.hi);
        for(int y=a.y;y<=b.y;++y) span(y,a.x,b.x);
    }
    // Clip in homogeneous coordinates first. The reversed near plane is
    // z=w. A point behind the eye must not expand the mask to the viewport.
    bool triangle(const std::array<H,3>& face,glm::vec2 margin) {
        std::array<H,20> p,q;
        for(int i=0;i<3;i++) {
            if(!finite(face[i])) return false;
            p[i]=face[i];
        }
        const H planes[]={{0,0,-1,1},{0,0,1,0},{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1}};
        int n=3;
        for(const H& plane:planes) {
            int m=0;
            H a=p[n-1];
            float da=glm::dot(a,plane);
            for(int i=0;i<n;++i) {
                const H b=p[i];
                const float db=glm::dot(b,plane);
                if((da<0.f)!=(db<0.f)) q[m++]=a+(b-a)*(da/(da-db));
                if(db>=0.f) q[m++]=b;
                a=b; da=db;
            }
            if(m<3) return true;
            if(m>9) return false;
            n=m;
            std::copy_n(q.begin(),n,p.begin());
        }
        std::array<glm::vec2,12> v;
        const glm::vec2 scale(128,36),pad=margin*scale;
        float top=36,bottom=0;
        for(int i=0;i<n;++i) {
            if(!finite(p[i]) || p[i].w<=1.e-5f) return false;
            v[i]=glm::clamp(glm::vec2(p[i])*(.5f/p[i].w)+.5f,glm::vec2(0),glm::vec2(1))*scale;
            top=std::min(top,v[i].y); bottom=std::max(bottom,v[i].y);
        }
        for(int y=std::max(0,int(top-pad.y));y<=std::min(35,int(bottom+pad.y));++y) {
            const float lo=y-pad.y,hi=y+1.f+pad.y;
            float left=128,right=0;
            for(int i=0;i<n;++i) {
                auto a=v[i],b=v[(i+1)%n];
                if(a.y>b.y) std::swap(a,b);
                if(b.y<lo || a.y>hi) continue;
                float l=a.x,r=b.x;
                if(b.y-a.y>1.e-5f) {
                    const float slope=(b.x-a.x)/(b.y-a.y);
                    if(a.y<lo) l+=slope*(lo-a.y);
                    if(b.y>hi) r-=slope*(b.y-hi);
                }
                left=std::min(left,std::min(l,r)); right=std::max(right,std::max(l,r));
            }
            if(left<=right) span(y,std::max(0,int(left-pad.x)),std::min(127,int(right+pad.x)));
        }
        return true;
    }
};

// Non-owning views into the already populated, per-pass renderer buffers.
// Used during capture only. No extra update of a warp or gameplay object.
struct Warp { const H* state{}; const M* matrix{}; unsigned count{}; };
struct NoWarp { Warp operator()(const GLOB&) const { return {}; } };

struct Packet {
    lightgrid::Block grid{};
    Stats stats;
    Footprint surface;
    // Union the old and current material footprints in an unused part of
    // this pass's existing UBO. Store 24 bits per exactly representable float.
    void finishSurface() {
        for(unsigned i=0;i<grid.tiles.size();++i) {
            const unsigned v=surface.words[i];
            if(!v) continue;
            const unsigned offset=i*32;
            for(unsigned bit=0;bit<32;++bit) if(v&(1u<<bit)) {
                const unsigned k=offset+bit;
                auto& w=grid.data[192+k/96][(k/24)%4];
                w=float(uint32_t(w)|(1u<<(k%24)));
                ++stats.surfaceCells;
            }
        }
    }
    void mark(Rect r,unsigned lane,uint32_t bit=0) {
        if(!r.visible()) return;
        const int nx=lane?8:1,ny=lane?4:1;
        const glm::ivec2 dims(16*nx,9*ny);
        const auto cell=[&](glm::vec2 p) {
            return glm::clamp(glm::ivec2(p*glm::vec2(dims)),glm::ivec2(0),dims-1);
        };
        const auto a=cell(r.lo),b=cell(r.hi);
        for(int y=a.y;y<=b.y;++y) for(int x=a.x;x<=b.x;++x) {
            auto& out=grid.tiles[size_t(y/ny)*16+x/nx];
            out[lane]|=lane ? 1u<<((y%4)*8+x%8) : bit;
        }
    }
};

struct Group {
    size_t entry{},group{},offset{};
    int oid{};
    std::weak_ptr<const GLOBSET> owner;
    M model{1};
    Rect area;
    unsigned first{},count{};
    float alpha{};
    unsigned mask=UINT32_MAX;
    bool unsafe{},skinned{},animated{},material{},warp{};
    int kind{};
    bool operator<(const Group& b) const { return entry!=b.entry?entry<b.entry:group<b.group; }
};

// An additional mesh-pack LOD selection is not part of an ordinary DRAWREC.
// Reject it when a build provides this field. Do not depend on the mesh mod.
template<class T> auto hasLod(const T& g,int) -> decltype(bool(g.meshDetail)) { return bool(g.meshDetail); }
template<class T> bool hasLod(const T&,long) { return false; }

struct Snapshot {
    std::vector<Group> groups;
    std::vector<Face> local;
    M vp{1};
    glm::vec2 margin{0};
    bool valid{};
    void clear() { groups.clear(); local.clear(); coverage.clear(); work=0; valid=false; }

    // The mask is advisory for material-only animation and mandatory for
    // displaced geometry. Missing poses, index errors or budget overflow
    // retain the conservative original bounds. No partial masks are used.
    std::vector<Footprint> coverage;
    unsigned work{};
    template<class Draw,class WarpReader>
    void traceFootprint(const Draw& d,const GLOB& mesh,Group& g,WarpReader lookup) {
        if(mesh.meshk!=MESHK_Strips || hasLod(mesh,0) || mesh.aindex.empty() ||
           mesh.aindex.size()%3 || mesh.aindex.size()/3>MaxLocal-work || coverage.size()>=256) return;
        const auto* bones=d.pamatBone;
        if(g.skinned && (!bones || bones->empty())) return;
        const bool warp=g.warp;
        const auto live=warp ? lookup(mesh) : Warp{};
        if(warp && (!live.count || !live.state || !live.matrix)) return;
        Footprint image;
        work+=unsigned(mesh.aindex.size()/3);
        for(size_t i=0;i<mesh.aindex.size();i+=3) {
            std::array<H,3> face;
            for(size_t j=0;j<3;++j) {
                const size_t idx=mesh.aindex[i+j];
                if(idx>=mesh.avtx.size()) return;
                const auto& v=mesh.avtx[idx];
                const H p(v.pos,1);
                H world=g.model*p;
                if(bones) {
                    world=H(0);
                    for(unsigned k=0;k<4;++k) if(v.aw[k]) {
                        const auto& bone=(*bones)[std::min<size_t>(v.abone[k],bones->size()-1)];
                        world+=(v.aw[k]/255.f)*(bone*p);
                    }
                    if(!(world.w>0.f)) return;
                    world.w=1.f;
                }
                for(unsigned k=0;k<live.count;++k)
                    world+=H(V(live.matrix[k]*live.state[k*mesh.avtx.size()+idx]),0);
                face[j]=vp*world;
            }
            if(!image.triangle(face,margin)) return;
        }
        g.mask=unsigned(coverage.size());
        coverage.push_back(image);
    }
    void protect(Packet& packet,const Group& g,unsigned lane) const {
        const bool precise=g.mask<coverage.size();
        if(!precise && lane!=4) { packet.mark(g.area,lane); return; }
        Footprint fallback;
        if(!precise) fallback.box(g.area);
        const auto& fp=precise ? coverage[g.mask] : fallback;
        for(size_t i=0;i<fp.words.size();++i) {
            if(lane==4) packet.surface.words[i]|=fp.words[i];
            else packet.grid.tiles[i][lane]|=fp.words[i];
        }
    }

    // Remember local positions, rather than assuming that a stable address
    // implies a stable mesh. Alpha-cut holes still need the depth test in
    // the shader. Never use a draw whose base layer can blend or animate.
    void readFaces(Group& g,const GLOB& mesh) {
        if(mesh.meshk!=MESHK_Strips || mesh.aindex.empty() || mesh.aindex.size()%3 ||
           mesh.aindex.size()/3>MaxFaces || mesh.aindex.size()/3+local.size()>MaxLocal ||
           hasLod(mesh,0)) return;
        size_t end=0;
        for(const auto& sub:mesh.asubglob) {
            const auto* s=sub.pshd;
            if(!s || (s->shdk!=SHDK2_Plain && s->shdk!=SHDK2_Lit) ||
               (s->grfshd&9) || s->psaa || sub.psaa || sub.firstIndex!=end ||
               sub.indexCount>mesh.aindex.size()-end || sub.indexCount%3) return;
            end+=sub.indexCount;
        }
        if(end!=mesh.aindex.size()) return;
        g.first=unsigned(local.size());
        for(size_t k=0;k<end;k+=3) {
            Face face;
            for(int j=0;j<3;++j) {
                const auto idx=mesh.aindex[k+j];
                if(idx>=mesh.avtx.size() || (mesh.avtx[idx].rgbaA>>24)<126) {
                    local.resize(g.first); return;
                }
                face[j]=mesh.avtx[idx].pos;
            }
            local.push_back(face);
        }
        g.count=unsigned(local.size())-g.first;
    }

    template<class Draws,class WarpReader>
    void read(const SCENE& scene,const Draws& draws,const M& projection,int width,int height,WarpReader lookup) {
        clear();
        if(width<=0 || height<=0 || draws.size()>MaxDraws) return;
        vp=projection;
        margin={2.f/width,2.f/height};
        for(const auto& d:draws) {
            // Records for sky, cast shadow volumes, cel borders and screen
            // overlays do not identify their underlying depth-writing object.
            if(d.kind!=3 && d.kind!=4 && d.kind!=5 && d.kind!=6 && d.kind!=12) continue;
            if(!d.pmat || !d.pglob || !d.pglobGeom) return;
            const auto& mesh=*d.pglobGeom;
            const auto& placed=*d.pglob;
            Group g;
            g.model=*d.pmat;
            g.skinned=d.pamatBone || !mesh.abone.empty() || !placed.abone.empty();
            g.alpha=d.alpha;
            g.kind=d.kind;
            // SAA changes UV or the active frame. Only the WR position
            // channel changes geometry. A mere warp block is not motion.
            g.warp=mesh.pwrbg && mesh.pwrbg->pwr && mesh.pwrbg->fDpos && mesh.pwrbg->cmat>0;
            g.animated=g.skinned || d.kind==12 || mesh.fHistoryWorld || (mesh.grfMesh&8) || g.warp;
            g.material=(mesh.pwrbg && mesh.pwrbg->fDuv) || std::any_of(mesh.asubglob.begin(),mesh.asubglob.end(),[](const auto& sub) {
                    return sub.psaa || (sub.pshd && (sub.pshd->psaa || (sub.pshd->grfshd&8)));
                });
            g.unsafe=g.animated || g.material || mesh.pwrbg || (mesh.grfMesh&4) || !d.psgs || !d.psgs->pglobset || d.kind>4 ||
                !(d.alpha>=.999f) || (placed.rtck>=0 && placed.rtck<=3);
            if(d.psgs) {
                // In RenderPass every non-null psgs points into this scene.
                // Extra draws have no psgs and cannot claim this identity.
                const auto n=reinterpret_cast<uintptr_t>(d.psgs)-reinterpret_cast<uintptr_t>(scene.aglobset.data());
                g.entry=n/sizeof(SCENEGLOBSET);
                if(g.entry>=scene.aglobset.size() || &scene.aglobset[g.entry]!=d.psgs) return;
                g.group=d.iglob; g.oid=d.psgs->oid; g.offset=d.psgs->ib;
                g.owner=d.psgs->pglobset;
            } else { g.entry=SIZE_MAX; g.group=groups.size(); }
            if(g.skinned && d.psgs && d.psgs->fBounds && d.psgs->sBoundsRadius>0.f)
                g.area=bounds(vp,d.psgs->posBounds,d.psgs->sBoundsRadius,margin);
            else if(placed.sRadius>0.f)
                g.area=bounds(vp*g.model,placed.posCenter,placed.sRadius,margin);
            else if(placed.fSphere)
                g.area=bounds(vp*g.model,placed.posSphere,placed.sRadiusSphere,margin);
            else if(d.psgs && d.psgs->fBounds && d.psgs->sBoundsRadius>0.f)
                g.area=bounds(vp,d.psgs->posBounds,d.psgs->sBoundsRadius,margin);
            else g.area=bounds(vp*g.model,mesh.posCenter,mesh.sRadius,margin);
            if(!g.unsafe) readFaces(g,mesh);
            // Capture UV, skin and warp coverage now, before the next
            // frame can replace the source. Never access a previous pose.
            if(g.unsafe) traceFootprint(d,mesh,g,lookup);
            groups.push_back(g);
        }
        std::sort(groups.begin(),groups.end());
        for(size_t i=1;i<groups.size();++i)
            if(!(groups[i-1]<groups[i])) return;
        valid=true;
    }
};

// Preserve clip W for perspective-correct interpolation into the old camera.
// A missing/skipped draw or failed frame cannot become a motion baseline.
struct Tracker {
    Snapshot past,now;
    Packet packet;
    bool pending{};

    void reset() { pending=false; past.clear(); now.clear(); packet.stats={}; }
    void arm() {
        if(pending) reset(); // previous submit did not complete
        now.clear();
        pending=true;
    }
    template<class Draws,class WarpReader=NoWarp>
    void capture(const SCENE& scene,const Draws& draws,const M& vp,int w,int h,WarpReader lookup={}) noexcept {
        if(!pending) return;
        try { now.read(scene,draws,vp,w,h,lookup); }
        catch(...) { now.clear(); } // optional diagnostics must not abort RenderPass
    }

    bool sameShape(const Group& a,const Group& b) const {
        return a.count==b.count &&
            std::equal(now.local.begin()+a.first,now.local.begin()+a.first+a.count,past.local.begin()+b.first);
    }
    bool faces(const Group& a,const Group& b) {
        auto& stats=packet.stats;
        if(!a.count || !sameShape(a,b)) return false;
        if(a.count>MaxFaces-stats.triangles) { ++stats.overflow; return false; }
        std::array<Rect,MaxFaces> boxes,oldBoxes;
        // Stage a whole group before setting any bit. Never publish a partial
        // transform if a vertex is non-finite or crosses the near plane.
        for(unsigned k=0;k<a.count;++k) {
            for(unsigned j=0;j<3;++j) {
                const H p(now.local[a.first+k][j],1);
                const H c=now.vp*(a.model*p),q=past.vp*(b.model*p);
                if(!finite(c) || !finite(q) || !(c.w>1.e-5f && c.z>0.f && c.z<=c.w &&
                    q.w>1.e-5f && q.z>0.f && q.z<=q.w)) return false;
                const H screen(glm::vec2(c)*(.5f/c.w)+.5f,c.z/c.w,1.f/c.w);
                if(!finite(screen)) return false;
                boxes[k].add(glm::vec2(screen));
                oldBoxes[k].add(glm::vec2(q)*(.5f/q.w)+.5f);
                const auto base=(stats.triangles+k)*6;
                packet.grid.data[base+j]=screen;
                packet.grid.data[base+j+3]=q;
            }
        }
        for(unsigned k=0;k<a.count;++k) {
            boxes[k].expand(now.margin);
            packet.mark(boxes[k],0,1u<<stats.triangles++);
            oldBoxes[k].expand(past.margin);
            packet.mark(boxes[k],3);
            packet.mark(oldBoxes[k],3);
        }
        ++stats.rigid;
        return true;
    }

    // Only the final reconstruction reads these pairs. World tracing, air
    // and their independent downsampled histories use camera reprojection.
    void prepare(bool enabled,bool continuous,unsigned sequence=0) {
        packet.stats={};
        if(!enabled || !pending) { reset(); return; }
        auto& s=packet.stats;
        if(!now.valid) { s.discard=true; return; }
        if(!continuous || !past.valid) return;
        s.paired=true;
        packet.surface.words.fill(0);
        const auto* trace=std::getenv("SLYFORGE_MOTION_TRACE");
        unsigned budget=trace && trace[0]=='1' && !trace[1] && (sequence==1 || sequence%60==0)?48u:0u;
        auto observe=[&](const Group& g,const char* why) {
            if(!budget) return;
            --budget;
            unsigned cells=0;
            if(g.mask<now.coverage.size())
                for(auto bits:now.coverage[g.mask].words)
                    for(;bits;bits&=bits-1) ++cells;
            std::fprintf(stderr,
                "studio-motion: seq=%u oid=%d entry=%zu group=%zu kind=%d decision=%s "
                "skin=%u warp=%u uv=%u clipped=%u cells=%u faces=%u bounds=%.3f,%.3f,%.3f,%.3f\n",
                sequence,g.oid,g.entry,g.group,g.kind,why,unsigned(g.skinned),unsigned(g.warp),
                unsigned(g.material),unsigned(g.mask!=UINT32_MAX),cells,g.count,
                g.area.lo.x,g.area.lo.y,g.area.hi.x,g.area.hi.y);
        };
        packet.grid.header=H(0);
        packet.grid.data.fill(H(0));
        packet.grid.tiles.fill(glm::uvec4(0));
        size_t i=0,j=0;
        while(i<now.groups.size() || j<past.groups.size()) {
            if(i==now.groups.size() || (j<past.groups.size() && past.groups[j]<now.groups[i])) {
                past.protect(packet,past.groups[j++],2); ++s.revealed; continue;
            }
            const auto& a=now.groups[i++];
            if(a.skinned) ++s.skinned;
            if(a.count) ++s.eligible;
            if(a.unsafe) {
                if(a.mask!=UINT32_MAX) ++s.precise;
                else ++s.broad;
            }
            if(j==past.groups.size() || a<past.groups[j]) {
                observe(a,"new"); now.protect(packet,a,1); ++s.rejected; continue;
            }
            const auto& b=past.groups[j++];
            if(!a.animated && !b.animated && a.oid==b.oid && a.offset==b.offset &&
               !a.owner.expired() && !a.owner.owner_before(b.owner) && !b.owner.owner_before(a.owner)) {
                // Unchanged static glass still uses ordinary depth/colour
                // rejection. It must not turn its entire bounding box off.
                if(a.model==b.model && a.alpha==b.alpha && a.kind==b.kind &&
                   a.unsafe==b.unsafe && sameShape(a,b)) {
                    if(a.material || b.material) {
                        ++s.material;
                        observe(a,"colour");
                        now.protect(packet,a,4); past.protect(packet,b,4);
                    }
                    ++s.stationary;
                    continue;
                }
                ++s.changed;
                if(!a.unsafe && !b.unsafe && a.model!=b.model && a.kind==b.kind &&
                   a.alpha==b.alpha && faces(a,b)) { observe(a,"rigid"); continue; }
            }
            ++s.rejected;
            observe(a,"reject");
            now.protect(packet,a,1);
            past.protect(packet,b,2);
        }
        packet.finishSurface();
    }

    unsigned protectedCells(unsigned channel) const {
        if(!packet.stats.paired) return 0;
        unsigned n=0;
        for(const auto& t:packet.grid.tiles)
            for(auto mask=t[channel];mask;mask&=mask-1) ++n;
        return n;
    }

    void commit() {
        if(!pending) return;
        std::swap(past,now);
        pending=false;
    }
};
} // namespace slyforge::packs::motion
