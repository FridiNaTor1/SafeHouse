#pragma once
#include "port_geometry.h"

namespace slyforge::commands::atlasApi::harbour {
// Each piece can reference the bound package kit. Slots left empty keep
// the original procedural layout and the local world's material choices.
class Waterfront {
    SCENEGLOBSET draw;
    HarbourArt art;
    glm::vec2 along, seaward;
    V centre;
    const GLOBSET& source;
    SHD* timber;
    SHD *window{}, *paving{}, *lower{};
    static constexpr unsigned sides=8;
    static uint32_t tint(uint32_t color,float weight) {
        uint32_t rgb=color&0xff000000u;
        for (int k=0;k<24;k+=8) rgb|=uint32_t(std::clamp(float(color>>k&255)*weight,0.f,255.f))<<k;
        return rgb;
    }
    SHD* lookup(unsigned id) const {
        if (!id) return nullptr;
        for (auto& g:source.aglob) for(auto& batch:g.asubglob) {
            auto* p=batch.pshd;
            if (p && unsigned(p->id)==id && p->shdk==SHDK2_Lit && !p->psaa && !batch.psaa &&
                p->atex.size()==1 && !(p->atex.front().grftex&3) && !p->atex.front().apbmp.empty()) return p;
        }
        return nullptr;
    }
    void piece(const sly::atlas::Piece& d,unsigned seed) {
        using namespace sly::atlas;
        const float angle=glm::radians(float(d.degrees));
        const V axis(along*std::cos(angle)+seaward*std::sin(angle),0);
        const V across(-along*std::sin(angle)+seaward*std::cos(angle),0);
        const V base(along*float(d.x)+seaward*float(d.y),float(d.base));
        const float a=d.width*.5f,b=d.depth*.5f,h=d.height;
        auto& g=draw.pglobset->aglob.emplace_back();
        g.rp3=2; g.rp=Rp2FromRp3(g.rp3); g.rtck=-1; g.uFog=1.f; g.sMRD=1e10f;
        g.fDraw=true; g.grfMesh=0x10; g.grfMesh3=0x80;
        if(art && art->entries[d.kind]) {
            g.posCenter=base+V(0,0,h*.5f);
            art->emit(d.kind,g,glm::mat3(-across*(2*b),axis*(2*a),V(0,0,h)),base);
            addPlacement(g);
            return;
        }
        auto* mat=lookup(d.material);
        const bool natural=d.kind==Rock || d.kind==Bank;
        if(!mat && !natural && (d.kind==Beam || d.kind==Crate || d.kind==Pile || d.kind==Beacon)) mat=timber;
        uint32_t bakeA{},bakeB{};
        float repeat{};
        // Match the source material's two lighting channels and texel density.
        // Ignore zero UV edges and thin triangles such as trim and decals.
        auto sample=[&](SHD* shader) {
            bakeA=bakeB=0;
            repeat=0;
            if(!shader || shader==timber) return;
            float best=0;
            for(const auto& part:source.aglob) for(const auto& sub:part.asubglob) {
                if(sub.pshd!=shader || sub.firstIndex+sub.indexCount>part.aindex.size()) continue;
                for(size_t n=0;n+2<sub.indexCount && n<144;n+=3) {
                    const auto* indices=part.aindex.data()+sub.firstIndex+n;
                    if(std::max({indices[0],indices[1],indices[2]})>=part.avtx.size()) continue;
                    const auto& p=part.avtx[indices[0]];
                    const auto& q=part.avtx[indices[1]];
                    const auto& r=part.avtx[indices[2]];
                    const float area=glm::length(glm::cross(q.pos-p.pos,r.pos-p.pos));
                    const auto u=q.uv-p.uv,v=r.uv-p.uv;
                    const float uvArea=std::abs(u.x*v.y-u.y*v.x);
                    if(area<=best || uvArea<.0001f) continue;
                    best=area;
                    bakeA=p.rgbaA;
                    bakeB=p.rgbaB;
                    repeat=std::sqrt(area/uvArea);
                }
                if(best>1000.f) return;
            }
        };
        auto material=[&](SHD* shader) {
            sample(shader);
            if(!g.asubglob.empty() && !g.asubglob.back().indexCount) g.asubglob.pop_back();
            auto& sub=g.asubglob.emplace_back();
            sub.pshd=shader ? shader : &vertexColor();
            sub.ivtxFirst=unsigned(g.avtx.size()); sub.firstIndex=unsigned(g.aindex.size());
        };
        material(mat);
        auto face=[&](V u,V v,V w,V x,uint32_t color,float tile=245.f) {
            if(repeat>0) tile=std::clamp(repeat,natural?465.f:235.f,natural?1350.f:970.f);
            V norm=glm::cross(v-u,x-u);
            if(glm::dot(norm,norm)<.00001f) norm=glm::cross(w-v,x-v);
            if(glm::dot(norm,norm)<.00001f) return;
            norm=glm::normalize(norm);
            const int z=std::abs(norm.z)>.65f?2:std::abs(norm.x)>std::abs(norm.y)?0:1;
            const auto idx=uint32_t(g.avtx.size());
            const float light=std::clamp(.85f+std::abs(norm.z)*.2f+.1f*norm.x+.06f*norm.y,.65f,1.12f);
            for (V local:{u,v,w,x}) {
                V q=base+axis*local.x+across*local.y+V(0,0,local.z);
                auto& vertex=g.avtx.emplace_back();
                vertex.pos=q;
                vertex.normal=axis*norm.x+across*norm.y+V(0.f,0.f,norm.z);
                vertex.uv=glm::vec2(local[z==0?1:0],-local[z==2?1:2])/tile;
                if(d.kind==Roof && norm.z>0.f && b>0.f)
                    vertex.uv.y=std::abs(local.y)*std::hypot(b,h)/(b*tile);
                float gradient=natural ? .63f+.37f*std::clamp(local.z/h,0.f,1.f) : 1.f;
                vertex.rgbaA=vertex.rgbaSrc=tint(bakeA?bakeA:color,light*gradient);
                vertex.rgbaB=tint(bakeA?bakeB:((color&0xffffff)|0x50000000u),light*gradient);
            }
            g.aindex.insert(g.aindex.end(),{idx,idx+1,idx+2,idx,idx+2,idx+3});
            auto& sub=g.asubglob.back();
            sub.cvtx+=4; sub.indexCount+=6;
        };
        auto box=[&](float x,float y,float lo,float hi,uint32_t c,float dx=0.f,float dy=0.f) {
            const V p{dx-x,dy-y,lo},q{dx+x,dy-y,lo},r{dx+x,dy+y,lo},s{dx-x,dy+y,lo},t{0,0,hi-lo};
            face(p,q,q+t,p+t,c); face(q,r,r+t,q+t,c); face(r,s,s+t,r+t,c); face(s,p,p+t,s+t,c);
            face(p+t,q+t,r+t,s+t,tint(c,1.06f)); face(s,r,q,p,tint(c,.6f));
        };
        auto pole=[&](float size,float lo,float hi,uint32_t c){
            const auto pt=[&](int i,float z) {
                const float f=glm::radians(i*45.f);
                return V(a*size*std::cos(f),b*size*std::sin(f),z);
            };
            for(unsigned k=0;k<sides;++k){
                face(pt(k,lo),pt(k+1,lo),pt(k+1,hi),pt(k,hi),c,155);
                face(pt(k,hi),pt(k+1,hi),{0,0,hi},{0,0,hi},tint(c,1.12f));
                face(pt(k+1,lo),pt(k,lo),{0,0,lo},{0,0,lo},tint(c,.6f));
            }
        };
        const auto stone=mat?0x80697071u:0x80363335u;
        const auto wood=mat?0x8056606eu:0x80213447u;
        const auto iron=0x80201f1eu;
        if(natural) {
            // Keep the toe broad at the waterline. Each column follows one
            // ray so an irregular shoulder cannot fold across its neighbour.
            constexpr unsigned count=12;
            std::array<V,count> rows[4];
            std::array<float,count+1> arc{};
            const bool bank=d.kind==Bank;
            unsigned rng=seed*2654435761u;
            auto rand01=[&](){ rng=rng*1664525u+1013904223u; return (rng>>16)*(1.f/65536.f); };
            const float dip=glm::radians(360.f*rand01());
            const float water=std::clamp(-float(d.base)/h,0.f,.82f);
            for(unsigned i=0;i<count;++i) {
                const float theta=glm::radians(30.f*i+12.f*rand01()-6.f);
                glm::vec2 dir(std::cos(theta),std::sin(theta));
                dir/=std::max(std::abs(dir.x),std::abs(dir.y));
                dir*=glm::vec2(a,b);
                const float lean=.5f+.5f*std::cos(theta-dip);
                const float toe=1.f-(bank?.035f:.085f)*rand01();
                const float start=water+(1.f-water)*(.04f+.13f*rand01());
                const float crest=bank?1.f:water+(1.f-water)*(.64f+.24f*lean+.1f*rand01());
                const float shoulder=start+(crest-start)*(.43f+.31f*rand01());
                const float ledge=bank?.80f+.10f*rand01():.62f+.12f*lean+.14f*rand01();
                const float crown=bank?.70f+.06f*rand01():.27f+.21f*lean+.12f*rand01();
                rows[0][i]=V(dir,0);
                rows[1][i]=V(dir*toe,h*start);
                rows[2][i]=V(dir*ledge,h*shoulder);
                rows[3][i]=V(dir*crown,h*crest);
            }
            // Wrap a whole number of tiles around the shoulder, keeping
            // the same U on each ray even where the dominant axis changes.
            const float tile=repeat>0?std::clamp(repeat,465.f,1350.f):bank?430.f:550.f;
            for(unsigned i=0;i<count;++i)
                arc[i+1]=arc[i]+glm::length(glm::vec2(rows[2][(i+1)%count]-rows[2][i]));
            const float scale=std::max(1.f,std::round(arc.back()/tile))/arc.back();
            for(unsigned i=0;i<count;++i) {
                const unsigned j=(i+1)%count;
                for(int l=0;l<3;++l) {
                    const auto first=g.avtx.size();
                    face(rows[l][i],rows[l][j],rows[l+1][j],rows[l+1][i],stone,tile);
                    if(g.avtx.size()!=first+4) continue;
                    for(unsigned k=0;k<4;++k) {
                        auto& uv=g.avtx[first+k].uv;
                        const bool next=k==1 || k==2;
                        uv={arc[i+next]*scale,-rows[l+(k>=2)][next?j:i].z/tile};
                    }
                }
                // Flat bank centres support the quay. Rock crests dip to one side.
                const V peak(0,0,h);
                const auto first=g.avtx.size();
                face(rows[3][i],rows[3][j],peak,peak,stone,tile);
                if(g.avtx.size()==first+4) {
                    for(unsigned k=0;k<4;++k) {
                        const V p=k==0?rows[3][i]:k==1?rows[3][j]:peak;
                        g.avtx[first+k].uv=glm::vec2(p.x,-p.y)/tile;
                    }
                }
                face(rows[0][j],rows[0][i],{0,0,0},{0,0,0},stone,tile);
            }
        } else if(d.kind==Pile || d.kind==Mooring || d.kind==Beacon) {
            const bool lamp=d.kind==Beacon;
            const float f=lamp?.36f:d.kind==Pile?.92f:.63f;
            pole(f,0,lamp?.78f*h:.98f*h,wood);
            material(nullptr);
            pole(1.f,0,.1f*h,iron);
            if(lamp) {
                box(a,b,.72f*h,.78f*h,iron); box(.84f*a,.84f*b,.78f*h,.94f*h,0x8052beffu);
                for(float dx:{-.8f,.8f}) for(float dy:{-.8f,.8f}) box(a*.09f,b*.09f,.78f*h,.94f*h,iron,a*dx,b*dy);
                box(a,b,.94f*h,.97f*h,iron); box(a*.64f,b*.64f,.97f*h,h,iron);
            } else {
                pole(1.f,.82f*h,.88f*h,iron);
                pole(1.f,.96f*h,h,d.kind==Pile?0x80365060u:iron);
            }
        } else if (d.kind==Roof) {
            const V p{-a,-b,0},q{a,-b,0},r{a,b,0},s{-a,b,0},t{a,0,h},u{-a,0,h};
            const auto c=mat?0x80546270u:0x80223052u;
            face(p,q,t,u,c); face(t,r,s,u,c); face(q,r,t,t,c); face(s,p,u,u,c); face(s,r,q,p,c);
        } else if (d.kind==Crate) {
            box(.94f*a,.94f*b,.04f*h,.96f*h,wood);
            material(nullptr);
            for (float dx:{-.92f,.92f}) for(float dy:{-.92f,.92f})
                box(a*.08f,b*.08f,0,h,0x80283c51u,a*dx,b*dy);
            box(a,b,0,h*.1f,0x8022354fu); box(a,b,h*.9f,h,0x80273951u);
        } else if (d.kind==Quay) {
            const float top=std::min(h*.15f,25.f);
            box(.98f*a,.98f*b,0,h-top,stone);
            if (paving) material(paving);
            box(a,b,h-top,h,tint(stone,1.13f));
            material(nullptr);
            box(.994f*a,.994f*b,h-top-7.f,h-top,0x80201b17u);
        } else if(d.kind==Wall && h>248.f && std::max(a,b)>105.f) {
            const float foot=std::clamp(115.f-d.base,0.f,.44f*h);
            if (lower && foot>0.f) {
                material(lower);
                box(a,b,0,foot,stone);
                material(mat);
            }
            box(a,b,lower ? foot : 0.f,h,stone);
            // Set each window into a dark reveal. A projecting sill,
            // lintel and eaves keep the silhouette legible from the sea.
            material(nullptr);
            const uint32_t beam=0x80221b18u, trim=0x8035332fu;
            box(a+13,b+13,h-23,h-9,beam);
            box(a+17,b+17,h-9,h,trim);
            if (foot>1.f) box(a+8,b+8,foot,foot+18,trim);
            const int floors=std::clamp(int((h-foot)/315.f+.25f),1,6);
            const float storey=(h-foot)/floors;
            const float wh=std::min(window?192.f:150.f,.57f*storey);
            std::vector<std::array<V,4>> glass;
            for (int side=0;side<4;++side) {
                const float along=side%2?b:a, out=side%2?a:b;
                if (along<108.f) continue;
                const int cols=std::clamp(int(along*2/260.f+.3f),1,6);
                const float ww=std::min(window?94.f:104.f,.91f*along/cols);
                const V tangent=side==0?V(1,0,0):side==1?V(0,1,0):side==2?V(-1,0,0):V(0,-1,0);
                const V n(tangent.y,-tangent.x,0.f);
                auto frame=[&](float x,float z,float width,float depth,float height,uint32_t color){
                    const V p=tangent*x+n*(out+depth);
                    box((side%2)?depth+.5f:width,(side%2)?width:depth+.5f,z,z+height,color,p.x,p.y);
                };
                for(int r=0;r<floors;++r) {
                    const float z=foot+(r+.51f)*storey-wh*.5f;
                    if(r) frame(0,foot+r*storey,along+1,4,9,beam);
                    for(int col=0;col<cols;++col){
                        const float x=-along+along*(2*col+1)/cols;
                        const float span=ww*.5f;
                        frame(x,z-5,span+9,3,wh+12,beam);
                        frame(x,z-14,span+17,12,12,trim);
                        frame(x,z+wh+5,span+12,7,9,beam);
                        if(window) {
                            const V p=n*(out+7.5f)+tangent*x+V(0,0,z);
                            const V dx=tangent*span, dz(0,0,wh);
                            glass.push_back({p-dx,p+dx,p+dx+dz,p-dx+dz});
                        } else {
                            const auto light=(seed+side+col*13+r*7)%7;
                            frame(x,z+6,span-5,4,wh-12,light<2?0x805799b3u:0x80332416u);
                            frame(x,z,4,6,wh,beam);
                            frame(x,z+wh*.63f,span,6,6,beam);
                        }
                    }
                }
            }
            if (!glass.empty()) {
                material(window);
                for(const auto& v:glass){
                    face(v[0],v[1],v[2],v[3],stone);
                    auto* q=&g.avtx[g.avtx.size()-4];
                    q[0].uv={0,1};q[1].uv={1,1};q[2].uv={1,0};q[3].uv={0,0};
                }
            }
        } else box(a,b,0,h,d.kind==Beam?wood:stone);
        g.posCenter=base+V(0,0,h*.5f);
        g.sRadius=glm::length(V(a+28.f,b+28.f,h*.5f));
        addPlacement(g);
    }
    void addPlacement(const GLOB& g) {
        draw.pglobset->sRadius=std::max(draw.pglobset->sRadius,glm::length(g.posCenter)+g.sRadius);
        auto& m=draw.amatGlob.emplace_back(1.f);
        m[3]=glm::vec4(centre,1.f);
        draw.afVisible.push_back(1);
        draw.apglInst.push_back(nullptr);
    }
public:
    Waterfront(V origin,glm::vec2 out,const GLOBSET& set,SHD* wood,const HarbourArt& models):
        art(models),along(-out.y,out.x),seaward(out),centre(origin),source(set),timber(wood){}
    SCENEGLOBSET build(const sly::atlas::Harbour& plan) {
        window=lookup(plan.windows); paving=lookup(plan.paving); lower=lookup(plan.groundFloor);
        draw.pglobset=std::make_shared<GLOBSET>();
        draw.pglobset->aglob.reserve(plan.count);
        for(unsigned j=0;j<plan.count;++j) piece(plan.pieces[j],j+129u);
        draw.fTransform=draw.fBounds=true; draw.posBounds=centre;
        draw.sBoundsRadius=draw.pglobset->sRadius;
        return std::move(draw);
    }
};
}
