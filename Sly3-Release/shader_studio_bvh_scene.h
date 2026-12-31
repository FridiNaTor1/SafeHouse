#pragma once
#include "shader_studio_bvh.h"
#include "scene.h"

#include <map>
#include <set>
#include <utility>

namespace slyforge::packs::bvh {

// Read after UpdateSceneFromSw/ApplyDrawPass, before RenderScene builds
// camera-dependent records. Placement includes world-space bone palettes.
// Never resurrect an inactive ALO's previous placement. No ALO, scene,
// shader or texture pointer is retained across frames.
class SceneCache {
    struct Batch {
        const SCENEGLOBSET* entry;
        const GLOB* mesh;
        size_t index;
        float nearDistance;
    };
    struct Tint { V rgb{1}, additive{1}; unsigned minAlpha=128; };
    struct Sample {
        std::weak_ptr<const std::vector<uint8_t>> pixels;
        std::weak_ptr<const std::vector<uint32_t>> palette;
        Tint tint;
    };
    std::map<std::pair<int,int>,Sample> textures;
    std::vector<uint8_t> decoded;
    std::set<int> materials;

    // Use the engine's own active source frame and CLUT. Off-screen colour
    // is an approximation from the mean source texture and vertex bake.
    // A cutout cannot safely be treated as an opaque occluder. Reject the
    // whole batch rather than casting a solid shadow through its holes.
    Tint tintOf(const SUBGLOB& sub,int pass) {
        const SHD* sh=sub.pshd;
        if (sh->atex.empty()) return {};
        const auto sel=TexselFromShd(sh,sub.psaa ? sub.psaa->iframe:0,pass);
        const auto* bmp=sel.pbmp;
        if (!bmp || !bmp->pab || !bmp->dx || !bmp->dy ||
            uint64_t(bmp->dx)*bmp->dy>1024*1024) return {V(0),V(0),0};
        const auto palette=sel.pclut ? sel.pclut->pargba:nullptr;
        const auto key=std::make_pair(bmp->id,sel.pclut ? sel.pclut->id:-1);
        auto it=textures.find(key);
        if (it!=textures.end() && it->second.pixels.lock()==bmp->pab &&
            it->second.palette.lock()==palette) return it->second.tint;
        std::string reason;
        if (!FDecodeTexture(bmp,sel.pclut,decoded,reason)) return {V(0),V(0),0};
        glm::uvec3 sum(0);
        uint64_t blend[3]{};
        unsigned minAlpha=255;
        for (size_t i=0;i<decoded.size();i+=4) {
            const unsigned a=decoded[i+3];
            minAlpha=std::min(minAlpha,a);
            sum+=glm::uvec3(decoded[i],decoded[i+1],decoded[i+2]);
            // Alpha in the additive CLUT masks colour, not geometry.
            for (int j=0;j<3;++j) blend[j]+=decoded[i+j]*std::min(a,128u);
        }
        const float area=255.f*float(bmp->dx)*float(bmp->dy);
        Tint tint{V(sum)/area,V(float(blend[0]),float(blend[1]),float(blend[2]))/(128.f*area),minAlpha};
        if (textures.size()>=4096) textures.clear();
        textures[key]={bmp->pab,palette,tint};
        return tint;
    }

    // Follow the renderer's volume channels without its per-sphere frustum
    // and distance fades. Only loaded tree records belong to the snapshot.
    static void channelsOf(const GLOBSET& gs,unsigned mask,std::vector<uint8_t>& active) {
        active.assign(gs.aglob.size(),gs.asphereset.empty() ? 1u:0u);
        if (gs.asphereset.empty()) return;
        std::vector<uint8_t> seen(gs.asphereset.size());
        std::vector<size_t> pending{0};
        seen[0]=1;
        while (!pending.empty()) {
            const size_t i=pending.back(); pending.pop_back();
            for (const auto& s:gs.asphereset[i]) {
                if (!(s.mask&mask)) continue;
                if (s.kind==0 && size_t(s.iglob)<active.size()) active[size_t(s.iglob)]=1;
                if (s.kind==1 && size_t(s.iset)<seen.size() && !seen[size_t(s.iset)]) {
                    seen[size_t(s.iset)]=1;
                    pending.push_back(size_t(s.iset));
                }
            }
        }
    }

