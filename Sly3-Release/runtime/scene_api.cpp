#include "scene_api.h"
#include "scene_api_payload.h"
#include "command_session.h"
#include "animation_api.h"
#include "scene_api_box.h"
#include "../activate.h"
#include "../brx.h"
#include "../game/sly3.h"
#include "../render.h"
#include "../rigid_mod_model.h"
#include "../so.h"
#include "../sw.h"
#include "../../editor/core/model.h"
#include "../../platform/sha256.h"
#include <array>
#include <stdexcept>

void InvalidateSceneLookups();

namespace slyforge::commands::sceneApi {
namespace {
using Model = sly3::MODRIGIDMODEL;
using Node = cane::editor::model::RestNode;
struct Mesh {
    uint64_t asset{};
    std::shared_ptr<Model> data;
    std::vector<Node> nodes;
    size_t vertices{}, pixels{};
};

// Renderer arenas and texture lookups retain GPU allocations and BMP
// addresses. Keep those addresses stable and reuse identical, retired
// geometry instead of uploading again on every spawn or hot reload.
// Each activation receives a fresh control block, so weak bindings expire
// even if a later instance recycles this private model.
struct Cached {
    std::string digest;
    bool distant;
    std::shared_ptr<Model> data;
    std::weak_ptr<Model> live;
    size_t vertices, pixels;

    std::shared_ptr<Model> acquire() {
        std::shared_ptr<Model> lease(data.get(), [pin = data](Model*) {});
        live = lease;
        return lease;
    }
};
std::vector<Cached> cache;

void discardUnused() {
    std::erase_if(cache, [](const Cached& item) {
        return item.live.expired() && !item.data->geometry->aglob.front().pgl;
    });
}

struct Object {
    Session* session{};
    Store* owner{};
    SW* world{};
    uint32_t serial{};
    uint64_t entity{}, lease{}, binding{};
    glm::mat4 pose{1}, local{1};
    Object* parent{};
    const Node* socket{};
    Mesh primary, distant;
    float switchCm{}, hideCm{};
    std::vector<glm::mat4> deltas;
    bool collider{};

