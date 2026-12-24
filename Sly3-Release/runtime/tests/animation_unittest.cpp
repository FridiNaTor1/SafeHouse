// Compile only with Test-Animation.py. Isolate engine-owned session stores
// and simulate an owned scene object. Use the actual asset and pose code.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../asset_api_impl.h"
#include "../command_session.h"
#include "../../rigid_mod_model.h"
#include <cassert>
#include <cstdio>
#include <fstream>

using namespace slyforge;
using namespace slyforge::commands;
namespace sdk = sly::animation;
namespace anim = slyforge::commands::animationApi;
namespace model = cane::editor::model;
using Bytes = assetApi::Bytes;
using Handle = sdk::Handle;

namespace {
Handle current{};
auto drawable=std::make_shared<sly3::MODRIGIDMODEL>();
bool present=true;
const glm::mat4 origin=glm::translate(glm::mat4(1),glm::vec3(3,5,7));
bool closeTo(float x,float y) { return std::abs(x-y)<.002f; }
Bytes load(const char* path) {
    std::ifstream in(path,std::ios::binary);
    assert(in);
    return Bytes(std::istreambuf_iterator<char>{in},{});
}
}

namespace slyforge::commands {
void sceneApi::Store::clear() {}
bool sceneApi::Store::owns(uint64_t e) const { return present && e==37; }
uint64_t sceneApi::Store::asset(uint64_t e) const { return owns(e) ? current : 0; }
std::shared_ptr<sly3::MODRIGIDMODEL> sceneApi::Store::model(uint64_t e) const { return owns(e) ? drawable : nullptr; }
bool sceneApi::Store::transform(uint64_t e,glm::mat4& out) const { out=origin; return owns(e); }
void environmentApi::Store::clear() {}
void lightingApi::Store::clear() {}
void materialApi::Store::clear() {}
struct storyApi::Data {};
storyApi::Store::Store()=default;
storyApi::Store::~Store()=default;
struct levelApi::State {};
levelApi::Store::Store()=default;
levelApi::Store::~Store()=default;
}

static void bindModel(Session& s,const Bytes& bytes) {
    assert(s.assets.bind({{"rig.glb",bytes}}));
    sly::assets::Lookup key{sly::assets::Model,"rig"};
    assert(s.assets.dispatch(sly::assets::Resolve,&key,sizeof key,&current,8)==Status::Ok);
    Bytes pending;
    assert(s.assets.prepare(&current,8,8,pending)==Status::Ok);
    assert(s.assets.load(pending)==Status::Ok);
    const assetApi::Decoded* data{};
    const sly::assets::Info* info{};
    const Bytes* source{};
    assert(s.assets.view(current,data,info,source) && data->rig);
    model::Scene glb;
    std::vector<model::RestNode> nodes;
    std::string err;
    assert(model::loadPackageRestGlb(*source,glb,nodes,err));
    drawable=std::make_shared<sly3::MODRIGIDMODEL>();
    auto& globs=drawable->geometry->aglob;
    for (const auto& mesh:glb.meshes) {
        const auto first=globs.size();
        for (const auto& p:mesh.prims) {
            auto& glob=globs.emplace_back();
            glob.abone.resize(anim::boneCount(data->rig,mesh.gltfNode));
            for (const auto& pos:p.pos) {
                auto& v=glob.avtx.emplace_back();
                v.pos=glm::vec3(sly3::kSlyFromGlb*glm::vec4(pos,1));
                glob.sRadius=std::max(glob.sRadius,glm::length(v.pos));
                anim::weight(data->rig,mesh.gltfNode,globs.size()-first-1,glob.avtx.size()-1,v);
            }
        }
        drawable->parts.push_back({mesh.name,first,globs.size(),mesh.gltfNode});
    }
}
static SCENEGLOBSET draw(Session& s) {
    SCENEGLOBSET record;
    record.pglobset=drawable->geometry;
    record.amatGlob.assign(record.pglobset->aglob.size(),origin);
    s.animation.apply(s,37,record);
    return record;
}

