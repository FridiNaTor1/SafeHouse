#include "animation_cook.h"
#include "command_session.h"
#include "../rigid_mod_model.h"

namespace slyforge::commands::animationApi {
namespace {
constexpr unsigned MaxBindings=8;
const auto nativeInverse=glm::inverse(sly3::kSlyFromGlb);

std::shared_ptr<const Rig> loaded(const Session& session, uint64_t asset) {
    const assetApi::Decoded* data;
    const sly::assets::Info* info;
    const assetApi::Bytes* bytes;
    if (session.assets.view(asset,data,info,bytes) && info->role==sly::assets::Model)
        return data->rig;
    return {};
}

template<class T> bool read(const void* in, uint32_t n, T& dst) {
    if (!in || n!=sizeof(T)) return false;
    std::memcpy(&dst,in,n);
    return true;
}
bool validName(const api::ByName& key) {
    const std::string_view text(key.name,sizeof key.name);
    const auto end=text.find('\0');
    return end!=text.npos && text.find_first_not_of('\0',end)==text.npos &&
           cooking::name(text.substr(0,end),sizeof key.name);
}
bool validFade(float seconds) { return seconds>=0 && seconds<=api::MaxBlendSeconds; }

glm::quat rotation(glm::vec4 v) { return {v.w,v.x,v.y,v.z}; }
void sample(const Track& t, float time, Local& out) {
    const auto hi=std::upper_bound(t.keys.begin(),t.keys.end(),time,
        [](float x,const Key& key){ return x<key.time; });
    const auto& a=hi==t.keys.begin() ? t.keys.front() : *(hi-1);
    const auto& b=hi==t.keys.end() ? a : *hi;
    const float alpha=(t.step || b.time==a.time) ? 0.f : (time-a.time)/(b.time-a.time);
    if (t.path==cgltf_animation_path_type_rotation)
        out.rotation=glm::normalize(glm::slerp(rotation(a.value),rotation(b.value),alpha));
    else if (t.path==cgltf_animation_path_type_translation)
        out.position=glm::vec3(glm::mix(a.value,b.value,alpha));
    else out.scale=glm::vec3(glm::mix(a.value,b.value,alpha));
}

bool compatible(const Rig& rig, const sly3::MODRIGIDMODEL& model) {
    if (!model.geometry || model.parts.empty()) return false;
    size_t meshes=0;
    for (auto i:rig.order) if (rig.nodes[i].primitives) ++meshes;
    if (meshes!=model.parts.size()) return false;
    std::array<bool,256> seen{};
    for (const auto& part:model.parts) {
        if (part.gltfNode>=rig.nodes.size() || seen[part.gltfNode] ||
            part.first>=part.end || part.end>model.geometry->aglob.size()) return false;
        seen[part.gltfNode]=true;
        const auto& n=rig.nodes[part.gltfNode];
        if (part.end-part.first!=n.primitives) return false;
        for (size_t p=part.first; p<part.end; ++p) {
            const auto& glob=model.geometry->aglob[p];
            if (glob.abone.size()!=n.joints.size() ||
                (!n.joints.empty() && glob.avtx.size()!=n.weights[p-part.first].size())) return false;
        }
    }
    return true;
}
} // namespace

unsigned boneCount(const std::shared_ptr<const Rig>& rig, unsigned node) {
    return rig && node<rig->nodes.size() ? unsigned(rig->nodes[node].joints.size()) : 0u;
}

void weight(const std::shared_ptr<const Rig>& rig, unsigned node, unsigned primitive, unsigned vertex, VTXGLOB& out) {
    if (!rig || node>=rig->nodes.size()) return;
    const auto& weights=rig->nodes[node].weights;
    if (primitive>=weights.size() || vertex>=weights[primitive].size()) return;
    const auto& w=weights[primitive][vertex];
    std::memcpy(out.abone,w.joints,sizeof w.joints);
    std::memcpy(out.aw,w.weights,sizeof w.weights);
}

struct Binding {
    uint64_t id{}, entity{}, asset{}, instance{}, firstJoint{};
    std::weak_ptr<sly3::MODRIGIDMODEL> mesh;
    std::shared_ptr<const Rig> rig;
    const Clip* clip{}; // points into the immutable resource owned above
    std::vector<Local> local, previous;
    std::vector<glm::mat4> global;
    float time{}, elapsed{}, fade{}, savedTime{}, savedElapsed{};
    bool driven{};