    bool active() const {
        return owner && g_psw && world == g_psw && serial == g_psw->serial;
    }
    glm::mat4 anchor() const {
        if (!socket) return glm::mat4(1);
        glm::mat4 animated;
        const bool live = session->animation.socket(*session, parent->entity, unsigned(socket->index), animated)
                          && rigid(animated);
        return parent->deltas[socket->index] * (live ? animated : socket->world);
    }
};

// One active game thread owns both lists. A removed ALO stays in SW::aploAll
// until unload, so reuse it instead of leaking an ALO per guest spawn cycle.
std::array<Object, api::MaxPerWorld> objects;
struct Body { SW* world{}; uint32_t serial{}; ALO* alo{}; };
std::array<Body, api::MaxPerWorld> bodies;
Body& body(const Object& o) { return bodies[size_t(&o - objects.data())]; }

Object* find(const Store* owner, uint64_t id, uint64_t Object::*key = &Object::entity) {
    if (id) for (auto& obj : objects)
        if (obj.owner == owner && obj.*key == id && obj.active()) return &obj;
    return nullptr;
}

void unbind(Object& o) {
    if (o.collider && o.active()) {
        auto* alo = body(o).alo;
        RemoveLo(g_psw, alo); // OnRemove drops contacts, safe-ground links and the sweep box.
    }
    o.collider = false;
}

Status bindBox(Object& o, api::Box box) {
    const auto half = vector(box.halfExtent), center = vector(box.center);
    if (half == glm::vec3(0)) {
        unbind(o);
        return Status::Ok;
    }
    SOE next;
    buildBox(next, center-half, center+half);
    auto& cache = body(o);
    if (cache.world != g_psw || cache.serial != g_psw->serial) {
        OID oid = 0x7ffe0000 + OID(&o - objects.data());
        while (PloFindSwObjectByOid(g_psw, oid)) {
            if (oid >= 0x7ffeffff) return Status::Limit;
            ++oid;
        }
        auto xf = std::make_unique<XF>();
        auto* alo = static_cast<ALO*>(PloNew(S3CID(0x30), g_psw, nullptr, oid, -1));
        InitAloPhys(alo);
        xf->palo = alo;
        for (auto& ref : alo->apxfRef) ref = xf.get();
        alo->axf.push_back(std::move(xf));
        alo->asoe.emplace_back();
        cache = {g_psw, g_psw->serial, alo};
    }
    ALO* alo = cache.alo;
    if (!alo->fRemoved) RemoveLo(g_psw, alo);
    auto* xf = PxfObj(alo);
    xf->mat = xf->matWorld = xf->matLoad = o.pose;
    next.pxf = xf;
    next.palo = alo;
    alo->asoe.front() = std::move(next);
    SetLoSt(g_psw, alo, 1);
    AddLo(g_psw, alo);
    CheckLoRootNow(g_psw, alo);
    if (!Poxa(alo) || !alo->asoe.front().fInOxa || !FLoActive(alo)) {
        RemoveLo(g_psw, alo);
        o.collider = false;
        return Status::NotReady;
    }
    o.collider = true;
    return Status::Ok;
}

// Validate the entire affected subtree before moving even one collider.
// Attach only accepts an acyclic chain within the same 16-object owner.
bool moveTree(Object& root, const glm::mat4& world, bool apply) {
    if (!rigid(world)) return false;
    if (apply && root.pose != world) {
        root.pose = world;
        if (root.collider) {
            ALO* alo = body(root).alo;
            SetAloPos(alo, glm::vec3(world[3]));
            SetAloRotation(alo, glm::mat3(world));
            UpdateAloBounds(alo);
        }
    }
    for (auto& child : objects)
        if (child.parent == &root && !moveTree(child, world * child.anchor() * child.local, apply)) return false;
    return true;
}
Status updateTree(Object& root, const glm::mat4& pose) {
    if (!moveTree(root, pose, false)) return Status::Invalid;
    moveTree(root, pose, true);
    return Status::Ok;
}

void detach(Object& o) {
    o.parent = nullptr;
    o.socket = nullptr;
    o.binding = 0;
    o.local = glm::mat4(1);
}
void remove(Object& o) {
    for (auto& child : objects) if (child.parent == &o) detach(child);
    unbind(o);
    o = {};
    discardUnused();
}

Status checkAsset(Session& session, uint64_t asset) {
    const assetApi::Decoded* data{};
    const sly::assets::Info* info{};
    const assetApi::Bytes* bytes{};
    if (!session.assets.view(asset, data, info, bytes)) return Status::Stale;
    return info->role == sly::assets::Model ? Status::Ok : Status::Invalid;
}

Status cook(Session& session, uint64_t asset, const Object* replaced, bool far, Mesh& result) {
    const assetApi::Decoded* decoded{};
    const sly::assets::Info* info{};
    const assetApi::Bytes* bytes{};
    if (!session.assets.view(asset, decoded, info, bytes)) return Status::Stale;
    if (info->role != sly::assets::Model) return Status::Invalid;
    size_t verts = info->vertices, triangles = info->triangles, batches = info->parts, pixels = 0;
    for (const auto& other : objects) if (other.active()) {
        for (const auto* mesh : {&other.primary, &other.distant}) {
            if (!mesh->data || (&other == replaced && (!far || mesh == &other.distant))) continue;
            verts += mesh->vertices;
            triangles += mesh->data->triangles;
            batches += mesh->data->geometry->aglob.size();
            pixels += mesh->pixels;
        }
    }
    if (verts > 262144 || triangles > 131072 || batches > 1024) return Status::Limit;
    try {
        cane::editor::model::Scene glb;
        std::string error;
        if (!cane::editor::model::loadPackageRestGlb(*bytes, glb, result.nodes, error))
            return Status::Invalid;
        if (glb.materials.size() > 256) return Status::Limit;
        for (auto& node : result.nodes) {
            if (node.index >= 512) return Status::Limit;
            node.world = sly3::kSlyFromGlb * node.world * glm::inverse(sly3::kSlyFromGlb);
            if (!bounded(glm::vec3(node.world[3]), 10000.f)) return Status::Invalid;
            // Poses are rigid. Retain the baked scale in the geometry only.
            for (unsigned i = 0; i < 3; ++i) {
                const float length = glm::length(glm::vec3(node.world[i]));
                if (!(length > 1e-6f && length < 1e6f)) return Status::Invalid;
                node.world[i] /= length;
            }
        }
        for (const auto& image : glb.images) result.pixels += image.rgba.size() / 4;
        if (pixels + result.pixels > 8u * 1024 * 1024) return Status::Limit;
        result.vertices = info->vertices;
        result.asset = asset;
        const auto digest = cane::sha256Hex(bytes->data(), bytes->size());
        discardUnused();
        size_t totalVertices = result.vertices, totalPixels = result.pixels;
        size_t totalParts = info->parts, totalTriangles = info->triangles;
        for (auto& item : cache) {
            if (item.live.expired() && item.distant == far && item.digest == digest) {
                result.data = item.acquire();
                return Status::Ok;
            }
            totalVertices += item.vertices;
            totalPixels += item.pixels;
            totalParts += item.data->geometry->aglob.size();
            totalTriangles += item.data->triangles;
        }
        // The native renderer has no per-arena release operation. Bound the
        // process pool as well as the separate active-world budgets above.
        if (cache.size() >= 256 || totalVertices > 524288 || totalTriangles > 262144 ||
            totalParts > 2048 || totalPixels > 16u * 1024 * 1024) return Status::Limit;
        result.data = sly3::BuildPackageModel(glb);
        if (!far && decoded->rig) {
            for (const auto& part : result.data->parts) {
                const auto count = animationApi::boneCount(decoded->rig, part.gltfNode);
                if (!count) continue;
                if (count > 127) return Status::Limit;
                for (auto i = part.first; i < part.end; ++i) {
                    auto& glob = result.data->geometry->aglob.at(i);
                    glob.abone.resize(count);
                    glob.cbone = int8_t(count);
                    for (size_t v = 0; v < glob.avtx.size(); ++v)
                        animationApi::weight(decoded->rig, part.gltfNode, i - part.first, v, glob.avtx[v]);
                }
            }
        }
        cache.push_back({digest, far, result.data, {}, result.vertices, result.pixels});
        result.data = cache.back().acquire();
    } catch (const std::bad_alloc&) {
        return Status::Limit;
    } catch (const std::exception&) {
        return Status::Invalid;
    }
    return Status::Ok;
}

Status replaceMesh(Session& session, Object& o, uint64_t id, uint64_t lease) {
    Mesh next;
    auto status = cook(session, id, &o, false, next);
    if (status != Status::Ok) return status;
    size_t n = 0;
    for (const auto& node : next.nodes) n = std::max(n, node.index + 1);
    o.deltas.assign(n, glm::mat4(1));
    o.primary = std::move(next);
    o.lease = lease;
    o.distant = {};
    o.switchCm = o.hideCm = 0.f;
    return Status::Ok;
}

const Node* resolveSocket(const Object& parent, const api::Attachment& req) {
    const std::string_view raw(req.socket, sizeof req.socket);
    const auto name = raw.substr(0, raw.find('\0'));
    const Node* match{};
    for (const auto& node : parent.primary.nodes) if (node.name == name) {
        if (match || !rigid(node.world)) return nullptr;
        match = &node;
    }
    return match;
}

// The same validation is run on submission and at the simulation boundary.
// ticket == 0 preflights without decoding, allocating engine objects or editing.
Status process(Store& store, Session& session, uint32_t op, const void* input, size_t n, uint64_t ticket) {
    const auto needed = op == api::BindCollider ? PhysicsWrite :
        (op >= api::Bind && op <= api::SetPartPose) ? MeshWrite : EntityWrite;
    if (!(session.rights & needed)) return Status::Denied;
    if (!g_psw) return Status::NotReady;
    switch (op) {
    case api::Spawn: {
        api::Placement req;
        if (!unpack(input, n, req) || !validPose(req.pose, 1000000.f)) return Status::Invalid;
        if (req.object) {
            if (!(session.rights & MeshWrite)) return Status::Denied;
            if (auto s = checkAsset(session, req.object); s != Status::Ok) return s;
        }
        Object* free{};
        unsigned owned = 0;
        for (auto& o : objects) {
            if (!o.owner && !free) free = &o;
            if (o.owner == &store) ++owned;
        }
        if (!free || owned >= api::MaxPerMod) return Status::Limit;
        if (!ticket) return Status::Ok;
        Object next;
        next.owner = &store;
        next.session = &session;
        next.world = g_psw;
        next.serial = g_psw->serial;
        next.entity = ticket;
        next.pose = matrix(req.pose);
        if (req.object) {
            auto status = replaceMesh(session, next, req.object, ticket);
            if (status != Status::Ok) return status;
        }
        *free = std::move(next);
        return Status::Ok;
    }
    case api::Despawn:
    case api::Detach: {
        uint64_t handle{};
        if (!unpack(input, n, handle)) return Status::Invalid;
        auto* obj = find(&store, handle, op == api::Detach ? &Object::binding : &Object::entity);
        if (!obj) return Status::Stale;
        if (ticket) {
            if (op == api::Detach) detach(*obj);
            else remove(*obj);
        }
        return Status::Ok;
    }
    case api::Attach: {
        api::Attachment req;
        if (!unpack(input, n, req) || !validPose(req.local, 10000.f) || !validSocket(req)) return Status::Invalid;
        auto* child = find(&store, req.entity);
        auto* parent = find(&store, req.target);
        if (!child || !parent) return Status::Stale;
        if (child->parent) return Status::Conflict;
        for (auto* p = parent; p; p = p->parent) if (p == child) return Status::Conflict;
        auto* socket = req.socket[0] ? resolveSocket(*parent, req) : nullptr;
        if (req.socket[0] && !socket) return Status::Invalid;
        if (!ticket) return Status::Ok;
        child->parent = parent;
        child->binding = ticket;
        child->socket = socket;
        child->local = matrix(req.local);
        const auto status = updateTree(*child, parent->pose * child->anchor() * child->local);
        if (status != Status::Ok) detach(*child);
        return status;
    }
    case api::Bind: {
        api::Binding req;
        if (!unpack(input, n, req)) return Status::Invalid;
        auto* o = find(&store, req.entity);
        if (!o) return Status::Stale;
        for (const auto& child : objects)
            if (child.parent == o && child.socket) return Status::Conflict;
        if (!ticket) return checkAsset(session, req.asset);
        return replaceMesh(session, *o, req.asset, ticket);
    }
    case api::SetLod: {
        api::Lod req;
        if (!unpack(input, n, req) || !validLod(req)) return Status::Invalid;
        auto* o = find(&store, req.mesh, &Object::lease);
        if (!o) return Status::Stale;
        if (req.distantAsset && req.distantAsset == o->primary.asset) return Status::Conflict;
        if (!ticket) return req.distantAsset ? checkAsset(session, req.distantAsset) : Status::Ok;
        Mesh next;
        if (req.distantAsset) {
            auto status = cook(session, req.distantAsset, o, true, next);
            if (status != Status::Ok) return status;
        }
        o->distant = std::move(next);
        o->switchCm = req.switchCm;
        o->hideCm = req.hideCm;
        return Status::Ok;
    }
    case api::SetPartPose: {
        api::PartPose req;
        if (!unpack(input, n, req) || req.reserved || !validPose(req.delta, 2000.f)) return Status::Invalid;
        auto* o = find(&store, req.mesh, &Object::lease);
        if (!o) return Status::Stale;
        const auto& parts = o->primary.data->parts;
        if (std::none_of(parts.begin(), parts.end(), [&](const auto& p) { return p.gltfNode == req.node; }))
            return Status::Invalid;
        if (!ticket) return Status::Ok;
        for (const auto& node : o->primary.nodes) if (node.index == req.node) {
            auto& delta = o->deltas[node.index];
            const auto prior = delta;
            const auto pivot = glm::vec3(node.world[3]);
            delta = glm::translate(glm::mat4(1), pivot) * matrix(req.delta) * glm::translate(glm::mat4(1), -pivot);
            const auto status = updateTree(*o, o->pose);
            if (status != Status::Ok) delta = prior;
            return status;
        }
        return Status::Invalid;
    }
    case api::BindCollider: {
        api::Collider req;
        if (!unpack(input, n, req) || !validBox(req.box)) return Status::Invalid;
        auto* o = find(&store, req.entity);
        if (!o) return Status::Stale;
        return ticket ? bindBox(*o, req.box) : Status::Ok;
    }
    case api::SetPose: {
        api::Placement req;
        if (!unpack(input, n, req) || !validPose(req.pose, 1000000.f)) return Status::Invalid;
        auto* o = find(&store, req.object);
        if (!o) return Status::Stale;
        if (o->parent) return Status::Conflict;
        return ticket ? store.setTransform(req.object, matrix(req.pose)) : Status::Ok;
    }
    default: return Status::Unsupported;
    }
}
} // namespace

Status Store::prepare(Session& session, uint32_t op, const void* input, uint32_t n,
                      uint32_t m, std::vector<uint8_t>& bytes) {
    if (m != sizeof(api::Handle)) return Status::Invalid;
    auto status = process(*this, session, op, input, n, 0);
    if (status != Status::Ok) return status;
    const auto* p = static_cast<const uint8_t*>(input);
    bytes.assign(p, p + n);
    return status;
}

Status Store::commit(Session& session, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket) return Status::Invalid;
    return process(*this, session, op, bytes.data(), bytes.size(), ticket);
}

