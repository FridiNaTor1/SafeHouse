#pragma once

#include "glob.h"
#include "shd.h"
#include "regionids.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

// The post effect needs the actual water footprint, including translucent
// surfaces that only write colour and the stacked lock levels in Holland.
// Capture only the world triangles submitted this frame. Keep no scene pointers.
namespace slyforge::packs::water {

// A curved fountain jet is a single stream, even at its apex. A mixed
// draw can also contain a basin, so classify its triangles in world space.
enum class Flow { Flat, Mixed, Stream };
struct Material { int shader, texture, bitmap; Flow flow=Flow::Flat; };
// Verified USA disc triples. Each second bitmap is the adjacent, smaller mip.
// Several effect textures also appear on solid objects, tar and fog.
inline constexpr Material ids[] = {
    // v_canal
    {150970,150971,150972}, {150974,150971,150972}, {150975,150971,150972},
    {150976,150971,150972}, {150977,150971,150972}, {150978,150971,150972},
    {150979,150971,150972}, {150980,150971,150972}, {151315,150971,150972},
    {151345,150971,150972}, {151364,150971,150972},
    // v_ext
    {160937,160938,160939}, {160933,160934,160935}, {160849,160850,160851},
    {161135,96715,96716}, {161137,96715,96716}, {161332,96715,96716},
    {161563,96715,96716}, {161136,48274,48275}, {161331,48274,48275},
    {161562,48274,48275}, {162112,48274,48275}, {161564,2017,2018},
    {161333,2017,2018}, {161565,48348,48349,Flow::Mixed},
    {162113,145810,145811,Flow::Stream}, {162117,145810,145811,Flow::Stream},
    // v_gauntlet
    {145884,96715,96716}, {146490,96715,96716},
    {145883,48274,48275}, {145943,48274,48275}, {146488,48274,48275},
    {146489,48274,48275}, {146299,48274,48275,Flow::Mixed},
    {145885,2017,2018}, {145808,2017,2018},
    // o_ext
    {135924,39608,135925}, {136137,39608,135925}, {136133,136134,136135},
    {136138,136134,136135}, {135927,135928,135929,Flow::Mixed},
    // o_quarry
    {125681,96715,96716}, {125683,48274,48275},
    // o_arena
    {128551,128552,128553}, {128555,128556,128557},
    // h_ext
    {116016,116017,116018}, {116020,116017,116018}, {116261,116017,116018},
    // h_hangar_c
    {101924,101925,101926},
    // h_sewer
    {100009,100010,100011,Flow::Mixed}, {100027,100028,100029}, {100031,100032,100033},
    // h_dogfight
    {96713,2017,2018}, {96718,48274,48275},
    // c_ext
    {90932,90933,90934},
    // p_ext
    {65729,57373,65730},
    // p_at_sea
    {57372,57373,57374}, {57622,47904,57623}, {57390,57391,57392},
    {57394,57391,57392},
    // p_island_map
    {47903,47904,47905},
    // p_dive
    {54844,47904,47905},
    // m_ext
    // Only the falling sheets. Dry surfaces also use texture 38766.
    {38784,38766,38767,Flow::Stream}, {38777,38778,38779,Flow::Stream},
    {38889,38890,38891}, {38870,21427,21428},
    // m_underwater
    {28489,28490,28491},
    // m_gauntlet
    {21417,21418,21419}, {21426,21427,21428},
};

// The draw record indexes the position channels already staged for glob.vert.
// The view lives only for this call. UV-only animation never moves a surface.
struct Warp {
    const glm::vec4* state = nullptr;
    const glm::mat4* matrix = nullptr;
    unsigned count = 0;
    static Warp drawn(glm::uvec4 rec, size_t vertices, const std::vector<glm::vec4>& state,
                      const std::vector<glm::mat4>& matrices) {
        const unsigned count=rec.w&255u;
        if (!(rec.w&0x100u) || !rec.x || !count || count>4 || rec.y!=vertices ||
            rec.x-1u>state.size() || vertices>(state.size()-(rec.x-1u))/count ||
            rec.z>matrices.size() || count>matrices.size()-rec.z) return {};
        return {state.data()+(rec.x-1u),matrices.data()+rec.z,count};
    }
};

class Mask {
    std::array<Material, std::size(ids)> materials{};
    int regionKey = -1;
    struct Point { float x,y,z; };
    static_assert(std::endian::native == std::endian::little);
    static_assert(sizeof(float) == sizeof(uint32_t));