int main(int argc,char** argv) {
    assert(argc>=4);
    for (int i=3; i<argc; ++i) {
        assetApi::Decoded bad;
        sly::assets::Info info{};
        assert(assetApi::decodeModel(load(argv[i]),bad,info)!=Status::Ok && !bad.rig);
    }
    std::printf("PASS rejected %d malformed models\n",argc-3);
    Session s;
    Bytes request;
    auto& a=s.animation;
    auto change=[&](unsigned op, const auto& in, uint64_t ticket) {
        const auto code=a.prepare(s,op,&in,sizeof in,8,request);
        return code==Status::Ok ? a.commit(s,op,request,ticket) : code;
    };
    auto query=[&](unsigned op, const auto& in, auto& out) {
        return a.query(s,op,&in,sizeof in,&out,sizeof out);
    };
    bindModel(s,load(argv[2]));
    sdk::Binding bind{37,current};
    sdk::Page page{};
    sdk::Cursor cursor{current,0,0};
    assert(query(sdk::ListClips,cursor,page)==Status::Denied);
    assert(change(sdk::BindRig,bind,10)==Status::Denied);
    s.rights=AnimationRead|AnimationWrite;
    assert(query(sdk::ListClips,cursor,page)==Status::Ok && page.count==10 && page.next==10);
    auto rise=page.clips[0].handle;
    assert(page.clips[0].loop && !std::strcmp(page.clips[0].category,"lift"));
    cursor.first=page.next;
    assert(query(sdk::ListClips,cursor,page)==Status::Ok && page.count==1 && !page.next);
    cursor.first=12;
    assert(query(sdk::ListClips,cursor,page)==Status::Invalid && page.count==1);
    assert(a.prepare(s,sdk::BindRig,&bind,12,8,request)==Status::Invalid);
    assert(a.prepare(s,sdk::BindRig,&bind,16,4,request)==Status::Invalid);
    assert(change(sdk::BindRig,sdk::Binding{38,current},10)==Status::Stale);
    assert(change(sdk::BindRig,bind,10)==Status::Ok);
    assert(change(sdk::BindRig,bind,11)==Status::Conflict);
    Handle tip{};
    assert(query(sdk::GetJoint,sdk::ByName{10,"tip"},tip)==Status::Ok);
    assert(query(sdk::GetJoint,sdk::ByName{10,"tip\0bad"},tip)==Status::Invalid);
    sdk::Pose pose{};
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[14],107));
    assert(change(sdk::Play,sdk::Playback{37,rise,NAN,0},11)==Status::Invalid);
    assert(change(sdk::Play,sdk::Playback{37,rise,0,1},11)==Status::Invalid);
    assert(change(sdk::Play,sdk::Playback{37,rise,1,0},11)==Status::Ok);
    a.tick(s,.5f);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && pose.instance==11 && pose.clip==rise);
    assert(closeTo(pose.seconds,.5f) && closeTo(pose.blend,.5f) && closeTo(pose.world[14],157));
    glm::mat4 relative;
    assert(a.socket(s,37,1,relative) && closeTo(relative[3].z,150));
    const auto record=draw(s);
    assert(record.aamatBone.size()==1 && record.aamatBone[0].size()==2);
    const auto& v=record.pglobset->aglob[0].avtx[1];
    assert(v.aw[0]==128 && v.aw[1]==127 && v.abone[1]==1);
    glm::vec4 rendered(0);
    for (unsigned i=0; i<4; ++i)
        rendered+=float(v.aw[i])/255.f*record.aamatBone[0][v.abone[i]]*glm::vec4(v.pos,1);
    assert(closeTo(rendered.z,7+50.f*127.f/255.f) && closeTo(rendered.y,105) && record.sBoundsRadius>=125);
    std::printf("PASS weighted vertex z=%.4f cm, joint z=%.2f cm, fade %.2f\n",rendered.z,pose.world[14],pose.blend);
    assert(a.seek(s,11,1.75f,true)==Status::Ok);
    a.tick(s,2);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[14],257));
    assert(a.seek(s,11,0,false)==Status::Ok);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[14],157));
    assert(change(sdk::SetState,sdk::ByName{37,"rotate"},12)==Status::Conflict);
    assert(change(sdk::SetState,sdk::ByName{37,"drop"},12)==Status::Ok);
    assert(change(sdk::Stop,sdk::Fade{11,0,0},13)==Status::Stale);
    a.tick(s,.25f);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[14],82));
    assert(change(sdk::Stop,sdk::Fade{12,.5f,0},13)==Status::Ok);
    a.tick(s,.25f);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && !pose.instance && closeTo(pose.world[14],94.5f));
    a.tick(s,.25f);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[14],107));
    assert(change(sdk::SetState,sdk::ByName{37,"rotate"},14)==Status::Ok);
    a.tick(s,.5f);
    assert(query(sdk::GetPose,tip,pose)==Status::Ok && closeTo(pose.world[0],0) && closeTo(pose.world[1],1));
    present=false;
    assert(query(sdk::GetPose,tip,pose)==Status::Stale && draw(s).aamatBone.empty());
    present=true;
    sdk::Fade stop{14,0,0};
    assert(a.prepare(s,sdk::Stop,&stop,sizeof stop,8,request)==Status::Ok);
    s.rights=AnimationRead;
    assert(a.commit(s,sdk::Stop,request,15)==Status::Denied);
    s.rights|=AnimationWrite;
    assert(s.assets.dispatch(sly::assets::Release,&current,8,nullptr,0)==Status::Ok);
    assert(a.commit(s,sdk::Stop,request,15)==Status::Stale && draw(s).aamatBone.empty());
    a.tick(s,0);
    assert(query(sdk::GetPose,tip,pose)==Status::Stale);
    std::puts("PASS graph, fade interruption, pose restore, ownership, permissions and asset release");

    bindModel(s,load(argv[1]));
    assert(change(sdk::BindRig,sdk::Binding{37,current},16)==Status::Ok);
    assert(query(sdk::ListClips,sdk::Cursor{16,0,0},page)==Status::Ok && page.count==4);
    assert(change(sdk::Play,sdk::Playback{37,rise,0,0},17)==Status::Stale);
    assert(change(sdk::Play,sdk::Playback{37,page.clips[0].handle,0,0},17)==Status::Ok);
    a.tick(s,page.clips[0].seconds);
    const auto door=draw(s);
    size_t moved=0;
    for (const auto& matrix:door.amatGlob) if (glm::length(matrix[0]-origin[0])>.1f) ++moved;
    assert(moved>0 && moved<door.amatGlob.size());
    a.clear();
    assert(draw(s).aamatBone.empty());
    std::printf("PASS %s moved %zu/%zu batches and cleared\n",page.clips[0].name,moved,door.amatGlob.size());
}