    void consider(std::vector<Batch>& batches,const SCENEGLOBSET& e,size_t i,V centre) {
        const auto& groups=e.pglobset->aglob;
        const auto& g=groups[i];
        if (i<e.afVisible.size() ? !e.afVisible[i]:g.fHidden) { ++stats.hidden; return; }
        const size_t id=(!g.pgl && g.iglobTemplate>=0) ? size_t(g.iglobTemplate):i;
        if (id>=groups.size() || i>=e.amatGlob.size()) { ++stats.invalid; return; }
        const auto& mesh=groups[id];
        const int kind=g.rp & 31;
        // Only plain and lit opaque world strips. No sky, foreground, cel
        // borders, decals, alpha phases, history/trail or camera billboards.
        const bool bones=i<e.aamatBone.size() && !e.aamatBone[i].empty();
        if (kind!=3 && kind!=4) { ++stats.kinds; ++stats.unsupported; return; }
        if (mesh.meshk!=MESHK_Strips || mesh.aindex.empty()) {
            ++stats.strips; ++stats.unsupported; return;
        }
        // FBillboardMatrix reads the placed group's signed mode. -1 is
        // ordinary geometry. A live palette replaces REC_MODEL in glob.vert.
        if (!bones && g.rtck>=0 && g.rtck<=3) {
            ++stats.billboards; ++stats.unsupported; return;
        }
        if (mesh.fHistoryWorld || (mesh.grfMesh&8) || (mesh.pwrbg && mesh.pwrbg->fDpos)) {
            ++stats.deform; ++stats.unsupported; return;
        }
        if (!bones && (!g.abone.empty() || !mesh.abone.empty())) { ++stats.missingPose; return; }
        const auto& m=e.amatGlob[i];
        V p=g.fSphere ? g.posSphere:V(m*glm::vec4(g.posCenter,1));
        float r=g.fSphere ? g.sRadiusSphere : g.sRadius*
            std::max({glm::length(V(m[0])),glm::length(V(m[1])),glm::length(V(m[2]))});
        if (bones && e.fBounds) { p=e.posBounds; r=e.sBoundsRadius; }
        const float d=glm::length(p-centre)-r;
        if (!std::isfinite(d)) { ++stats.invalid; return; }
        if (!bones && r>0 && d>Reach+250.f) { ++stats.distant; return; }
        batches.push_back({&e,&mesh,i,std::max(0.f,d)});
    }

    static V rgb(uint32_t c) { return V(c&255u,(c>>8)&255u,(c>>16)&255u)/128.f; }

    // Match caneDecode in shader_studio_glsl.h at 8-bit SDR precision.
    static V linear(V v) {
        static const auto lut=[] {
            std::array<float,256> table{};
            for (unsigned i=0;i<table.size();++i) {
                const float f=float(i)/255.f;
                table[i]=f<=.04045f ? f/12.92f:std::pow((f+.055f)/1.055f,2.4f);
            }
            return table;
        }();
        const auto i=glm::uvec3(glm::clamp(v,V(0),V(1))*255.f+.5f);
        return V(lut[i.x],lut[i.y],lut[i.z]);
    }

