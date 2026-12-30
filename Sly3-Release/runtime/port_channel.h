#pragma once
#include "../scene.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace slyforge::commands::atlasApi::harbour {
// A harbour entrance cut in the *copy* of the static backdrop. Original
// geometry/physics stays intact under the playable quay and on either bank.
// Coordinates in the horizontal frame of the moored vessel, centimetres.
class Channel {
    glm::vec2 origin, out, along;
    float lip, level, halfWidth, distance;
    const sly::atlas::Harbour* plan;
    const sly::atlas::Passage* passage;
    bool editable(const SHD* shader) const {
        if(!shader || !shader->id) return false;
        if(passage) return unsigned(shader->id)==passage->seal || unsigned(shader->id)==passage->cliff;
        if(!plan) return false;
        for(auto id:plan->landscape) if(id==unsigned(shader->id)) return true;
        return false;
    }
    struct Point { VTXGLOB v; glm::vec3 q; };
    using Poly=std::array<Point,12>;
    static Point crossing(const Point& a,const Point& b,float t) {
        auto result=t<.5f ? a:b;
        result.q=glm::mix(a.q,b.q,t);
        result.v.pos=glm::mix(a.v.pos,b.v.pos,t);
        result.v.uv=glm::mix(a.v.uv,b.v.uv,t);
        const auto n=glm::mix(a.v.normal,b.v.normal,t);
        if (glm::dot(n,n)>.001f) result.v.normal=glm::normalize(n);
        return result;
    }
    glm::vec3 local(const glm::vec3& p) const {
        const auto d=glm::vec2(p)-origin;
        return {glm::dot(along,d),glm::dot(out,d),p.z-level};
    }
public:
    Channel(glm::vec3 centre,glm::vec2 outward,glm::vec3 quay,const sly::atlas::Harbour* layout,
            const sly::atlas::Passage* link=nullptr):
        origin(centre), out(outward), along(-outward.y,outward.x),
        lip(glm::dot(glm::vec2(quay)-origin,outward)+225.f), level(centre.z),
        halfWidth(3450),distance(37500),plan(layout && layout->halfWidth ? layout : nullptr),passage(link) {
        if(passage) {
            origin=glm::vec2(passage->mouthX,passage->mouthY);
            lip=passage->cutStart; distance=passage->cutEnd; halfWidth=passage->halfWidth;
            level=passage->quayZ;
        } else if(plan) { lip=plan->start; halfWidth=plan->halfWidth; distance=plan->length; }
    }
    unsigned cut(SCENEGLOBSET& draw,std::vector<uint8_t>* mask=nullptr) const {
        // No requested opening means the native shoreline stays intact.
        if (!plan && !passage) return 0;
        auto& gs=draw.pglobset->aglob;
        if (gs.size()!=draw.amatGlob.size() || gs.size()!=draw.afVisible.size()) return 0;
        std::vector<uint8_t> shared(gs.size(),0);
        for (auto& g:gs) if (size_t(g.iglobTemplate)<gs.size()) shared[g.iglobTemplate]=1;
        if(mask) mask->assign(gs.size(),0);
        unsigned changed=0;
        for(size_t j=0;j<gs.size();++j) {
            bool hide=false,modified=false;
            auto& g=gs[j];
            const size_t ref=g.iglobTemplate;
            if (draw.afVisible[j] || mask) {
                if (ref<gs.size() || shared[j]) {
                    // Instances share a mesh with buildings outside the entrance.
                    hide=modified=false;
                } else {
                    modified=trim(g,draw.amatGlob[j]);
                    hide=modified && g.aindex.empty();
                }
            }
            if (mask) {
                (*mask)[j]=modified;
                draw.afVisible[j]=modified && !hide;
            } else if (hide) draw.afVisible[j]=0;
            changed+=modified;
        }
        return changed;
    }
    // Clip only the channel between the native piers. Keep both sides of
    // every crossing triangle, interpolating the original material UVs.
    bool trim(GLOB& g,const glm::mat4& mat) const {
        if (g.meshk!=MESHK_Strips || !g.abone.empty() || g.pwrbg || g.fHistoryWorld ||
            g.iglobTemplate>=0 || g.avtx.empty() || g.aindex.empty()) return false;
        glm::vec2 low(1e8f),high(-1e8f);
        std::vector<glm::vec3> coords;
        coords.reserve(g.avtx.size());
        for (auto& vertex:g.avtx) {
            const auto v=local(glm::vec3(mat*glm::vec4(vertex.pos,1)));
            low=glm::min(low,glm::vec2(v)); high=glm::max(high,glm::vec2(v));
            coords.push_back(v);
        }
        if (low.x>halfWidth+600.f || high.x< -halfWidth-600.f || high.y<lip || low.y>distance) return false;
        if((plan || passage) && std::none_of(g.asubglob.begin(),g.asubglob.end(),
                [&](const auto& sub){return editable(sub.pshd);})) return false;
        // The source is normally seen from inland. Its new banks and
        // cut ends can also be seen from outside the island.
        g.grfMesh|=0x10; g.grfMesh3|=0x80;
        const auto inverse=glm::inverse(mat);
        if (!std::isfinite(inverse[2].z)) return false;
        std::vector<VTXGLOB> vertices;
        std::vector<uint32_t> indices;
        auto batches=g.asubglob;
        bool changed=false;
        for(auto& batch:batches) {
            const size_t first=batch.firstIndex,last=first+batch.indexCount;
            if (last>g.aindex.size() || batch.indexCount%3) return false;
            batch.ivtxFirst=uint32_t(vertices.size()); batch.firstIndex=uint32_t(indices.size());
            for(size_t j=first;j<last;j+=3) {
                Poly inside, next, outside;
                size_t n=3;
                for(size_t k=0;k<3;++k) {
                    auto index=g.aindex[j+k];
                    if (index>=g.avtx.size()) return false;
                    inside[k]={g.avtx[index],coords[index]};
                }
                bool cut=editable(batch.pshd);
                if (passage && batch.pshd) {
                    // The tunnel sides and its end cap share one material.
                    // Only the cap has all three corners baked fully black.
                    const auto id=unsigned(batch.pshd->id);
                    if (id==passage->seal) for (size_t k=0;k<3;++k)
                        if (inside[k].v.rgbaA & 0x00ffffffu) cut=false;
                    if (!cut && (id==passage->seal || id==passage->stone)) {
                        for (size_t k=0;k<3;++k) {
                            auto& v=inside[k].v;
                            const auto& q=inside[k].q;
                            if (q.y<0 || q.y>distance || std::abs(q.x)>halfWidth+30.f ||
                                q.z< -25.f || q.z>passage->height+30.f) continue;
                            const float a=glm::smoothstep(0.f,distance*.79f,q.y);
                            auto light=[&](uint32_t color){
                                uint32_t result=color & 0xff000000u;
                                for (int c=0;c<3;++c) {
                                    const unsigned original=(color>>(8*c))&255u;
                                    result|=std::max(original,unsigned((52+13*c)*a))<<(8*c);
                                }
                                return result;
                            };
                            v.rgbaA=light(v.rgbaA); v.rgbaSrc=light(v.rgbaSrc); v.rgbaB=light(v.rgbaB);
                        }
                    }
                }
                if(!cut) {
                    const auto p=uint32_t(vertices.size());
                    for(size_t k=0;k<3;++k) vertices.push_back(inside[k].v);
                    indices.insert(indices.end(),{p,p+1,p+2});
                    continue;
                }
                auto emit=[&](size_t m){
                    if (m<3) return;
                    const auto p=uint32_t(vertices.size());
                    for (size_t z=0;z<m;++z) vertices.push_back(outside[z].v);
                    for (uint32_t z=2;z<m;++z) indices.insert(indices.end(),{p,p+z-1,p+z});
                };
                for(int face=0;face<(passage?6:4) && n>=3;++face) {
                    const auto side=[&](glm::vec3 q) {
                        switch(face) {
                            case 0: return q.y-lip;
                            case 1: return halfWidth+q.x;
                            case 2: return halfWidth-q.x;
                            case 4: return q.z+15.f;
                            case 5: return float(passage->height)-q.z;
                            default:return distance-q.y;
                        }
                    };
                    size_t m=0,r=0;
                    for(size_t k=0;k<n;++k) {
                        auto& a=inside[k]; auto& b=inside[(k+1)%n];
                        const float da=side(a.q),db=side(b.q);
                        if(da>=0)next[r++]=a;
                        if(da<=0)outside[m++]=a;
                        if ((da<0 && db>0) || (da>0 && db<0)) {
                            outside[m++]=next[r++]=crossing(a,b,da/(da-db));
                        }
                    }
                    emit(m);
                    // Finish the exposed side of a cut terrain triangle
                    // with a continuous skirt down to the local waterline.
                    // Parallel faces, water sheets and overhead effects
                    // must not turn into tall curtains across the entry.
                    if (!passage && m>=3 && r>=3 && face<3 && batch.pshd && !batch.psaa &&
                        batch.pshd->shdk==SHDK2_Lit && !batch.pshd->psaa) {
                        for (size_t z=0;z<m;++z) {
                            const auto& a=outside[z];const auto& b=outside[(z+1)%m];
                            if(std::abs(side(a.q))>.2f || std::abs(side(b.q))>.2f ||
                               (face==0 && std::max(std::abs(a.q.x),std::abs(b.q.x))>3450.2f)) continue;
                            auto pa=glm::vec3(mat*glm::vec4(a.v.pos,1));
                            auto pb=glm::vec3(mat*glm::vec4(b.v.pos,1));
                            float h1=pa.z-level,h2=pb.z-level;
                            if (std::min(h1,h2)<45.f || std::max(h1,h2)>(face==0?580.f:4200.f)) continue;
                            const float len=glm::length(glm::vec2(pb-pa));
                            if (len<2.f || len>12000.f) continue;
                            const uint32_t first=uint32_t(vertices.size());
                            auto bottom=[&](VTXGLOB v,float height){
                                v.pos-=glm::vec3(inverse[2])*(height+140.f);
                                v.uv.y+=(height+140.f)/320.f;
                                return v;
                            };
                            vertices.insert(vertices.end(),{a.v,b.v,bottom(b.v,h2),bottom(a.v,h1)});
                            indices.insert(indices.end(),{first,first+1,first+2,first,first+2,first+3});
                        }
                    }
                    std::copy_n(next.begin(),r,inside.begin()); n=r;
                }
                if(n>=3)changed=true;
                if(vertices.size()>200000) return false;
            }
            batch.cvtx=uint32_t(vertices.size())-batch.ivtxFirst;
            batch.indexCount=uint32_t(indices.size())-batch.firstIndex;
        }
        if(!changed) return false;
        g.asubglob=std::move(batches);
        g.aindex=std::move(indices);
        g.avtx=std::move(vertices);
        return true;
    }
};
}