    void raster(const glm::vec4& a, const glm::vec4& b, const glm::vec4& c, bool solid, bool cull, bool stream) {
        const auto project = [&](const glm::vec4& v) {
            const float r = 1.f/v.w;
            return Point{(.5f*v.x*r+.5f)*width-.5f, (.5f*v.y*r+.5f)*height-.5f, v.z*r};
        };
        const Point p=project(a), q=project(b), r=project(c);
        const float ax=q.x-p.x, ay=q.y-p.y, bx=r.x-p.x, by=r.y-p.y;
        const float det=ax*by-bx*ay;
        if (!(std::abs(det)>.001f) || (cull && det<0.f)) return;
        const int x0=int(std::ceil(std::max(0.f,std::min({p.x,q.x,r.x}))));
        const int x1=int(std::floor(std::min(float(width-1),std::max({p.x,q.x,r.x}))));
        const int y0=int(std::ceil(std::max(0.f,std::min({p.y,q.y,r.y}))));
        const int y1=int(std::floor(std::min(float(height-1),std::max({p.y,q.y,r.y}))));
        if (x1<x0 || y1<y0) return;
        const float ux=by/det, uy=-bx/det, vx=-ay/det, vy=ax/det;
        const float dz1=q.z-p.z, dz2=r.z-p.z;
        for (int y=y0; y<=y1; ++y) {
            float u=(x0-p.x)*ux+(y-p.y)*uy, v=(x0-p.x)*vx+(y-p.y)*vy;
            uint32_t* row=used ? pixels.data()+size_t(y)*width : nullptr;
            for (int x=x0; x<=x1; ++x,u+=ux,v+=vx) {
                if (u<-.00001f || v<-.00001f || u+v>1.00001f) continue;
                const float z=p.z+dz1*u+dz2*v;
                if (!(z>0.f && z<=1.f)) continue;
                // A clipped triangle may have a bounding box but miss all pixel centres.
                // Keep fallback coverage available until a real sample is written.
                if (!row) {
                    pixels.assign(size_t(width)*height,0);
                    row=pixels.data()+size_t(y)*width;
                    used=true;
                }
                // Reversed depth. Positive floats have the same ordering
                // as their unsigned bits. Depth in (0,1] leaves bits 31 and
                // 30 free for colour-only water and the stream projection.
                const uint32_t bits=std::bit_cast<uint32_t>(z);
                const uint32_t previous=row[x]&0x3fffffffu;
                if (bits>previous || (solid && bits==previous))
                    row[x]=bits | (solid ? 0u : 0x80000000u) | (stream ? 0x40000000u : 0u);
            }
        }
    }