Status Store::query(Session& session, uint32_t op, const void* input, uint32_t n, void* out, uint32_t m) {
    if (op != api::GetPose) return Status::Unsupported;
    if (!(session.rights & EntityWrite)) return Status::Denied;
    uint64_t id;
    if (!out || m != sizeof(api::Pose) || !unpack(input, n, id)) return Status::Invalid;
    auto* o = find(this, id);
    if (!o) return Status::Stale;
    const auto pose = poseOf(o->pose);
    std::memcpy(out, &pose, sizeof pose);
    return Status::Ok;
}

void Store::clear() {
    for (auto& o : objects) if (o.owner == this) remove(o);
}

void Store::tick(Session&, float) {
    for (auto& o : objects) if (o.owner == this && !o.active()) remove(o);
    // Animation has advanced for this simulation step. A root owns the
    // traversal, so sockets follow in parent order regardless of spawn order.
    for (auto& o : objects) if (o.owner == this && !o.parent) updateTree(o, o.pose);
}
bool Store::owns(uint64_t id) const { return find(this, id) != nullptr; }
bool Store::transform(uint64_t id, glm::mat4& world) const {
    auto* o = find(this, id);
    if (!o) return false;
    world = o->pose;
    return true;
}
Status Store::setTransform(uint64_t id, const glm::mat4& world) {
    auto* o = find(this, id);
    if (!o) return Status::Stale;
    if (o->parent) return Status::Conflict;
    return updateTree(*o, world);
}
Status Store::despawn(uint64_t id) {
    auto* o = find(this, id);
    if (!o) return Status::Stale;
    remove(*o);
    return Status::Ok;
}
uint64_t Store::asset(uint64_t id) const {
    auto* o = find(this, id);
    return o ? o->primary.asset : 0;
}
std::shared_ptr<Model> Store::model(uint64_t id) const {
    auto* o = find(this, id);
    if (!o) o = find(this, id, &Object::lease);
    return o ? o->primary.data : nullptr;
}

