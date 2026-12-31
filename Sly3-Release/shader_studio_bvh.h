#pragma once

// Optional world-space software rays. The stream is independent of the draw
// list and never relies on frame-buffer readback. Distances are centimetres.
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace slyforge::packs::bvh {
using V = glm::vec3;
inline constexpr int Width = 1024, Height = 256;
inline constexpr unsigned MaxTriangles = 16384, LeafSize = 4;
inline constexpr float Step = .25f; // fixed world grid, even when the view changes
inline constexpr float Reach = 3000.f;
static_assert(4 * (2 * MaxTriangles / LeafSize - 1) + 8 * MaxTriangles <= Width * Height);

struct Stats {
    unsigned triangles{}, nodes{}, offscreen{}, behind{}, skinned{}, overflow{}, unsupported{}, emitters{};
    unsigned hidden{}, distant{}, invalid{}, cutout{}, outOfGrid{}, missingPose{};
    // Mutually exclusive first rejection per group or shader batch.
    unsigned kinds{}, strips{}, billboards{}, deform{}, shaders{};
    unsigned offscreenSkinned{}, behindSkinned{}, materialIds{}, activeGroups{};
};

inline bool finite3(const V& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline V unit(V v, V fallback = V(0)) {
    const float d = glm::dot(v,v);
    return d > 1e-14f && std::isfinite(d) ? v * (1.f / std::sqrt(d)) : fallback;
}
inline float peak(V v) { return std::max({v.x, v.y, v.z}); }

struct Triangle {
    V p[3]{}, n[3]{};
    V colour{0}, emission{0}; // linear baked colour proxy and radiance
    int object{}, material{};
    bool skinned{};
    V cross() const { return glm::cross(p[1]-p[0],p[2]-p[0]); }
};

struct Box {
    V lo{1e30f}, hi{-1e30f};
    void add(V p) { lo=glm::min(lo,p); hi=glm::max(hi,p); }
    bool intersects(V origin, V dir, float distance) const {
        float enter=0.f;
        for (int i=0; i!=3; ++i) {
            if (std::abs(dir[i])<1e-10f) {
                if (origin[i]<lo[i] || origin[i]>hi[i]) return false;
                continue;
            }
            const float a=(lo[i]-origin[i])/dir[i], b=(hi[i]-origin[i])/dir[i];
            enter=std::max(enter,std::min(a,b));
            distance=std::min(distance,std::max(a,b));
        }
        return enter<=distance;
    }
};

// Depth first. A box miss skips the entire subtree via end, no shader
// recursion or per-fragment stack. At most four triangles share one leaf.
struct Node : Box { unsigned end{}, first{}, count{}; };

struct Hit {
    bool found{}, incomplete{};
    unsigned index{}, visited{};
    float distance{};
    V normal{0};
};

struct Tree {
    std::vector<Triangle> triangles;
    std::vector<unsigned> order;
    std::vector<Node> nodes;
    V corner{0};

    void reset(V eye) {
        triangles.clear(); order.clear(); nodes.clear();
        // Keep quantisation still under camera motion. Reject, never clip,
        // geometry which would span more than the representable range.
        corner = glm::floor(eye/256.f)*256.f - V(32768.f*Step);
    }

    bool add(Triangle tri, Stats& stats) {
        if (!finite3(tri.colour) || !finite3(tri.emission)) { ++stats.invalid; return false; }
        for (auto& p:tri.p) {
            if (!finite3(p)) { ++stats.invalid; return false; }
            V q=glm::floor((p-corner)/Step+.5f);
            if (peak(q)>65534.f || peak(-q)>-1.f) { ++stats.outOfGrid; return false; }
            p=corner+Step*q;
        }
        const V normal=unit(tri.cross());
        if (normal==V(0)) { ++stats.invalid; return false; }
        for (auto& n:tri.n) n=unit(n,normal);
        if (triangles.size()>=MaxTriangles) { ++stats.overflow; return false; }
        triangles.push_back(tri);
        return true;
    }

    bool build() {
        order.resize(triangles.size());
        std::iota(order.begin(),order.end(),0u);
        nodes.clear();
        if (order.empty() || order.size()>MaxTriangles) return false;
        buildRange(0,unsigned(order.size()));
        return true;
    }

    // CPU reference and diagnostic ray. An exhausted walk is never treated
    // as a blocker-free shadow ray or a proven closest intersection.
    Hit trace(V origin, V dir, float distance, unsigned limit=8192) const {
        Hit result{};
        dir=unit(dir);
        if (!finite3(origin) || dir==V(0) || !(distance>0) || !std::isfinite(distance)) return result;
        result.distance=distance;
        for (unsigned i=0;i<nodes.size();) {
            if (result.visited>=limit) { result.found=false; result.incomplete=true; break; }
            ++result.visited;
            const auto& box=nodes[i];
            if (!box.intersects(origin,dir,result.distance)) { i=box.end; continue; }
            ++i;
            for (unsigned j=box.first;j<box.first+box.count;++j) {
                const auto& tri=triangles[order[j]];
                const V a=tri.p[1]-tri.p[0], b=tri.p[2]-tri.p[0];
                const V p=glm::cross(dir,b), r=origin-tri.p[0], q=glm::cross(r,a);
                const float det=glm::dot(a,p);
                if (std::abs(det)<1e-7f) continue;
                const float u=glm::dot(r,p)/det, v=glm::dot(dir,q)/det, d=glm::dot(b,q)/det;
                if (u<0 || v<0 || u+v>1 || !(d>.05f && d<result.distance)) continue;
                V n=unit((1-u-v)*tri.n[0]+u*tri.n[1]+v*tri.n[2],unit(tri.cross()));
                result.normal=glm::dot(dir,n)>0 ? -n:n;
                result.index=order[j]; result.distance=d; result.found=true;
            }
        }
        return result;
    }

private:
    void buildRange(unsigned first,unsigned count) {
        Node node;
        Box centres;
        for (unsigned k=first;k<first+count;++k) {
            const auto& t=triangles[order[k]];
            for (auto p:t.p) node.add(p);
            centres.add(t.p[0]+t.p[1]+t.p[2]);
        }
        node.lo-=V(Step); node.hi+=V(Step);
        const size_t id=nodes.size();
        nodes.emplace_back();
        if (count<=LeafSize) { node.first=first; node.count=count; }
        else {
            const V span=centres.hi-centres.lo;
            int axis=span.x>=span.y ? 0:1;
            if (span.z>span[axis]) axis=2;
            auto centre=[&](unsigned i) {
                const auto& t=triangles[i];
                return t.p[0][axis]+t.p[1][axis]+t.p[2][axis];
            };
            auto start=order.begin()+first;
            std::nth_element(start,start+count/2,start+count,[&](unsigned a,unsigned b) {
                const float x=centre(a), y=centre(b);
                return x<y || (x==y && a<b);
            });
            buildRange(first,count/2);
            buildRange(first+count/2,count-count/2);
        }
        node.end=unsigned(nodes.size());
        nodes[id]=node;
    }
};

// RGBA8 UNORM, NEAREST, no mipmaps. Each texel stores two little-endian
// uint16 values. Boxes cost 4 texels, triangles 8. Normals are octahedral.
// A full-resolution colour image is neither required nor copied.
struct Atlas {
    std::array<glm::vec4,8> params{};
    std::vector<uint8_t> bytes;
    size_t activeBytes{};
    bool changed{};
    uint64_t serial{};

    void invalidate() { bytes.clear(); activeBytes=0; changed=false; params.fill(glm::vec4(0)); }

    bool encode(const Tree& tree, uint64_t world, int fixture, Stats& stats) {
        const auto count=unsigned(tree.nodes.size());
        const auto size=unsigned(tree.triangles.size());
        if (!count || size>MaxTriangles || 4*count+8*size>Width*Height) {
            invalidate();
            return false;
        }
        stats.nodes=count; stats.triangles=size;
        std::array<glm::vec4,8> data;
        data.fill(glm::vec4(0));
        data[0]=glm::vec4(tree.corner,Step);
        data[1]=glm::vec4(count,size,fixture,Reach);
        data[7]=fixture ? glm::vec4(3.f,.84f,.045f,0.f):glm::vec4(.22f,.2f,.32f,0.f);
        changed=bytes.empty() || serial!=world || data[0]!=params[0] || data[1]!=params[1];
        serial=world;
        bytes.resize(Width*Height*4);
        size_t pos=0;
        auto put=[&](unsigned value) {
            const auto v=uint8_t(value);
            if (bytes[pos]!=v) { bytes[pos]=v; changed=true; }
            ++pos;
        };
        auto half=[&](unsigned value) { put(value); put(value>>8); };
        auto xyz=[&](V v) {
            for (int i=0;i<3;++i)
                half(unsigned(std::clamp(std::round((v[i]-tree.corner[i])/Step),0.f,65535.f)));
        };
        for (const auto& n:tree.nodes) {
            xyz(n.lo); xyz(n.hi); half(n.end);
            half(n.count ? (n.first<<2)|(n.count-1) : 0u);
        }
        auto unorm=[&](float v) { put(unsigned(std::clamp(v,0.f,1.f)*255.f+.5f)); };
        auto oct=[&](V n) {
            const V a=glm::abs(n);
            n/=a.x+a.y+a.z;
            if (n.z<0.f) {
                n=V((1.f-std::abs(n.y))*(n.x<0 ? -1.f:1.f),
                    (1.f-std::abs(n.x))*(n.y<0 ? -1.f:1.f),0.f);
            }
            unorm(n.x*.5f+.5f); unorm(n.y*.5f+.5f);
        };
        // Choose among the four strongest emitting triangles by area x
        // radiance. An unlisted emitter is still visible to a surface ray.
        for (unsigned j=0;j<size;++j) {
            const auto& t=tree.triangles[tree.order[j]];
            for (V p:t.p) xyz(p);
            for (V n:t.n) oct(n);
            for (int k=0;k<3;++k) unorm(std::sqrt(std::max(0.f,t.colour[k])));
            put(unsigned(t.material)&255u); // diagnostic tag, full ID stays on CPU
            for (int k=0;k<3;++k) unorm(std::sqrt(std::max(0.f,t.emission[k])/16.f));
            put(t.skinned ? 255u:0u);
            float flux=peak(t.emission);
            if (flux<=0.f) continue;
            ++stats.emitters;
            flux*=.5f*glm::length(t.cross());
            float address=float(j);
            for (int k=0;k<4;++k)
                if (flux>data[3][k]) {
                    std::swap(data[3][k],flux);
                    std::swap(data[2][k],address);
                }
        }
        data[4].x=float(std::min(stats.emitters,4u));
        for (int k=1;k<4;++k) data[3][k]+=data[3][k-1];
        if (data[3].w>0.f) data[3]/=data[3].w;
        if (pos<activeBytes) std::fill(bytes.begin()+pos,bytes.begin()+activeBytes,uint8_t(0));
        activeBytes=pos;
        params=data;
        return true;
    }
};
} // namespace slyforge::packs::bvh