    bool live(const Session& s) const {
        return (s.rights&AnimationWrite) && s.scene.owns(entity) && s.scene.asset(entity)==asset &&
               loaded(s,asset)==rig && !mesh.expired() && mesh.lock()==s.scene.model(entity);
    }
    float blend() const { return fade>0 ? std::min(elapsed/fade,1.f) : 1.f; }
    float playhead(float seconds) const {
        return clip->info.loop ? std::fmod(seconds,clip->info.seconds) : std::min(seconds,clip->info.seconds);
    }
    bool evaluate() {
        for (auto i:rig->order) local[i]=rig->nodes[i].rest;
        if (clip) for (const auto& track:clip->tracks) sample(track,time,local[track.node]);
        const float alpha=blend();
        for (auto i:rig->order) {
            const auto& node=rig->nodes[i];
            auto& current=local[i];
            if (alpha<1) {
                const auto& src=previous[i];
                current.position=glm::mix(src.position,current.position,alpha);
                current.scale=glm::mix(src.scale,current.scale,alpha);
                current.rotation=glm::normalize(glm::slerp(src.rotation,current.rotation,alpha));
            }
            auto m=node.fixed*current.matrix();
            if (node.parent>=0) m=global[node.parent]*m;
            // Do not publish a non-finite, singular or unbounded hierarchy,
            // even if individual source keys were within their limits.
            if (!cooking::bounded(m)) return false;
            global[i]=m;
        }
        return true;
    }
};

Status Store::prepare(Session& s, uint32_t op, const void* input, uint32_t n, uint32_t m,
                      std::vector<uint8_t>& bytes) {
    if (!(s.rights&AnimationWrite)) return Status::Denied;
    if (m!=sizeof(uint64_t)) return Status::Invalid;
    auto status=change(s,op,input,n,0);
    if (status==Status::Ok) {
        const auto* p=static_cast<const uint8_t*>(input);
        bytes.assign(p,p+n);
    }
    return status;
}
Status Store::commit(Session& s, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket || bytes.size()>1024) return Status::Invalid;
    return change(s,op,bytes.data(),uint32_t(bytes.size()),ticket);
}
Status Store::change(Session& s, uint32_t op, const void* input, uint32_t n, uint64_t ticket) {
    if (!(s.rights&AnimationWrite)) return Status::Denied;
    if (op==api::BindRig) {
        api::Binding in;
        if (!read(input,n,in)) return Status::Invalid;
        if (!in.entity || !in.model || !s.scene.owns(in.entity) || s.scene.asset(in.entity)!=in.model)
            return Status::Stale;
        const auto rig=loaded(s,in.model);
        if (!rig) {
            const assetApi::Decoded* data;
            const sly::assets::Info* info;
            const assetApi::Bytes* source;
            return s.assets.view(in.model,data,info,source) ? Status::Unsupported : Status::Stale;
        }
        const auto model=s.scene.model(in.entity);
        if (!model || !compatible(*rig,*model)) return Status::Conflict;
        for (const auto& b:bindings) if (b->entity==in.entity && b->live(s)) return Status::Conflict;
        if (bindings.size()>=MaxBindings) return Status::Limit;
        if (!ticket) return Status::Ok;
        auto b=std::make_shared<Binding>();
        b->id=ticket;
        b->entity=in.entity;
        b->asset=in.model;
        b->mesh=model;
        b->rig=rig;
        static std::atomic<uint64_t> nextJoint{0xad00000000000001ULL};
        b->firstJoint=nextJoint.fetch_add(rig->nodes.size(),std::memory_order_relaxed);
        b->local.resize(rig->nodes.size());
        b->global.resize(rig->nodes.size());
        if (!b->evaluate()) return Status::Invalid;
        bindings.push_back(std::move(b));
        return Status::Ok;
    }

    api::Playback play{};
    api::ByName state{};
    api::Fade stop{};
    uint64_t subject{};
    if (op==api::Play) {
        if (!read(input,n,play) || play.reserved || !validFade(play.blendSeconds)) return Status::Invalid;
        subject=play.entity;
    } else if (op==api::SetState) {
        if (!read(input,n,state) || !validName(state)) return Status::Invalid;
        subject=state.subject;
    } else if (op==api::Stop) {
        if (!read(input,n,stop) || stop.reserved || !validFade(stop.blendSeconds)) return Status::Invalid;
        subject=stop.instance;
    } else return Status::Unsupported;
    if (!subject) return Status::Stale;
    for (auto& b:bindings) {
        if (subject!=(op==api::Stop ? b->instance : b->entity) || !b->live(s)) continue;
        const Clip* target=nullptr;
        if (op!=api::Stop) {
            for (const auto& clip:b->rig->clips) {
                if (op==api::Play ? clip.info.handle==play.clip : !std::strcmp(clip.info.name,state.name)) {
                    target=&clip;
                    break;
                }
            }
            if (!target) return op==api::Play ? Status::Stale : Status::Invalid;
            if (op==api::SetState && b->clip && b->clip->restricted) {
                const auto& edges=b->clip->next;
                if (std::find(edges.begin(),edges.end(),state.name)==edges.end()) return Status::Conflict;
            }
        }
        if (!ticket) return Status::Ok;
        // A transition may interrupt a fade. Snapshot the actually evaluated
        // pose and publish only after the new hierarchy has been validated.
        auto candidate=*b;
        candidate.previous=b->local;
        candidate.time=candidate.elapsed=0;
        candidate.driven=false;
        candidate.fade=op==api::Stop ? stop.blendSeconds : op==api::Play ? play.blendSeconds : target->blend;
        candidate.instance=target ? ticket : 0;
        candidate.clip=target;
        if (!candidate.evaluate()) return Status::Invalid;
        *b=std::move(candidate);
        return Status::Ok;
    }
    return Status::Stale;
}