DrawScope::DrawScope(SCENE& target, SW* world, glm::vec3 eye)
    : scene(target), initial(target.aglobset.size()) {
    for (const auto& o : objects) {
        if (!o.active() || o.world != world || !o.primary.data) continue;
        const auto center = glm::vec3(o.pose[3]);
        const float distance = glm::distance(eye, center);
        if (o.hideCm && distance >= o.hideCm) continue;
        const bool far = o.distant.data && distance >= o.switchCm;
        const auto& mesh = far ? o.distant : o.primary;
        SCENEGLOBSET draw;
        draw.pglobset = mesh.data->geometry;
        auto& globs = draw.pglobset->aglob;
        draw.fTransform = draw.fBounds = draw.fPosLight = true;
        draw.posBounds = draw.posLight = center;
        draw.sBoundsRadius = draw.pglobset->sRadius;
        draw.amatGlob.assign(globs.size(), o.pose);
        draw.afVisible.assign(globs.size(), 1);
        draw.apglInst.resize(globs.size());
        if (!far) {
            for (const auto& part : mesh.data->parts) {
                const auto& delta = o.deltas[part.gltfNode];
                for (auto i = part.first; i < part.end; ++i) {
                    draw.amatGlob[i] = o.pose * delta;
                    draw.sBoundsRadius = std::max(draw.sBoundsRadius,
                        globs[i].sRadius + glm::length(glm::vec3(delta[3])));
                }
            }
            o.session->animation.apply(*o.session, o.entity, draw);
        }
        draw.sRadiusLight = draw.sBoundsRadius;
        if (!globs.front().pgl) {
            SCENE upload;
            upload.aglobset.push_back(draw);
            BuildSceneGpu(upload);
        }
        if (!globs.front().pgl) continue;
        if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
        scene.aglobset.push_back(std::move(draw));
    }
}

DrawScope::~DrawScope() {
    while (scene.aglobset.size() > initial) scene.aglobset.pop_back();
}
} // namespace slyforge::commands::sceneApi
