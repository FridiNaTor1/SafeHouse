#pragma once
#include "animation_api.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/animation.h"
#include "../../Libraries/cgltf/cgltf.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace slyforge::commands::animationApi {
namespace api = sly::animation;

// CPU data shared by the independent instances of one authenticated GLB.
// Never retain cgltf pointers or a reference to the package's byte storage.
struct Local {
    glm::vec3 position{0}, scale{1};
    glm::quat rotation{1,0,0,0};
    glm::mat4 matrix() const {
        auto m = glm::mat4_cast(rotation);
        for (int i=0; i<3; ++i) m[i] *= scale[i];
        m[3] = glm::vec4(position,1);
        return m;
    }
};
struct Influence { uint8_t joints[4]{}, weights[4]{}; };
struct Node {
    std::string name;
    int parent = -1;
    Local rest;
    glm::mat4 fixed{1}, inverseRest{1};
    std::vector<unsigned> joints;
    std::vector<glm::mat4> inverseBind;
    std::vector<std::vector<Influence>> weights;
    unsigned primitives{};
    bool active{};
};
struct Key { float time{}; glm::vec4 value{0}; };
struct Track {
    unsigned node{};
    cgltf_animation_path_type path{};
    bool step{};
    std::vector<Key> keys;
};
struct Clip {
    api::Clip info{};
    std::vector<Track> tracks;
    float blend = .15f;
    bool restricted{};
    std::vector<std::string> next;
};
struct Rig {
    std::vector<Node> nodes;
    std::vector<unsigned> order;
    std::vector<Clip> clips;
};