Status Store::query(Session& s, uint32_t op, const void* input, uint32_t n, void* output, uint32_t m) {
    if (!(s.rights&AnimationRead)) return Status::Denied;
    if (!output) return Status::Invalid;
    if (op==api::ListClips) {
        api::Cursor cursor;
        if (!read(input,n,cursor) || cursor.reserved || m!=sizeof(api::Page)) return Status::Invalid;
        auto rig=loaded(s,cursor.rig);
        if (!rig) {
            for (const auto& b:bindings) if (b->id==cursor.rig && b->live(s)) rig=b->rig;
        }
        if (!rig) return Status::Stale;
        if (cursor.first>rig->clips.size()) return Status::Invalid;
        api::Page page{};
        auto i=cursor.first;
        while (i<rig->clips.size() && page.count<api::PageSize) page.clips[page.count++]=rig->clips[i++].info;
        if (i<rig->clips.size()) page.next=i;
        std::memcpy(output,&page,m);
        return Status::Ok;
    }
    if (op==api::GetJoint) {
        api::ByName key;
        if (!read(input,n,key) || !validName(key) || m!=sizeof(uint64_t)) return Status::Invalid;
        for (const auto& b:bindings) if (b->id==key.subject && b->live(s)) {
            uint64_t handle=0;
            for (auto i:b->rig->order) if (b->rig->nodes[i].name==key.name) {
                if (handle) return Status::Conflict;
                handle=b->firstJoint+i;
            }
            if (!handle) return Status::Invalid;
            std::memcpy(output,&handle,m);
            return Status::Ok;
        }
        return Status::Stale;
    }
    if (op==api::GetPose) {
        uint64_t joint{};
        if (!read(input,n,joint) || m!=sizeof(api::Pose)) return Status::Invalid;
        for (const auto& b:bindings) {
            const auto i=joint-b->firstJoint;
            if (i>=b->rig->nodes.size() || !b->rig->nodes[i].active || !b->live(s)) continue;
            glm::mat4 base;
            if (!s.scene.transform(b->entity,base)) return Status::Stale;
            const auto world=base*sly3::kSlyFromGlb*b->global[i]*nativeInverse;
            api::Pose pose{};
            std::memcpy(pose.world,glm::value_ptr(world),sizeof pose.world);
            pose.instance=b->instance;
            pose.clip=b->clip ? b->clip->info.handle : 0;
            pose.seconds=b->time;
            pose.blend=b->blend();
            std::memcpy(output,&pose,m);
            return Status::Ok;
        }
        return Status::Stale;
    }
    return Status::Unsupported;
}