    void append(const Batch& batch,V centre) {
        const auto& e=*batch.entry;
        const auto& mesh=*batch.mesh;
        const auto& m=e.amatGlob[batch.index];
        const auto* bones=batch.index<e.aamatBone.size() && !e.aamatBone[batch.index].empty()
            ? &e.aamatBone[batch.index] : nullptr;
        glm::mat3 normal(0.f);
        if (!bones && std::abs(glm::determinant(glm::mat3(m)))>1e-10f)
            normal=glm::transpose(glm::inverse(glm::mat3(m)));
        for (const auto& sub:mesh.asubglob) {
            const size_t first=sub.firstIndex, count=sub.indexCount;
            if (first>mesh.aindex.size() || count>mesh.aindex.size()-first || count%3) {
                ++stats.invalid; continue;
            }
            const auto* sh=sub.pshd;
            if (!sh || (sh->shdk!=SHDK2_Plain && sh->shdk!=SHDK2_Lit) || (sh->grfshd&1)) {
                ++stats.shaders; ++stats.unsupported; continue;
            }
            if (tree.triangles.size()==MaxTriangles) { stats.overflow+=unsigned(count/3); continue; }
            // BuildShdPasses: lit A uses CLUT 1, additive B uses CLUT 0.
            // Plain has only A. Only the depth-writing pass masks coverage.
            const bool twoPass=sh->shdk==SHDK2_Lit;
            const auto tex=tintOf(sub,twoPass ? 1:0);
            if (tex.minAlpha<126) { ++stats.cutout; continue; }
            const auto additive=twoPass ? tintOf(sub,0).additive:V(0);
            const bool emitter=twoPass && sh->unSelfIllum && sh->unSelfIllum<=32767;
            const auto start=tree.triangles.size();
            for (size_t k=first;k<first+count;k+=3) {
                if (tree.triangles.size()==MaxTriangles) {
                    stats.overflow+=unsigned((first+count-k)/3);
                    break;
                }
                Triangle tri;
                tri.object=e.oid; tri.material=sh->id; tri.skinned=bones!=nullptr;
                V lit(0), base(0);
                bool valid=true;
                for (int j=0;j<3;++j) {
                    const auto idx=mesh.aindex[k+j];
                    if (idx>=mesh.avtx.size()) { ++stats.invalid; valid=false; break; }
                    const auto& v=mesh.avtx[idx];
                    if ((v.rgbaA>>24)*tex.minAlpha<126u*128u) { ++stats.cutout; valid=false; break; }
                    // glob.vert: weights are raw bytes / 255. Bone matrices
                    // already map to world space, never apply m a second time.
                    if (bones) {
                        V p(0), n(0); unsigned weight=0;
                        for (int w=0;w<4;++w) if (v.aw[w]) {
                            const auto& bone=(*bones)[std::min<size_t>(v.abone[w],bones->size()-1)];
                            const float a=v.aw[w]/255.f;
                            weight+=v.aw[w];
                            p+=a*V(bone*glm::vec4(v.pos,1));
                            n+=a*(glm::mat3(bone)*v.normal);
                        }
                        if (!weight) { ++stats.missingPose; valid=false; break; }
                        tri.p[j]=p; tri.n[j]=n;
                    } else {
                        tri.p[j]=V(m*glm::vec4(v.pos,1)); tri.n[j]=normal*v.normal;
                    }
                    lit+=rgb(v.rgbaA)*tex.rgb;
                    if (twoPass) lit+=rgb(v.rgbaB)*additive*std::min(1.f,(v.rgbaB>>24)/128.f);
                    // The native base colour is source x material / 256,
                    // or / 512 in the forward pass with double light range.
                    if (emitter) base+=rgb(v.rgbaSrc)*rgb(sh->argba[0])*.5f;
                }
                if (!valid) continue;
                Box bounds;
                for (V p:tri.p) bounds.add(p);
                if (glm::distance(glm::clamp(centre,bounds.lo,bounds.hi),centre)>Reach+250.f) {
                    ++stats.distant; continue;
                }
                tri.colour=linear(lit/3.f);
                // SHD+0x14 affects midtones carried by B (light.cpp).
                // This is a radiance proxy, not a texture-brightness test.
                if (emitter)
                    tri.emission=linear(base*(additive/3.f))*(float(sh->unSelfIllum)/4096.f);
                tree.add(tri,stats);
            }
            if (tree.triangles.size()!=start) {
                ++stats.activeGroups;
                materials.insert(sh->id);
            }
        }
    }

