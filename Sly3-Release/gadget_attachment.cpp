#include "gadget_attachment.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR) || defined(CANE_GADGET_GLB_ONLY)
#include "actor.h"
#include "bone.h"
#include "core/model.h"
#include "modgadget.h"
#include "po.h"
#include "render.h"
#include "rigid_mod_model.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "rigid_pose.h"
#endif
#include "scene.h"
#include "step.h"
#include "sw.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

void InvalidateSceneLookups();  // emitter.cpp
extern int g_iframeMain;
#endif

namespace sly3
{
#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR) || defined(CANE_GADGET_GLB_ONLY)
struct MODGADGETATTACHMENT : MODRIGIDMODEL
{
    int joint = 0;
    glm::mat4 local{1.0f};
};

namespace
{
namespace model = cane::editor::model;
constexpr std::size_t kMaxGadgetTriangles = 16384, kMaxGadgetParts = 64;

template<glm::length_t n>
bool Finite(const glm::vec<n, float>& v)
{
    for (glm::length_t i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}

bool Bounded(const std::array<float, 3>& values, float limit)
{
    return std::all_of(values.begin(), values.end(), [limit](float value) {
        return std::isfinite(value) && std::abs(value) <= limit;
    });
}

uint32_t RgbaOf(const glm::vec4& color, float rgbScale, uint32_t alpha)
{
    if (!Finite(color)) throw std::runtime_error("invalid GLB vertex or material color");
    uint32_t rgba = alpha << 24;
    for (unsigned c = 0; c < 3; ++c)
    {
        const float linear = std::clamp(color[c], 0.0f, 1.0f);
        const float srgb = linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        rgba |= uint32_t(std::lround(rgbScale * srgb)) << (8 * c);
    }
    return rgba;
}

void FillTextures(MODRIGIDMODEL& attachment, model::Scene& glb)
{
    attachment.bitmaps.resize(glb.images.size());
    for (std::size_t i = 0; i < glb.images.size(); ++i)
    {
        auto& image = glb.images[i];
        for (std::size_t a = 3; a < image.rgba.size(); a += 4) image.rgba[a] = 128;
        BMP& bitmap = attachment.bitmaps[i];
        bitmap.dx = uint16_t(image.w);
        bitmap.dy = uint16_t(image.h);
        bitmap.psm = 0;
        bitmap.cb = uint32_t(image.rgba.size());
        bitmap.pab = std::make_shared<const std::vector<uint8_t>>(std::move(image.rgba));
    }

    attachment.shaders.resize(glb.materials.size() + 1);
    for (std::size_t i = 0; i < attachment.shaders.size(); ++i)
    {
        SHD& shader = attachment.shaders[i];
        SHDPASS pass;
        pass.test = 0x50000;
        pass.fTextured = false;
        pass.fBlend = false;
        const auto* material = i < glb.materials.size() ? &glb.materials[i] : nullptr;
        if (material && material->image >= 0)
        {
            TEX texture;
            texture.pshd = &shader;
            texture.apbmp.push_back(&attachment.bitmaps.at(std::size_t(material->image)));
            texture.apclut.push_back(nullptr);
            shader.atex.push_back(std::move(texture));
            shader.cframe = 1;
            pass.fTextured = true;
        }
        // Forward-lit surfaces use the game's two vertex contributions: light/shadow and additive material colour.
        shader.shdk = 1;
        shader.argba[0] = 0xFFFFFFFFu;
        shader.apass.push_back(pass);
        pass.icolor = 1;
        pass.alpha = 0x48;
        pass.fBlend = true;
        pass.fFogBlack = true;
        shader.apass.push_back(pass);
        shader.cregs = int(shader.apass.size());
    }
}

void AddPrimitive(MODRIGIDMODEL& attachment, const model::Scene& glb, const model::Primitive& primitive)
{
    auto& geometry = *attachment.geometry;
    const auto* material = primitive.material >= 0 ? &glb.materials.at(std::size_t(primitive.material)) : nullptr;
    if (material && material->blend) throw std::runtime_error("use opaque GLB materials for this attachment");
    const bool textured = material && material->image >= 0;
    if (textured && primitive.uv.size() != primitive.pos.size())
        throw std::runtime_error("textured attachment parts need TEXCOORD_0");

    GLOB glob;
    glob.rp3 = 3;
    glob.rp = Rp2FromRp3(glob.rp3);
    glob.rtck = -1;
    glob.uFog = 1.0f;
    glob.sMRD = 1e10f;
    glob.fDraw = true;
    glob.grfMesh = 1;
    glob.grfMesh3 = 1;
    if (material && material->doubleSided) { glob.grfMesh |= 0x10; glob.grfMesh3 |= 0x80; }
    float r2 = 0.0f;
    glob.avtx.reserve(primitive.pos.size());
    for (std::size_t i = 0; i < primitive.pos.size(); ++i)
    {
        const glm::vec3& pos = primitive.pos[i];
        if (!Finite(pos) || glm::length(pos) > 10.0f) throw std::runtime_error("keep GLB vertices within 10 metres of the origin");
        VTXGLOB v;
        v.pos = glm::vec3(kSlyFromGlb * glm::vec4(pos, 1));
        r2 = std::max(r2, glm::dot(v.pos, v.pos));
        v.normal = glm::vec3(0, 0, 1);
        if (primitive.nrm.size() == primitive.pos.size())
        {
            const auto& normal = primitive.nrm[i];
            if (!Finite(normal)) throw std::runtime_error("invalid GLB normal");
            if (glm::length(normal) > 0.0001f) v.normal = glm::normalize(glm::mat3(kSlyFromGlb) * normal);
        }
        v.uv = primitive.uv.size() == primitive.pos.size() ? primitive.uv[i] : glm::vec2(0);
        if (!Finite(v.uv)) throw std::runtime_error("invalid GLB texture coordinates");
        const glm::vec4 base = material ? material->base : glm::vec4(1);
        const glm::vec4 vertex = primitive.color.size() == primitive.pos.size() ? primitive.color[i] : glm::vec4(1);
        v.rgbaSrc = RgbaOf(base * vertex, 255.0f, 255);
        // A newly uploaded mesh has an opaque fallback until the first simulation lighting update.
        v.rgbaA = RgbaOf(base * vertex, textured ? 128.0f : 255.0f, 128);
        v.fUnbaked = 1;
        glob.avtx.push_back(v);
    }
    glob.aindex = primitive.idx;
    if (std::any_of(glob.aindex.begin(), glob.aindex.end(), [&](uint32_t i) { return i >= glob.avtx.size(); }))
        throw std::runtime_error("invalid GLB triangle index");
    glob.sRadius = std::sqrt(r2);
    geometry.sRadius = std::max(geometry.sRadius, glob.sRadius);
    SUBGLOB surface;
    surface.pshd = &attachment.shaders[material ? std::size_t(primitive.material) : glb.materials.size()];
    surface.cvtx = uint32_t(glob.avtx.size());
    surface.indexCount = uint32_t(glob.aindex.size());
    glob.asubglob.push_back(surface);
    geometry.aglob.push_back(std::move(glob));
}

void BuildRigidModel(MODRIGIDMODEL& target, model::Scene& glb)
{
    target.triangles = glb.triangles();
    target.geometry->aglob.reserve(glb.meshes.size());
    target.parts.reserve(glb.meshes.size());
    FillTextures(target, glb);
    for (const auto& mesh : glb.meshes)
    {
        const auto first = target.geometry->aglob.size();
        for (const auto& primitive : mesh.prims) AddPrimitive(target, glb, primitive);
        const auto end = target.geometry->aglob.size();
        if (first < end) target.parts.push_back({mesh.name, first, end, mesh.gltfNode});
    }
    if (target.geometry->aglob.empty()) throw std::runtime_error("GLB has no drawable parts");
}

glm::mat4 DrawnJoint(const ALO* player, const XF* joint, const SCENEGLOBSET& owner)
{
    // At higher render rates the native renderer draws interpolated bone matrices. Use the same one as Sly's mesh
    // when it exists, removing only the bind transform; use the live XF for a non-skinned anchor.
    if (const auto* bindings = PaabindOfAlo(player))
        for (std::size_t i = 0; i < owner.aamatBone.size() && i < bindings->size() && i < owner.afVisible.size(); ++i)
        {
            if (!owner.afVisible[i]) continue;
            const auto& matrices = owner.aamatBone[i];
            const auto& bind = (*bindings)[i];
            for (std::size_t k = 0; k < bind.size() && k < matrices.size(); ++k)
                if (bind[k].pxfBone == joint && std::abs(glm::determinant(bind[k].matBind)) > 0.00001f)
                    return matrices[k] * glm::inverse(bind[k].matBind);
        }
    return joint->matWorld;
}
}

#ifndef CANE_GADGET_GLB_ONLY
std::shared_ptr<MODRIGIDMODEL> ReadVehicleModModel(const std::filesystem::path& path, std::string& error)
{
    try
    {
        model::Scene glb;
        constexpr std::size_t kMaxVehicleTriangles = 131072, kMaxVehicleParts = 2048;
        std::vector<model::VehicleDoorClip> doors;
        if (!model::loadVehicleGlb(path, kMaxVehicleTriangles, kMaxVehicleParts, glb, doors, error)) return {};
        auto result = std::make_shared<MODRIGIDMODEL>();
        BuildRigidModel(*result, glb);
        const auto basis = glm::quat_cast(glm::mat3(kSlyFromGlb) * 0.01f);
        const auto basisInverse = glm::conjugate(basis);
        result->doors.reserve(doors.size());
        for (auto& door : doors)
            result->doors.push_back({std::move(door.hinge), std::move(door.name), std::move(door.parts),
                glm::vec3(kSlyFromGlb * glm::vec4(door.pivot, 1)), glm::normalize(basis * door.closed * basisInverse),
                glm::normalize(basis * door.open * basisInverse), door.duration});
        return result;
    }
    catch (const std::exception& issue)
    {
        error = issue.what();
        return {};
    }
}
#endif

std::shared_ptr<const MODGADGETATTACHMENT> ReadGadgetAttachment(const std::filesystem::path& path, int joint,
    const std::array<float, 3>& offset, const std::array<float, 3>& rotation, float scale, std::string& error)
{
    if (joint < 0 || joint > 255 || !Bounded(offset, 3.0f) || !Bounded(rotation, 360.0f)
        || !std::isfinite(scale) || scale < 0.05f || scale > 4.0f)
    {
        error = "invalid attachment transform";
        return {};
    }
    try
    {
        model::Scene glb;
        if (!model::loadOpaqueStaticGlb(path, kMaxGadgetTriangles, kMaxGadgetParts, glb, error)) return {};
        auto attachment = std::make_shared<MODGADGETATTACHMENT>();
        attachment->joint = joint;
        glm::mat4 transform = glm::translate(glm::mat4(1), glm::make_vec3(offset.data()));
        for (int axis = 2; axis >= 0; --axis)
        {
            glm::vec3 direction(0);
            direction[axis] = 1;
            transform = glm::rotate(transform, glm::radians(rotation[std::size_t(axis)]), direction);
        }
        attachment->local = kSlyFromGlb * glm::scale(transform, glm::vec3(scale)) * glm::inverse(kSlyFromGlb);
        BuildRigidModel(*attachment, glb);
        return attachment;
    }
    catch (const std::exception& issue)
    {
        error = issue.what();
        return {};
    }
}

#ifdef SLY_RUNTIME_BEHAVIOR
std::shared_ptr<MODRIGIDMODEL> BuildPackageModel(model::Scene& glb)
{
    auto result = std::make_shared<MODRIGIDMODEL>();
    BuildRigidModel(*result, glb);
    return result;
}

std::shared_ptr<MODRIGIDMODEL> ReadTestObjectModel(const std::filesystem::path& path)
{
    model::Scene glb;
    std::string error;
    if (!model::loadOpaqueStaticGlb(path, 32768, 256, glb, error)) throw std::runtime_error(error);
    return BuildPackageModel(glb);
}

std::shared_ptr<MODRIGIDMODEL> ReadTestObjectPreview(const std::filesystem::path& path, bool ground)
{
    model::Scene glb;
    std::string error;
    if (!model::loadOpaquePreviewGlb(path, glb, error)) throw std::runtime_error(error);
    // Work on this session's decoded positions only. Keep the editor's orientation,
    // recenter the hull or airframe and keep it in range of the chase camera.
    glm::vec3 low(11.f), high(-11.f);
    for (const auto& mesh : glb.meshes)
        for (const auto& prim : mesh.prims)
            for (const auto& p : prim.pos) {
                if (!Finite(p) || glm::length(p) > 10.f) throw std::runtime_error("invalid object preview position");
                low = glm::min(low, p);
                high = glm::max(high, p);
            }
    const auto size = high - low;
    const float span = std::max({size.x, size.y, size.z});
    if (span < .0001f) throw std::runtime_error("empty object preview bounds");
    const auto center = (low + high) * .5f;
    // The road renderer fits the exact input proportions to the driver's chassis.
    const float scale = ground ? 1.f : std::clamp(span, 1.f, 8.f) / span;
    for (auto& mesh : glb.meshes)
        for (auto& prim : mesh.prims)
            for (auto& p : prim.pos) p = (p - center) * scale;
    auto result = std::make_shared<MODRIGIDMODEL>();
    BuildRigidModel(*result, glb);
    return result;
}

RigidPose::RigidPose(const MODRIGIDMODEL& model, std::span<const unsigned> nodes)
{
    groups.reserve(nodes.size());
    for (const auto node : nodes)
    {
        const auto part = std::find_if(model.parts.begin(), model.parts.end(),
            [node](const auto& item) { return item.gltfNode == node; });
        if (part == model.parts.end())
            throw std::runtime_error("no drawable GLB mesh at node " + std::to_string(node));
        auto& group = groups.emplace_back(Group{node, {}});
        for (auto i = part->first; i < part->end; ++i)
        {
            if (model.sourcePrimitives.empty()) group.batches.push_back(i);
            else
            {
                // Selected vehicle nodes have private batches. A merged batch
                // must receive the delta once even when it has many primitives.
                const auto& range = model.sourcePrimitives.at(i);
                if (!range.firstIndex) group.batches.push_back(range.glob);
            }
        }
        if (group.batches.empty()) throw std::runtime_error("missing render batch for GLB node " + std::to_string(node));
    }
}

std::shared_ptr<const RigidPose> BindGadgetPose(const MODGADGETATTACHMENT& attachment,
                                               const slyforge::behavior::PartLayout& layout)
{
    using namespace slyforge::behavior;
    if (!valid(Header{Ability, ModelLayout}, layout)) throw std::runtime_error("invalid ability part layout");
    return std::make_shared<const RigidPose>(attachment, std::span(layout.nodes, layout.count));
}

void RigidPose::Apply(SCENEGLOBSET& draw, const std::string& key, const slyforge::behavior::PoseResult& pose) const
{
    static const bool trace = std::getenv("SLY3_PART_POSE_TRACE") != nullptr;
    const auto native = [](slyforge::behavior::PoseVector v) {
        return glm::mat3(kSlyFromGlb) * glm::vec3(v.x, v.y, v.z);
    };
    for (unsigned i = 0; i < pose.count; ++i)
    {
        const auto& part = pose.parts[i];
        const auto group = std::find_if(groups.begin(), groups.end(),
            [&](const auto& item) { return item.node == part.node; });
        if (group == groups.end()) continue;
        // Static GLB vertices already include their authored node transforms.
        // Rotate in model space before the native wheel, door or joint pose.
        const auto pivot = native(part.pivot);
        const auto offset = native(part.offset);
        glm::mat4 delta(1);
        if (part.degrees != 0.f)
            delta = glm::rotate(delta, glm::radians(part.degrees), glm::normalize(native(part.axis)));
        delta[3] = glm::vec4(offset + (pivot - glm::mat3(delta) * pivot), 1);
        float error = 0, movement = 0;
        for (auto index : group->batches)
        {
            const auto& glob = draw.pglobset->aglob[index];
            const auto base = draw.amatGlob[index];
            auto& posed = draw.amatGlob[index];
            posed = base * delta;
            draw.sBoundsRadius = std::max(draw.sBoundsRadius,
                glm::distance(draw.posBounds, glm::vec3(posed[3])) + glob.sRadius * draw.sDrawScale);
            if (trace)
            {
                error = std::max(error, glm::length(glm::vec3(posed * glm::vec4(pivot, 1)
                                                            - base * glm::vec4(pivot + offset, 1))));
                const auto difference = posed - base;
                for (const auto& v : glob.avtx)
                    movement = std::max(movement, glm::length(glm::vec3(difference * glm::vec4(v.pos, 1))));
            }
        }
        if (trace)
            std::printf("part pose: frame=%d key=%s node=%u degrees=%.5f batches=%zu pivotErrorCm=%.6f movementCm=%.5f\n",
                        g_iframeMain, key.c_str(), part.node, part.degrees, group->batches.size(), error, movement);
    }
}
#endif

GadgetAttachmentDrawScope::GadgetAttachmentDrawScope(SCENE& scene, const std::vector<ALO*>& actors, SW* world) : m_scene(scene)
{
    if (GadgetDefinitions().empty()) return;
    LO* entity = PloPoCurrent(world);
    if (!entity) return;
    const auto* definition = PEquippedGadget(dynamic_cast<ACTOR*>(PstepFromLo(entity)));
    if (!definition || !definition->attachment) return;
    const auto it = std::find(actors.begin(), actors.end(), entity);
    if (it == actors.end()) return;
    const std::size_t index = std::size_t(it - actors.begin());
    if (index >= scene.aglobset.size()) return;
    const SCENEGLOBSET& owner = scene.aglobset[index];
    if (owner.gAlpha <= 0.0f || std::none_of(owner.afVisible.begin(), owner.afVisible.end(), [](uint8_t visible) { return visible != 0; }))
        return;
    const ALO* player = *it;
    const auto& attachment = *definition->attachment;
    if (std::size_t(attachment.joint) >= player->axf.size()) return;
    const XF* joint = player->axf[std::size_t(attachment.joint)].get();
    if (!joint) return;
    const glm::mat4 pose = DrawnJoint(player, joint, owner) * attachment.local;
    for (glm::length_t c = 0; c < 4; ++c)
        if (!Finite(pose[c])) return;

    auto& mesh = *attachment.geometry;
    SCENEGLOBSET instance;
    instance.pglobset = attachment.geometry;
    instance.fTransform = instance.fBounds = true;
    instance.fForeground = owner.fForeground;
    instance.gAlpha = owner.gAlpha;
    instance.gAlpha2 = owner.gAlpha2;
    instance.irtgt = owner.irtgt;
    instance.posBounds = glm::vec3(pose[3]);
    instance.sDrawScale = std::max({glm::length(glm::vec3(pose[0])), glm::length(glm::vec3(pose[1])), glm::length(glm::vec3(pose[2]))});
    instance.sBoundsRadius = mesh.sRadius * instance.sDrawScale;
    instance.sMRD = owner.sMRD;
    instance.fPosLight = owner.fPosLight;
    instance.posLight = owner.posLight;
    instance.sRadiusLight = owner.sRadiusLight;
    instance.apglInst.resize(mesh.aglob.size()); // One attachment instance, with no private copy of its geometry.
    instance.amatGlob.assign(mesh.aglob.size(), pose);
    instance.afVisible.assign(mesh.aglob.size(), 1);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (definition->pose)
        if (const auto* delta = slyforge::currentPose(slyforge::behavior::Ability, definition->key))
            definition->pose->Apply(instance, definition->key, *delta);
#endif
    if (!mesh.aglob.front().pgl)
    {
        SCENE upload;
        upload.aglobset.push_back(instance);
        BuildSceneGpu(upload);
    }
    if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
    scene.aglobset.push_back(std::move(instance));
    m_appended = true;
    if (static const bool s_trace = std::getenv("SLY3_JETPACK_ATTACHMENT_TRACE") != nullptr; s_trace)
        std::printf("jetpack model: frame=%d %s oid=%d xf=%d triangles=%zu pos=%.2f,%.2f,%.2f\n", g_iframeMain,
                    definition->key.c_str(), player->oid, attachment.joint, attachment.triangles, pose[3].x, pose[3].y, pose[3].z);
}

GadgetAttachmentDrawScope::~GadgetAttachmentDrawScope()
{
    if (m_appended) m_scene.aglobset.pop_back();
}
#else
std::shared_ptr<const MODGADGETATTACHMENT> ReadGadgetAttachment(const std::filesystem::path&, int,
    const std::array<float, 3>&, const std::array<float, 3>&, float, std::string& error)
{
    error = "this runtime does not include GLB attachment support";
    return {};
}

GadgetAttachmentDrawScope::GadgetAttachmentDrawScope(SCENE& scene, const std::vector<ALO*>&, SW*) : m_scene(scene) {}
GadgetAttachmentDrawScope::~GadgetAttachmentDrawScope() = default;
#endif

bool CheckGadgetAttachment(const std::filesystem::path& path, std::string& error)
{
    return bool(ReadGadgetAttachment(path, 37, {}, {}, 1.0f, error));
}
}