    void triangle(glm::vec4 a, glm::vec4 b, glm::vec4 c, bool solid, bool cull, bool stream) {
        // Homogeneous clipping is essential when the camera crosses a large
        // sea tile. Projecting a vertex behind the camera flips the triangle.
        const auto plane=[](const glm::vec4& v,int i) {
            switch(i) {
            case 0:return v.w-v.z;
            case 1:return v.z;
            case 2:return v.w+v.x;
            case 3:return v.w-v.x;
            case 4:return v.w+v.y;
            default:return v.w-v.y;
            }
        };
        glm::vec4 tmp[2][12];
        int n=3;
        auto* src=tmp[0]; auto* dst=tmp[1];
        src[0]=a; src[1]=b; src[2]=c;
        for(int i=0;i<6;++i) {
            int m=0;
            auto prev=src[n-1];
            float dp=plane(prev,i);
            for(int j=0;j<n;++j) {
                const auto cur=src[j];
                const float dc=plane(cur,i);
                if ((dc>=0.f)!=(dp>=0.f)) dst[m++]=prev+(cur-prev)*(dp/(dp-dc));
                if (dc>=0.f) dst[m++]=cur;
                prev=cur;
                dp=dc;
            }
            if (m<3) return;
            n=m;
            std::swap(src,dst);
        }
        for(int i=2;i<n;++i)
            if (src[0].w>.0001f && src[i-1].w>.0001f && src[i].w>.0001f)
                raster(src[0],src[i-1],src[i],solid,cull,stream);
    }
public:
    bool used=false, active=false;
    int width=0, height=0, draws=0;
    std::vector<uint32_t> pixels;
    void begin(bool enabled,int w,int h) {
        used=false;
        draws=0;
        active=enabled && w>0 && h>0;
        if (!active) return;
        width=std::min(w,1280);
        height=std::min(h,720);
        const int local=sly3::OidFromUsa(150970);
        if (local!=regionKey) {
            regionKey=local;
            for(size_t i=0;i<materials.size();++i)
                materials[i]={sly3::OidFromUsa(ids[i].shader),sly3::OidFromUsa(ids[i].texture),sly3::OidFromUsa(ids[i].bitmap),ids[i].flow};
            std::sort(materials.begin(),materials.end(),[](auto a,auto b){return a.shader<b.shader;});
        }
    }
    const Material* find(const SHD* shd) const {
        if (!shd || shd->atex.empty()) return nullptr;
        const auto it=std::lower_bound(materials.begin(),materials.end(),shd->id,
            [](const Material& m,int id){return m.shader<id;});
        if(it==materials.end() || it->shader!=shd->id) return nullptr;
        const auto& tex=shd->atex.front();
        if(tex.oid!=it->texture || tex.apbmp.empty()) return nullptr;
        const BMP* image=tex.apbmp.front();
        return image && (image->id==it->bitmap || image->id==it->bitmap+1) ? &*it : nullptr;
    }
    void capture(const Material& material,const GLOB& mesh,const SUBGLOB& sub,const glm::mat4& model,
                 const glm::mat4& vp,const glm::vec3& eye,bool writesDepth,bool cull=false,Warp warp={}) {
        const size_t first=sub.firstIndex, count=sub.indexCount;
        if(first>mesh.aindex.size() || count>mesh.aindex.size()-first) return;
        ++draws;
        const auto point=[&](size_t i){
            auto p=glm::vec3(model*glm::vec4(mesh.avtx[i].pos,1.f));
            for(unsigned k=0;k<warp.count;++k)
                p+=glm::vec3(warp.matrix[k]*warp.state[size_t(k)*mesh.avtx.size()+i]);
            return p;
        };
        for(size_t i=first;i+2<first+count;i+=3) {
            const size_t ia=mesh.aindex[i],ib=mesh.aindex[i+1],ic=mesh.aindex[i+2];
            if (std::max({ia,ib,ic})>=mesh.avtx.size()) continue;
            const auto a=point(ia),b=point(ib),c=point(ic);
            const auto n=glm::cross(b-a,c-a);
            // Keep both sides of visible water. Use the same triangle on either
            // side of the waterline, rejecting degenerate and edge-on strips.
            if (!(glm::dot(n,n)>0.f && std::abs(glm::dot(eye-a,n))>0.f)) continue;
            const bool stream=material.flow==Flow::Stream ||
                (material.flow==Flow::Mixed && n.z*n.z < .6f*glm::dot(n,n));
            triangle(vp*glm::vec4(a,1.f),vp*glm::vec4(b,1.f),vp*glm::vec4(c,1.f),writesDepth,cull,stream);
        }
    }
};

inline thread_local Mask frame;
} // namespace slyforge::packs::water