    bool finish(const glm::mat4& vp,uint64_t serial,int mode) {
        stats.materialIds=unsigned(materials.size());
        for (const auto& t:tree.triangles) {
            unsigned outside=127;
            for (V v:t.p) {
                const glm::vec4 p=vp*glm::vec4(v,1);
                // Reversed Z, 0 <= z <= w. Only count a triangle when all
                // three vertices lie outside the same separating plane.
                outside&=unsigned(p.x < -p.w) | unsigned(p.x > p.w)<<1 |
                    unsigned(p.y < -p.w)<<2 | unsigned(p.y > p.w)<<3 |
                    unsigned(p.z<0)<<4 | unsigned(p.z>p.w)<<5 | unsigned(p.w<=0)<<6;
            }
            stats.skinned+=t.skinned;
            stats.offscreen+=outside!=0;
            stats.behind+=(outside&64)!=0;
            stats.offscreenSkinned+=t.skinned && outside!=0;
            stats.behindSkinned+=t.skinned && (outside&64)!=0;
        }
        if (!tree.build()) { atlas.invalidate(); return false; }
        return atlas.encode(tree,serial,mode,stats);
    }

public:
    Tree tree;
    Stats stats;
    Atlas atlas;

    bool capture(const SCENE& scene,const glm::mat4& vp,V eye,uint64_t serial,
                 unsigned channels=0xff) {
        stats={}; materials.clear();
        if (serial!=atlas.serial) textures.clear();
        tree.reset(eye);
        const float det=glm::determinant(vp);
        if (!finite3(eye) || peak(glm::abs(eye))>1.e6f || !std::isfinite(det) || det==0.f) {
            ++stats.invalid; atlas.invalidate(); return false;
        }
        std::vector<Batch> batches;
        std::vector<uint8_t> active;
        const V centre=glm::floor(eye/128.f+.5f)*128.f;
        for (const auto& e:scene.aglobset) {
            if (!e.fTransform || !e.pglobset || e.irtgt>=0 || e.fForeground ||
                !(e.gAlpha>=.99f)) { ++stats.hidden; continue; }
            channelsOf(*e.pglobset,channels,active);
            for (size_t i=0;i<active.size();++i) {
                if (active[i]) consider(batches,e,i,centre);
                else ++stats.hidden;
            }
        }
        // A camera rotation does not change this ordering. Favour nearby
        // groups on overflow and count the unrepresented triangle budget.
        std::stable_sort(batches.begin(),batches.end(),[](const Batch& a,const Batch& b) {
            return a.nearDistance<b.nearDistance;
        });
        for (const auto& batch:batches) append(batch,centre);
        return finish(vp,serial,0);
    }

    // Private authoring fixture. Camera at the origin looking along +Y.
    // The light, blocker and red card stay wholly behind it. Modes:
    // 1 open, 2 blocked, 3 move card, 4 emitter off, 5 move emitter.
    bool room(int mode) {
        tree.reset(V(0)); stats={}; materials.clear();
        if (mode<1 || mode>5) { atlas.invalidate(); return false; }
        auto panel=[&](int id,V p,V a,V b,V colour,V glow=V(0)) {
            Triangle t;
            t.material=t.object=id; t.colour=colour; t.emission=glow;
            t.p[0]=p-a-b; t.p[1]=p+a-b; t.p[2]=p+a+b;
            tree.add(t,stats);
            t.p[1]=p+a+b; t.p[2]=p-a+b;
            tree.add(t,stats); materials.insert(id);
        };
        const V x(255,0,0), y(0,280,0), z(0,0,155);
        panel(1,{0,300,0},x,z,V(.62f));       // neutral test wall
        panel(2,{0,-260,0},x,z,V(.055f));
        panel(3,{-255,20,0},y,z,V(.08f));
        panel(4,{255,20,0},y,z,V(.08f));
        panel(5,{0,20,-155},x,y,V(.10f));
        panel(6,{0,20,155},x,y,V(.10f));
        panel(7,{mode==5 ? 105.f:-105.f,-210,65},{59,0,0},{0,0,58},V(0),
              mode==4 ? V(0):V(14,7,2));
        if (mode==2) panel(8,{-105,-185,65},{82,0,0},{0,0,73},V(0));
        panel(9,{mode==3 ? -89.f:89.f,-150,-68},{51,0,0},{0,0,56},{.95f,.032f,.018f});
        glm::mat4 vp(0);
        vp[0][0]=1.f/.75f; vp[2][1]=1.f/.42f; vp[3][2]=1.f; vp[1][3]=1.f;
        return finish(vp,0,mode);
    }
};
} // namespace slyforge::packs::bvh