namespace cooking {
inline bool name(std::string_view text, size_t capacity) {
    return !text.empty() && text.size() < capacity &&
        std::all_of(text.begin(), text.end(), [](unsigned char c) { return c>=32 && c<127; });
}
inline bool bounded(const glm::mat4& m) {
    for (int c=0; c<4; ++c)
        for (int r=0; r<4; ++r)
            if (!(std::abs(m[c][r]) <= 10000.f)) return false;
    return m[0].w==0 && m[1].w==0 && m[2].w==0 && m[3].w==1 &&
           std::abs(glm::determinant(glm::mat3(m))) > 1e-8f;
}
inline bool unit(glm::quat q) { return std::abs(glm::dot(q,q)-1.f) <= .002f; }
inline bool floats(const cgltf_accessor* a, cgltf_type type) {
    return a && a->type==type && a->component_type==cgltf_component_type_r_32f && !a->normalized;
}
inline Status influences(const cgltf_primitive& p, unsigned bones, std::vector<Influence>& result) {
    const cgltf_accessor *j=nullptr, *w=nullptr, *pos=nullptr;
    for (size_t i=0; i<p.attributes_count; ++i) {
        const auto& a = p.attributes[i];
        if (a.type==cgltf_attribute_type_position) pos=a.data;
        if (a.type!=cgltf_attribute_type_joints && a.type!=cgltf_attribute_type_weights) continue;
        if (a.index) return Status::Unsupported; // four influences per vertex
        auto& dst = a.type==cgltf_attribute_type_joints ? j : w;
        if (dst) return Status::Invalid;
        dst=a.data;
    }
    const auto integer=[](const cgltf_accessor* a) {
        return a->component_type==cgltf_component_type_r_8u || a->component_type==cgltf_component_type_r_16u;
    };
    if (!j || !w || !pos || j->count!=pos->count || w->count!=pos->count ||
        j->normalized || j->type!=cgltf_type_vec4 || !integer(j) || w->type!=cgltf_type_vec4 ||
        !(floats(w, cgltf_type_vec4) || (integer(w) && w->normalized))) return Status::Invalid;
    result.resize(pos->count);
    for (size_t i=0; i<pos->count; ++i) {
        cgltf_uint joints[4]{};
        float weights[4]{}, sum=0;
        if (!cgltf_accessor_read_uint(j,i,joints,4) || !cgltf_accessor_read_float(w,i,weights,4))
            return Status::Invalid;
        for (unsigned k=0; k<4; ++k) {
            if (joints[k]>=bones || !(weights[k]>=0 && weights[k]<=1)) return Status::Invalid;
            sum+=weights[k];
        }
        if (std::abs(sum-1.f)>.002f) return Status::Invalid;
        // Round the cumulative distribution so the renderer always sees 255.
        float cumulative=0;
        unsigned written=0;
        for (unsigned k=0; k<4; ++k) {
            cumulative+=weights[k];
            const unsigned total=unsigned(std::lround(255.f*cumulative/sum));
            result[i].joints[k]=uint8_t(joints[k]);
            result[i].weights[k]=uint8_t(total-written);
            written=total;
        }
    }
    return Status::Ok;
}
inline Status skin(const cgltf_data& d, Rig& rig, unsigned index) {
    auto& node=rig.nodes[index];
    const auto& n=d.nodes[index];
    const auto& s=*n.skin;
    if (!n.mesh || !s.joints_count) return Status::Invalid;
    if (s.joints_count>64) return Status::Limit;
    const auto* ib=s.inverse_bind_matrices;
    if (ib && (!floats(ib,cgltf_type_mat4) || ib->count!=s.joints_count)) return Status::Invalid;
    for (size_t i=0; i<s.joints_count; ++i) {
        if (!s.joints[i]) return Status::Invalid;
        const auto joint=unsigned(s.joints[i]-d.nodes);
        if (!rig.nodes[joint].active || std::find(node.joints.begin(),node.joints.end(),joint)!=node.joints.end())
            return Status::Invalid;
        if (s.skeleton) {
            auto* p=s.joints[i];
            while (p && p!=s.skeleton) p=p->parent;
            if (!p) return Status::Invalid;
        }
        glm::mat4 mat(1);
        if (ib && (!cgltf_accessor_read_float(ib,i,glm::value_ptr(mat),16) || !bounded(mat))) return Status::Invalid;
        node.joints.push_back(joint);
        node.inverseBind.push_back(mat);
    }
    for (unsigned p=0; p<node.primitives; ++p) {
        const auto status=influences(n.mesh->primitives[p],unsigned(s.joints_count),node.weights.emplace_back());
        if (status!=Status::Ok) return status;
    }
    return Status::Ok;
}
inline Status metadata(const cgltf_animation& a, Clip& clip) {
    if (!a.name || !name(a.name,sizeof clip.info.name)) return Status::Invalid;
    std::strcpy(clip.info.name,a.name);
    if (!a.extras.data) return Status::Ok;
    const auto extras=nlohmann::json::parse(a.extras.data,nullptr,false);
    if (extras.is_discarded()) return Status::Invalid;
    if (!extras.contains("slyforge")) return Status::Ok;
    const auto& fields=extras.at("slyforge");
    if (!fields.is_object()) return Status::Invalid;
    if (fields.contains("category")) {
        const auto& c=fields.at("category");
        if (!c.is_string() || !name(c.get_ref<const std::string&>(),sizeof clip.info.category)) return Status::Invalid;
        std::strcpy(clip.info.category,c.get_ref<const std::string&>().c_str());
    }
    if (fields.contains("loop")) {
        if (!fields.at("loop").is_boolean()) return Status::Invalid;
        clip.info.loop=fields.at("loop").get<bool>();
    }
    if (fields.contains("blendSeconds")) {
        const auto& duration=fields.at("blendSeconds");
        if (!duration.is_number()) return Status::Invalid;
        clip.blend=duration.get<float>();
        if (!(clip.blend>=0 && clip.blend<=api::MaxBlendSeconds)) return Status::Invalid;
    }
    if (fields.contains("next")) {
        const auto& edges=fields.at("next");
        if (!edges.is_array() || edges.size()>64) return Status::Invalid;
        clip.restricted=true;
        for (const auto& edge:edges) {
            if (!edge.is_string() || !name(edge.get_ref<const std::string&>(),api::NameSize)) return Status::Invalid;
            clip.next.push_back(edge.get<std::string>());
        }
    }
    return Status::Ok;
}
inline Status channel(const cgltf_data& d, const Rig& rig, const cgltf_animation_channel& c,
                      Clip& clip, size_t& remainingKeys) {
    if (!c.sampler || !c.target_node) return Status::Invalid;
    const auto node=unsigned(c.target_node-d.nodes);
    const auto path=c.target_path;
    if (!rig.nodes[node].active || c.target_node->has_matrix) return Status::Invalid;
    if (path!=cgltf_animation_path_type_rotation && path!=cgltf_animation_path_type_translation &&
        path!=cgltf_animation_path_type_scale) return Status::Unsupported;
    for (auto& t:clip.tracks) if (t.path==path && t.node==node) return Status::Invalid;
    const auto& s=*c.sampler;
    if (s.interpolation!=cgltf_interpolation_type_step && s.interpolation!=cgltf_interpolation_type_linear)
        return Status::Unsupported;
    const bool rot=path==cgltf_animation_path_type_rotation;
    if (!floats(s.input,cgltf_type_scalar) || !floats(s.output,rot ? cgltf_type_vec4 : cgltf_type_vec3) ||
        !s.input->count || s.input->count!=s.output->count) return Status::Invalid;
    if (s.input->count>remainingKeys) return Status::Limit;
    remainingKeys-=s.input->count;
    auto& t=clip.tracks.emplace_back();
    t.node=node;
    t.path=path;
    t.step=s.interpolation==cgltf_interpolation_type_step;
    t.keys.resize(s.input->count);
    for (size_t k=0; k<t.keys.size(); ++k) {
        auto& key=t.keys[k];
        if (!cgltf_accessor_read_float(s.input,k,&key.time,1) || !(key.time>=0 && key.time<=600) ||
            (k && key.time<=t.keys[k-1].time) ||
            !cgltf_accessor_read_float(s.output,k,glm::value_ptr(key.value),rot ? 4 : 3)) return Status::Invalid;
        auto& v=key.value;
        if (rot) {
            if (!unit(glm::quat(v.w,v.x,v.y,v.z))) return Status::Invalid;
            v=glm::normalize(v);
        } else {
            for (unsigned i=0; i<3; ++i)
                if (!(std::abs(v[i])<=1000.f) || (path==cgltf_animation_path_type_scale && v[i]<=0.f))
                    return Status::Invalid;
        }
    }
    clip.info.seconds=std::max(clip.info.seconds,t.keys.back().time);
    return Status::Ok;
}
} // namespace cooking