void Store::tick(Session& s, float dt) {
    std::erase_if(bindings,[&](auto& b) {
        if (!b->live(s)) return true;
        if (b->driven || !(dt>0 && std::isfinite(dt)) || (!b->clip && b->blend()==1)) return false;
        if (b->clip) b->time=b->playhead(b->time+dt);
        b->elapsed=std::min(b->elapsed+dt,b->fade);
        return !b->evaluate();
    });
}

Status Store::seek(const Session& s, uint64_t instance, float seconds, bool drive) {
    if (!(s.rights&AnimationWrite)) return Status::Denied;
    if (!(seconds>=0 && seconds<=86400)) return Status::Invalid;
    if (!instance) return Status::Stale;
    for (auto& b:bindings) if (b->instance==instance && b->live(s)) {
        if (!drive && !b->driven) return Status::Ok;
        if (!b->driven) {
            b->savedTime=b->time;
            b->savedElapsed=b->elapsed;
        }
        b->driven=drive;
        b->time=drive ? b->playhead(seconds) : b->savedTime;
        b->elapsed=drive ? b->fade : b->savedElapsed;
        if (b->evaluate()) return Status::Ok;
        b->driven=false;
        b->time=b->savedTime;
        b->elapsed=b->savedElapsed;
        b->evaluate();
        return Status::Invalid;
    }
    return Status::Stale;
}

bool Store::socket(const Session& s, uint64_t entity, unsigned node, glm::mat4& relative) const {
    for (const auto& b:bindings) if (b->entity==entity && b->live(s)) {
        if (node>=b->rig->nodes.size() || !b->rig->nodes[node].active) return false;
        relative=sly3::kSlyFromGlb*b->global[node]*nativeInverse;
        for (int i=0; i<3; ++i) relative[i]/=glm::length(glm::vec3(relative[i]));
        return true;
    }
    return false;
}

void Store::apply(const Session& s, uint64_t entity, SCENEGLOBSET& draw) const {
    for (const auto& b:bindings) if (b->entity==entity && b->live(s)) {
        const auto model=b->mesh.lock();
        if (!model || !draw.pglobset || draw.pglobset!=model->geometry ||
            draw.amatGlob.size()!=draw.pglobset->aglob.size()) return;
        draw.aamatBone.resize(draw.amatGlob.size());
        for (const auto& part:model->parts) {
            const auto& node=b->rig->nodes[part.gltfNode];
            for (size_t p=part.first; p<part.end; ++p) {
                const auto base=draw.amatGlob[p]*sly3::kSlyFromGlb;
                const auto inverse=node.inverseRest*nativeInverse;
                const auto radius=draw.pglobset->aglob[p].sRadius;
                auto expand=[&](const glm::mat4& m) {
                    const auto linear=glm::mat3(m);
                    const float scale=std::sqrt(glm::dot(linear[0],linear[0])+glm::dot(linear[1],linear[1])+
                                                glm::dot(linear[2],linear[2]));
                    draw.sBoundsRadius=std::max(draw.sBoundsRadius,
                        glm::distance(draw.posBounds,glm::vec3(m[3]))+radius*scale);
                };
                if (node.joints.empty()) {
                    // Scene vertices already include the GLB mesh rest matrix.
                    draw.amatGlob[p]=base*b->global[part.gltfNode]*inverse;
                    expand(draw.amatGlob[p]);
                } else {
                    // The native shader expects complete world-space palettes.
                    auto& bones=draw.aamatBone[p];
                    bones.resize(node.joints.size());
                    for (size_t j=0; j<bones.size(); ++j) {
                        bones[j]=base*b->global[node.joints[j]]*node.inverseBind[j]*inverse;
                        expand(bones[j]);
                    }
                }
            }
        }
        draw.sRadiusLight=std::max(draw.sRadiusLight,draw.sBoundsRadius);
        return;
    }
}
} // namespace slyforge::commands::animationApi
