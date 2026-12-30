#pragma once
#include "world_tile.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace slyforge::commands::atlasApi {
// Rasterize the waterline once when the tile streams in. A long hull needs
// more than a centre ray, particularly when turning across a narrow quay.
class Clearance {
    // The outermost surveyed cliff is 745 m from its dock. Reserve space
    // for the bow, rotation and a safe open-water margin on all four sides.
    static constexpr int side = 832;
    static constexpr float cell = 2.f;
    std::vector<unsigned char> blocked;
    std::vector<unsigned char> distance;
    glm::vec2 corner{};

    void put(glm::vec3 a,glm::vec3 b,glm::vec3 c) {
        auto lo=glm::min(a,glm::min(b,c)), hi=glm::max(a,glm::max(b,c));
        // Tall invisible boundary curtains enclose some of the land maps.
        if (hi.z < 65.f || lo.z > 2050.f || hi.z > 17000.f) return;
        // A broad flat ocean or invisible perimeter is not a building.
        if (hi.z-lo.z<5.f && (hi.x-lo.x)*(hi.y-lo.y)>250000000.f) return;
        const glm::vec2 v[]={(glm::vec2(a)*.01f-corner)/cell,
                             (glm::vec2(b)*.01f-corner)/cell,
                             (glm::vec2(c)*.01f-corner)/cell};
        for (auto q:v) if (!(std::abs(q.x)<1e6f && std::abs(q.y)<1e6f)) return;
        int y0=std::max(0,int(std::floor(std::min({v[0].y,v[1].y,v[2].y}))));
        int y1=std::min(side-1,int(std::floor(std::max({v[0].y,v[1].y,v[2].y}))));
        for (int y=y0; y<=y1; ++y) {
            float left=float(side),right=-1.f;
            for (int i=0;i<3;++i) {
                auto p=v[i],q=v[(i+1)%3];
                if (q.y<p.y) std::swap(p,q);
                if (p.y>y+1 || q.y<y) continue;
                float d=q.y-p.y;
                float u=d>1e-6f?std::max(0.f,(y-p.y)/d):0.f;
                float w=d>1e-6f?std::min(1.f,(y+1-p.y)/d):1.f;
                float x=p.x+(q.x-p.x)*u, z=p.x+(q.x-p.x)*w;
                left=std::min(left,std::min(x,z)); right=std::max(right,std::max(x,z));
            }
            int begin=std::max(0,int(std::floor(left))), end=std::min(side-1,int(std::floor(right)));
            if (begin<=end) std::fill_n(blocked.data()+side*y+begin,end-begin+1,1);
        }
    }
public:
    void bake(const WorldTile& tile,const DockPlacement& placement) {
        corner=glm::vec2(placement.x,placement.y)-.5f*side*cell;
        blocked.assign(side*side,0);
        tile.visitFaces([](void* self,glm::vec3 a,glm::vec3 b,glm::vec3 c) {
            static_cast<Clearance*>(self)->put(a,b,c);
        },this);
    }
    // Conservative distance to the nearest blocked cell. Two passes at
    // stream-in give all patrols constant-time lookahead, including turns.
    void preparePatrols() {
        distance.resize(blocked.size());
        for (int i=0;i<side*side;++i) {
            int d=255;
            if (blocked[i]) d=0;
            else {
                if (i%side) d=std::min(d,1+distance[i-1]);
                if (i>=side) {
                    d=std::min(d,1+distance[i-side]);
                    if (i%side) d=std::min(d,1+distance[i-side-1]);
                    if (i%side!=side-1) d=std::min(d,1+distance[i-side+1]);
                }
            }
            distance[i]=static_cast<unsigned char>(d);
        }
        for (int i=side*side-1;i>=0;--i) {
            int d=distance[i];
            if (i%side!=side-1) d=std::min(d,1+distance[i+1]);
            if (i<side*(side-1)) {
                d=std::min(d,1+distance[i+side]);
                if (i%side) d=std::min(d,1+distance[i+side-1]);
                if (i%side!=side-1) d=std::min(d,1+distance[i+side+1]);
            }
            distance[i]=static_cast<unsigned char>(d);
        }
    }
    float patrolRoom(glm::vec2 p) const {
        const auto v=(p-corner)/cell;
        if (distance.empty() || !(v.x>=0 && v.y>=0 && v.x<side && v.y<side)) return 500.f;
        return cell*(int(distance[int(v.y)*side+int(v.x)])-1);
    }
    void clear() {
        std::vector<unsigned char>().swap(blocked);
        std::vector<unsigned char>().swap(distance);
    }
    // Return the penetration score and an outward normal at the nearest
    // occupied cells. The caller only limits motion deeper into obstacles.
    float hull(glm::vec2 p,glm::vec2 forward,glm::vec2& push) const {
        if (blocked.empty()) return 0.f;
        float worst=0;
        for (int i=-2; i<=2; ++i) {
            const auto v=(p+forward*(float(i)*7.f)-corner)/cell;
            if (!(v.x>=-5 && v.y>=-5 && v.x<side+5 && v.y<side+5)) continue;
            const float r=std::abs(i)==2?3.f:3.75f;
            for (int y=std::max(0,int(v.y)-4);y<=std::min(side-1,int(v.y)+4);++y)
                for (int x=std::max(0,int(v.x)-4);x<=std::min(side-1,int(v.x)+4);++x) {
                    if (!blocked[y*side+x]) continue;
                    auto offset=v-glm::vec2(x+.5f,y+.5f);
                    float d2=glm::dot(offset,offset);
                    if (d2>=r*r) continue;
                    float dist=std::sqrt(d2);
                    if (r-dist>worst) {
                        worst=r-dist;
                        push=offset/std::max(.01f,dist);
                    }
                }
        }
        return worst*cell;
    }

    // Sample bow and stern throughout a turn. Limiting centre displacement
    // alone misses the outside of a fast turn next to a quay.
    float sweep(glm::vec2 p,glm::vec2 bow,glm::vec2 step,float turn,glm::vec2& normal) const {
        if (blocked.empty()) return 0.f;
        const glm::vec2 sideAxis(-bow.y,bow.x);
        const float span=glm::length(step)+14.f*std::abs(turn);
        if (!std::isfinite(span) || span>128.f) { normal={}; return 1.f; }
        const int steps=std::max(1,int(std::ceil(span)));
        float previous=hull(p,bow,normal);
        for (int j=1;j<=steps;++j) {
            const float u=float(j)/steps;
            const auto face=bow*std::cos(turn*u)+sideAxis*std::sin(turn*u);
            const float hit=hull(p+step*u,face,normal);
            if (hit>0.f && hit+1e-4f>=previous) return hit;
            previous=hit;
        }
        return 0.f;
    }
};
}