// Called only after assetApi has checked GLB ranges, accessors, graph, active
// scene and vertex quotas. No URI loader or second parse of the model.
inline Status cook(const cgltf_data& d, std::shared_ptr<const Rig>& result) {
    result.reset();
    if (!d.animations_count && !d.skins_count) return Status::Ok;
    if (d.nodes_count>256 || d.animations_count>64 || d.skins_count>8) return Status::Limit;
    auto rig=std::make_shared<Rig>();
    rig->nodes.resize(d.nodes_count);
    const auto* scene=d.scene ? d.scene : d.scenes;
    if (!scene || !scene->nodes_count) return Status::Invalid;
    std::vector<cgltf_node*> pending(scene->nodes,scene->nodes+scene->nodes_count);
    while (!pending.empty()) {
        auto* n=pending.back();
        pending.pop_back();
        const auto index=unsigned(n-d.nodes);
        auto& dst=rig->nodes[index];
        if (dst.active) return Status::Invalid;
        if (n->parent) {
            dst.parent=int(n->parent-d.nodes);
            if (!rig->nodes[dst.parent].active) return Status::Invalid;
        }
        dst.active=true;
        rig->order.push_back(index);
        for (size_t i=0; i<n->children_count; ++i) pending.push_back(n->children[i]);
        if (n->name && cooking::name(n->name,api::NameSize)) dst.name=n->name;
        if (n->mesh) dst.primitives=unsigned(n->mesh->primitives_count);
        if (n->has_matrix) {
            if (n->has_rotation || n->has_scale || n->has_translation) return Status::Invalid;
            dst.fixed=glm::make_mat4(n->matrix);
        } else {
            if (n->has_rotation) {
                auto q=glm::make_quat(n->rotation);
                if (!cooking::unit(q)) return Status::Invalid;
                dst.rest.rotation=glm::normalize(q);
            }
            if (n->has_translation) dst.rest.position=glm::make_vec3(n->translation);
            if (n->has_scale) dst.rest.scale=glm::make_vec3(n->scale);
        }
        glm::mat4 matrix;
        cgltf_node_transform_world(n,glm::value_ptr(matrix));
        if (!cooking::bounded(matrix) || !cooking::bounded(dst.fixed*dst.rest.matrix())) return Status::Invalid;
        dst.inverseRest=glm::inverse(matrix);
    }
    size_t palettes=0;
    for (const auto index:rig->order) if (d.nodes[index].skin) {
        const auto status=cooking::skin(d,*rig,index);
        if (status!=Status::Ok) return status;
        const auto& node=rig->nodes[index];
        palettes+=node.joints.size()*node.primitives;
        if (palettes>2048) return Status::Limit;
    }
    size_t keys=16384;
    for (size_t i=0; i<d.animations_count; ++i) {
        const auto& a=d.animations[i];
        if (!a.channels_count) return Status::Invalid;
        if (a.channels_count>256) return Status::Limit;
        Clip clip;
        const auto status=cooking::metadata(a,clip);
        if (status!=Status::Ok) return status;
        for (auto& other:rig->clips) if (!std::strcmp(clip.info.name,other.info.name)) return Status::Invalid;
        for (size_t k=0; k<a.channels_count; ++k) {
            const auto code=cooking::channel(d,*rig,a.channels[k],clip,keys);
            if (code!=Status::Ok) return code;
        }
        if (!(clip.info.seconds>0)) return Status::Invalid;
        static std::atomic<uint64_t> nextClip{0xac00000000000001ULL};
        clip.info.handle=nextClip.fetch_add(1,std::memory_order_relaxed);
        rig->clips.push_back(std::move(clip));
    }
    for (const auto& clip:rig->clips) for (const auto& edge:clip.next)
        if (std::none_of(rig->clips.begin(),rig->clips.end(),[&](const Clip& c){ return edge==c.info.name; }))
            return Status::Invalid;
    result=std::move(rig);
    return Status::Ok;
}
} // namespace slyforge::commands::animationApi
