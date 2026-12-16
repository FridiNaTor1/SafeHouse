// Compile with bsp.cpp and cane_editor_model. Each optional GLB argument
// compares the memory-only guest reader against the original disk importer.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../scene_api_box.h"
#include "../scene_api_payload.h"
#include "../../../editor/core/model.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <limits>

using namespace slyforge::commands::sceneApi;

static void checkGlb(const char* path) {
    namespace model = cane::editor::model;
    std::ifstream source(path, std::ios::binary);
    assert(source);
    std::vector<uint8_t> bytes(std::istreambuf_iterator<char>{source}, {});
    std::vector<model::RestNode> nodes;
    std::string error;
    model::Scene disk, memory;
    if (!model::loadOpaqueStaticGlb(path,32768,256,disk,error)) {
        // The Coupé sample has paired door clips. Keep the static reader
        // strict and compare its rest geometry with the vehicle reader.
        std::vector<model::VehicleDoorClip> doors;
        assert(model::loadVehicleGlb(path,32768,256,disk,doors,error) && !doors.empty());
    }
    assert(model::loadPackageRestGlb(bytes,memory,nodes,error));
    assert(memory.meshes.size() == disk.meshes.size() && !nodes.empty());
    assert(memory.triangles() == disk.triangles() && memory.vertices() == disk.vertices());
    for (size_t i = 0; i < disk.meshes.size(); ++i) {
        const auto& a = memory.meshes[i];
        const auto& b = disk.meshes[i];
        assert(a.name == b.name && a.gltfNode == b.gltfNode && a.prims.size() == b.prims.size());
        assert(std::any_of(nodes.begin(),nodes.end(),[&](const auto& n) { return n.index == a.gltfNode; }));
        for (size_t p = 0; p < a.prims.size(); ++p) {
            const auto& left = a.prims[p];
            const auto& right = b.prims[p];
            assert(left.pos == right.pos && left.idx == right.idx && left.uv == right.uv);
            assert(left.nrm == right.nrm && left.color == right.color && left.material == right.material);
        }
    }
    assert(memory.images.size() == disk.images.size());
    for (size_t i = 0; i < disk.images.size(); ++i) assert(memory.images[i].rgba == disk.images[i].rgba);
    std::printf("PASS memory GLB %s vertices=%zu triangles=%zu nodes=%zu\n",
                path,memory.vertices(),memory.triangles(),nodes.size());
    bytes.resize(8);
    assert(!model::loadPackageRestGlb(bytes,memory,nodes,error));
    assert(memory.meshes.empty() && nodes.empty());
    bytes.resize(1024*1024+1);
    assert(!model::loadPackageRestGlb(bytes,memory,nodes,error));
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) checkGlb(argv[i]);
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    assert(!validPose({{nan,0,0},{}},1000000.f));
    assert(!validPose({{}, {0,0,361}},1000000.f));
    assert(!validPose({{10001,0,0},{}},10000.f));
    assert(!validBox({{}, {0,0,1}}));
    assert(!validBox({{}, {1,1,nan}}));
    assert(!validBox({{0,1,0}, {}}));
    assert(validBox({}));
    assert(validBox({{}, {1,1,2000}}));
    assert(!validLod({1,1,100,100}));
    assert(!validLod({1,0,100,200}));
    assert(!validLod({1,1,nan,0}));
    assert(validLod({1,0,0,0}));
    assert(validLod({1,2,10,200}));
    api::Attachment raw{1,2,"hinge",{}}, check{};
    assert(validSocket(raw) && unpack(&raw,sizeof raw,check));
    assert(!unpack(&raw,sizeof raw-1,check) && !unpack(nullptr,sizeof raw,check));
    raw.socket[9] = 'x';
    assert(!validSocket(raw));
    for (float pitch : {-140.f, -90.f, -75.f, 0.f, 33.f, 90.f, 162.f}) {
        auto m = matrix({{20,40,60},{12,pitch,-100}});
        assert(rigid(m));
        auto delta = matrix(poseOf(m)) - m;
        for (auto k : {0,1,2,3}) assert(glm::length(delta[k]) < .00001f);
        m[0] *= 2.f;
        assert(!rigid(m));
    }
    assert(!rigid(glm::scale(glm::mat4(1), glm::vec3(1,-1,1))));
    SOE box;
    buildBox(box, {10,20,30}, {110,70,80});
    assert(box.geomWorld.apos.size() == 8 && box.geomWorld.aedge.size() == 24);
    assert(box.bsp.c == 6 && box.bsp.x4 == 6 && box.bsp.x8 == 6);
    for (const auto& edge : box.geomWorld.aedge)
        assert(edge.isurfOther != edge.isurf && edge.isurfOther < 6);
    const BSPREF bsp(box.bsp,box.geomWorld);
    assert(IbspFindPoint(bsp,0,6,{12,40,45}) >= 0);
    assert(IbspFindPoint(bsp,0,6,{12,40,29}) == IBSP_NONE);
    LSG hit;
    assert(ClipSegmentBsp(bsp,0,6,{20,40,100},{20,40,0},1,&hit) == 1);
    assert(std::abs(hit.t0 - .2f) < .00001f && std::abs(hit.t1 - .7f) < .00001f);
    assert(hit.plane0.z == 1.f && hit.plane1.z == -1.f);
    assert(!ClipSegmentBsp(bsp,0,6,{9,40,100},{9,40,0},1,&hit));
    SOE floor;
    buildBox(floor, {-24000,-24000,-80},{24000,24000,0});
    assert(floor.sRadius == glm::length(glm::vec3(24000,24000,80)));
    assert(ClipSegmentBsp({floor.bsp,floor.geomWorld},0,6,{0,0,50},{0,0,-50},1,&hit) == 1);
    assert(hit.t0 == .5f && hit.plane0.z == 1.f);
    std::puts("PASS scene geometry, native floor BSP, ray hits and misses, rigid poses, wire records and malformed payloads");
}
