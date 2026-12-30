#include "modcharacter3.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "actor.h"
#include "bone.h"
#include "gadget.h"
#include "game/sly3.h"
#include "glob.h"
#include "lo.h"
#include "po.h"
#include "shd.h"
#include "scene.h"
#include "sly.h"
#include "sw.h"
#include "core/model.h"
#include "../platform/platform.h"
#include "../Libraries/cgltf/cgltf.h"

#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#endif

namespace sly3 {

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
namespace {

constexpr std::size_t kMaxFile = 32 * 1024 * 1024;
constexpr std::size_t kMaxTriangles = 48000;
constexpr std::size_t kMaxParts = 256;
constexpr int kMaxTexture = 1024;
constexpr std::size_t kMaxImageBytes = 32 * 1024 * 1024;
constexpr std::string_view kStock = "stock";

struct RigBone { int slot = -1; glm::mat4 inverseBind{1}; };
struct Part { GLOB glob; std::vector<RigBone> bones; };

struct RotationTrack
{
    int slot = -1;
    bool step = false;
    std::vector<float> times;
    std::vector<glm::quat> offsets;
};

struct Model
{
    bool authoredPose = false;
    std::vector<Part> parts;
    std::map<const cgltf_material*, std::unique_ptr<SHD>> shaders;
    std::map<const cgltf_image*, std::unique_ptr<BMP>> bitmaps;
    std::size_t triangles = 0;
    std::size_t vertices = 0;
    std::size_t imageBytes = 0;
    std::vector<RotationTrack> idleTracks;
    float idleDuration = 0;
};

using Bytes = std::vector<uint8_t>;
Bytes ReadFile(const std::filesystem::path& path, std::size_t limit)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input ? std::streamoff(input.tellg()) : -1;
    if (size <= 0 || size > std::streamoff(limit)) throw std::runtime_error("File missing, empty or over its size limit: " + cane::utf8(path.filename()));
    Bytes bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size)) throw std::runtime_error("Cannot read " + cane::utf8(path.filename()));
    return bytes;
}

bool ValidId(std::string_view id)
{
    return !id.empty() && id.size() <= 64 && id != kStock && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

int SlotOf(const cgltf_node& node)
{
    std::string_view name = node.name ? node.name : "";
    for (const std::string_view prefix : {"Sly_XF_", "PAL_XF_", "USA_XF_"})
        if (name.starts_with(prefix))
        {
            name.remove_prefix(prefix.size());
            int slot = -1;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), slot);
            if (parsed.ec == std::errc{} && parsed.ptr == name.data() + name.size() && slot >= 0 && slot < 4096) return slot;
        }
    throw std::runtime_error("A weighted joint needs its original Sly transform name, such as Sly_XF_73");
}

// GLTF metres (X right, Y up), game centimetres (X right, Z up). Carry the same basis into each skin's bind matrices.
constexpr glm::mat4 kToGame({100,0,0,0}, {0,0,100,0}, {0,-100,0,0}, {0,0,0,1});

template<class T> bool Finite(const T& v)
{
    for (glm::length_t i = 0; i < v.length(); ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}

BMP* LoadImage(Model& model, const cgltf_image& image)
{
    if (auto i = model.bitmaps.find(&image); i != model.bitmaps.end()) return i->second.get();
    const auto* view = image.buffer_view;
    auto* bytes = view ? cgltf_buffer_view_data(view) : nullptr;
    cane::editor::model::Image pixels;
    if (!bytes || !cane::editor::model::loadEmbeddedImage(bytes, view->size, kMaxTexture, pixels))
        throw std::runtime_error("Use embedded PNG or JPEG textures up to 1024 pixels per side");
    model.imageBytes += pixels.rgba.size();
    if (model.imageBytes > kMaxImageBytes) throw std::runtime_error("Player model textures exceed 32 MiB decoded");
    // The renderer's PS2 texture alpha uses 0x80 for 1.0. RGB bytes are already in upload order.
    for (std::size_t i = 3; i < pixels.rgba.size(); i += 4) pixels.rgba[i] = uint8_t((uint32_t(pixels.rgba[i]) + 1) / 2);
    auto bitmap = std::make_unique<BMP>();
    bitmap->dx = uint16_t(pixels.w); bitmap->dy = uint16_t(pixels.h);
    bitmap->psm = 0; bitmap->cb = uint32_t(pixels.rgba.size());
    bitmap->pab = std::make_shared<const Bytes>(std::move(pixels.rgba));
    return model.bitmaps.emplace(&image, std::move(bitmap)).first->second.get();
}

SHD* Shader(Model& model, const cgltf_material* material)
{
    if (auto i = model.shaders.find(material); i != model.shaders.end()) return i->second.get();
    auto shader = std::make_unique<SHD>();
    SHDPASS pass;
    pass.test = 0x50000;
    pass.fTextured = false;
    pass.fBlend = false;
    if (material && material->alpha_mode == cgltf_alpha_mode_blend)
        throw std::runtime_error("Player GLB materials support opaque and alpha mask, not alpha blending");
    if (material && material->alpha_mode == cgltf_alpha_mode_mask)
        pass.test |= 1 | (5 << 1) | (uint64_t(std::clamp(material->alpha_cutoff, 0.0f, 1.0f) * 128) << 4);
    if (material && material->has_pbr_metallic_roughness)
    {
        const auto& view = material->pbr_metallic_roughness.base_color_texture;
        if (view.texture)
        {
            if (!view.texture->image || view.texcoord != 0 || view.has_transform)
                throw std::runtime_error("Use an embedded base-colour image with TEXCOORD_0");
            TEX texture;
            texture.pshd = shader.get();
            texture.apbmp.push_back(LoadImage(model, *view.texture->image));
            texture.apclut.push_back(nullptr);
            if (const auto* sampler = view.texture->sampler)
                texture.grftex = (sampler->wrap_s == 33071 ? 1 : 0) | (sampler->wrap_t == 33071 ? 2 : 0);
            shader->atex.push_back(std::move(texture));
            shader->cframe = 1;
            pass.fTextured = true;
        }
    }
    shader->apass.push_back(pass);
    shader->cregs = 1;
    return model.shaders.emplace(material, std::move(shader)).first->second.get();
}

const cgltf_accessor* Attribute(const cgltf_primitive& primitive, cgltf_attribute_type type)
{
    for (std::size_t i = 0; i < primitive.attributes_count; ++i)
        if (primitive.attributes[i].type == type && primitive.attributes[i].index == 0) return primitive.attributes[i].data;
    return nullptr;
}

void AddPrimitive(Model& model, const cgltf_primitive& primitive, const cgltf_skin& skin)
{
    const auto* positions = Attribute(primitive, cgltf_attribute_type_position);
    const auto* normals = Attribute(primitive, cgltf_attribute_type_normal);
    const auto* uvs = Attribute(primitive, cgltf_attribute_type_texcoord);
    const auto* joints = Attribute(primitive, cgltf_attribute_type_joints);
    const auto* weights = Attribute(primitive, cgltf_attribute_type_weights);
    if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count != 0 || primitive.has_draco_mesh_compression)
        throw std::runtime_error("Use ordinary GLB triangles without morph targets or Draco");
    if (model.authoredPose)
        for (std::size_t i = 0; i < primitive.attributes_count; ++i)
            if (primitive.attributes[i].type == cgltf_attribute_type_weights && primitive.attributes[i].index > 0)
                throw std::runtime_error("Player poses support up to four influences per vertex");
    if (!positions || !normals || !joints || !weights || !skin.inverse_bind_matrices || skin.joints_count > 127)
        throw std::runtime_error("Player meshes need normals, a skin with 1–127 joints, weights and inverse bind matrices");
    const std::size_t indexCount = primitive.indices ? primitive.indices->count : positions->count;
    if (indexCount < 3 || indexCount % 3 || positions->count > 3 * kMaxTriangles - model.vertices || indexCount / 3 > kMaxTriangles - model.triangles
        || model.parts.size() >= kMaxParts)
        throw std::runtime_error("Player model exceeds the size or triangle limit");
    Part part;
    GLOB& glob = part.glob;
    glob.avtx.resize(positions->count);
    std::vector<int> bound(skin.joints_count, -1);
    const auto invAxes = glm::inverse(kToGame);
    glm::vec4 colour(1);
    if (primitive.material && primitive.material->has_pbr_metallic_roughness)
        colour = glm::make_vec4(primitive.material->pbr_metallic_roughness.base_color_factor);
    if (!Finite(colour)) throw std::runtime_error("Invalid base colour");
    uint32_t rgba = 0;
    for (unsigned c = 0; c < 4; ++c) rgba |= uint32_t(std::lround(128 * std::clamp(colour[c], 0.0f, 1.0f))) << (8 * c);
    float radius = 0;
    for (std::size_t i = 0; i < glob.avtx.size(); ++i)
    {
        glm::vec3 pos, normal;
        glm::vec2 uv(0);
        glm::vec4 weight;
        cgltf_uint slots[4]{};
        if (!cgltf_accessor_read_float(positions, i, &pos.x, 3) || !Finite(pos) || glm::length(pos) > 10
            || !cgltf_accessor_read_float(normals, i, &normal.x, 3) || !Finite(normal) || glm::length(normal) < 0.001f
            || (uvs && (!cgltf_accessor_read_float(uvs, i, &uv.x, 2) || !Finite(uv)))
            || !cgltf_accessor_read_uint(joints, i, slots, 4) || !cgltf_accessor_read_float(weights, i, &weight.x, 4)
            || !Finite(weight) || glm::any(glm::lessThan(weight, glm::vec4(0))) || glm::any(glm::greaterThan(weight, glm::vec4(1))))
            throw std::runtime_error("Invalid GLB vertex, normal, UV or skin weights");
        const float total = (weight.x + weight.y) + (weight.z + weight.w);
        if (total < 0.001f) throw std::runtime_error("A player vertex has no bone weight");
        VTXGLOB& v = glob.avtx[i];
        v.pos = glm::vec3(kToGame * glm::vec4(pos, 1));
        radius = std::max(radius, glm::length(v.pos));
        v.normal = glm::normalize(glm::mat3(kToGame) * normal);
        v.uv = uv;
        v.rgbaA = v.rgbaB = v.rgbaSrc = rgba;
        float accumulated = 0;
        int nextByte = 0;
        for (int w = 0; w < 4; ++w)
        {
            if (weight[w] == 0) continue;
            if (slots[w] >= skin.joints_count) throw std::runtime_error("A skin weight names a missing joint");
            const auto jointIndex = slots[w];
            int& local = bound[jointIndex];
            if (local < 0)
            {
                RigBone bone;
                bone.slot = model.authoredPose ? 2 : SlotOf(*skin.joints[jointIndex]);
                if (!cgltf_accessor_read_float(skin.inverse_bind_matrices, jointIndex, glm::value_ptr(bone.inverseBind), 16))
                    throw std::runtime_error("A joint has no inverse bind matrix");
                for (int column = 0; column < 4; ++column)
                    if (!Finite(bone.inverseBind[column])) throw std::runtime_error("Invalid inverse bind matrix");
                const float determinant = glm::determinant(glm::mat3(bone.inverseBind));
                if (!std::isfinite(determinant) || std::abs(determinant) < 0.00001f || glm::length(glm::vec3(bone.inverseBind[3])) > 15)
                    throw std::runtime_error("Invalid inverse bind transform");
                if (model.authoredPose)
                {
                    // A source rig's numeric slots are unrelated to the player's animation palette.
                    // Skin in GLB space, then attach the resulting pose to the player's object frame.
                    glm::mat4 world(1);
                    cgltf_node_transform_world(skin.joints[jointIndex], glm::value_ptr(world));
                    bone.inverseBind = world * bone.inverseBind;
                    for (int c = 0; c < 4; ++c)
                        if (!Finite(bone.inverseBind[c]) || glm::length(glm::vec3(bone.inverseBind[c])) > (c == 3 ? 15.f : 10.f)
                            || std::abs(bone.inverseBind[c].w - (c == 3 ? 1.f : 0.f)) > .0001f)
                            throw std::runtime_error("Invalid player pose transform");
                    if (std::abs(glm::determinant(glm::mat3(bone.inverseBind))) < .00001f)
                        throw std::runtime_error("Singular player pose transform");
                }
                bone.inverseBind = kToGame * bone.inverseBind * invAxes;
                local = int(part.bones.size());
                part.bones.push_back(bone);
            }
            v.abone[w] = uint8_t(local);
            accumulated += weight[w] / total;
            const int end = std::clamp(int(std::lround(accumulated * 255)), nextByte, 255);
            v.aw[w] = uint8_t(end - nextByte);
            nextByte = end;
        }
    }
    glob.aindex.reserve(indexCount);
    for (std::size_t i = 0; i < indexCount; ++i)
    {
        const std::size_t vertex = primitive.indices ? cgltf_accessor_read_index(primitive.indices, i) : i;
        if (vertex >= glob.avtx.size()) throw std::runtime_error("Player GLB has an invalid triangle index");
        glob.aindex.push_back(uint32_t(vertex));
    }
    glob.cbone = int8_t(part.bones.size());
    glob.sRadius = radius;
    glob.rtck = -1;
    glob.fDraw = true;
    glob.grfMesh = primitive.material && primitive.material->double_sided ? 0x10 : 0;
    glob.grfMesh3 = glob.grfMesh ? 0x80 : 0;
    for (const auto& bone : part.bones) glob.abone.push_back({0, int16_t(bone.slot)});
    SUBGLOB surface;
    surface.pshd = Shader(model, primitive.material);
    if (surface.pshd->apass[0].fTextured && !uvs) throw std::runtime_error("Textured player meshes need TEXCOORD_0");
    surface.cvtx = uint32_t(glob.avtx.size());
    surface.indexCount = uint32_t(indexCount);
    glob.asubglob.push_back(surface);
    model.triangles += indexCount / 3;
    model.vertices += positions->count;
    model.parts.push_back(std::move(part));
}

glm::quat Quaternion(const glm::vec4& xyzw)
{
    const float length = glm::length(xyzw);
    if (!std::isfinite(length) || length < 0.0001f) throw std::runtime_error("Invalid idle rotation quaternion");
    return glm::quat(xyzw.w, xyzw.x, xyzw.y, xyzw.z) / length;
}

void ReadIdleClip(Model& model, const cgltf_data& document, const std::string& name)
{
    const cgltf_animation* clip = nullptr;
    for (std::size_t i = 0; i < document.animations_count; ++i)
        if (document.animations[i].name && name == document.animations[i].name)
        {
            if (clip) throw std::runtime_error("More than one GLB clip has the chosen idle animation name");
            clip = &document.animations[i];
        }
    if (!clip || !clip->channels_count || clip->channels_count > 64)
        throw std::runtime_error("The named idle clip must contain 1–64 rotation tracks");
    std::size_t keyCount = 0;
    for (std::size_t i = 0; i < clip->channels_count; ++i)
    {
        const auto& channel = clip->channels[i];
        const auto* sampler = channel.sampler;
        if (!channel.target_node || channel.target_node->has_matrix || channel.target_path != cgltf_animation_path_type_rotation
            || !sampler || (sampler->interpolation != cgltf_interpolation_type_linear && sampler->interpolation != cgltf_interpolation_type_step)
            || !sampler->input || !sampler->output || !sampler->input->count || sampler->input->count != sampler->output->count
            || sampler->input->count > 8192 - keyCount)
            throw std::runtime_error("Idle clips use LINEAR or STEP joint rotations in TRS nodes, up to 8192 keys");
        RotationTrack track;
        track.slot = SlotOf(*channel.target_node);
        if (track.slot <= 2 || std::any_of(model.idleTracks.begin(), model.idleTracks.end(), [&](const RotationTrack& other) {
            return other.slot == track.slot;
        })) throw std::runtime_error("Idle clips cannot rotate the root records XF 0–2 or target a joint twice");
        const glm::quat rest = channel.target_node->has_rotation
            ? Quaternion(glm::make_vec4(channel.target_node->rotation)) : glm::quat(1, 0, 0, 0);
        track.step = sampler->interpolation == cgltf_interpolation_type_step;
        for (std::size_t k = 0; k < sampler->input->count; ++k)
        {
            float t = 0;
            glm::vec4 q;
            if (!cgltf_accessor_read_float(sampler->input, k, &t, 1) || !(t >= 0 && t <= 60)
                || (!track.times.empty() && t <= track.times.back()) || !cgltf_accessor_read_float(sampler->output, k, &q.x, 4))
                throw std::runtime_error("Idle key times must increase from 0 to 60 seconds");
            track.times.push_back(t);
            track.offsets.push_back(glm::inverse(rest) * Quaternion(q));
        }
        keyCount += track.times.size();
        model.idleDuration = std::max(model.idleDuration, track.times.back());
        model.idleTracks.push_back(std::move(track));
    }
    if (model.idleDuration == 0) throw std::runtime_error("The selected idle clip has zero duration");
}

glm::quat SampleRotation(const RotationTrack& track, float time)
{
    const auto it = std::upper_bound(track.times.begin(), track.times.end(), time);
    if (it == track.times.begin()) return track.offsets.front();
    const std::size_t a = std::size_t(it - track.times.begin() - 1);
    if (it == track.times.end() || track.step) return track.offsets[a];
    const float fraction = (time - track.times[a]) / (track.times[a + 1] - track.times[a]);
    return glm::slerp(track.offsets[a], track.offsets[a + 1], fraction);
}

Model ReadModel(const std::filesystem::path& path, const std::string& idleAnimation, bool authoredPose)
{
    const auto bytes = ReadFile(path, kMaxFile);
    cgltf_options options{};
    cgltf_data* document = nullptr;
    if (cgltf_parse(&options, bytes.data(), bytes.size(), &document) != cgltf_result_success)
        throw std::runtime_error("Cannot parse the player GLB");
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> owned(document, cgltf_free);
    if (document->file_type != cgltf_file_type_glb || document->buffers_count != 1 || document->buffers[0].uri
        || document->nodes_count > 2048 || document->images_count > 64 || document->skins_count > 128
        || cgltf_load_buffers(&options, document, nullptr) != cgltf_result_success || cgltf_validate(document) != cgltf_result_success)
        throw std::runtime_error("Use a valid self-contained GLB with no external buffers");
    const auto* scene = document->scene ? document->scene : document->scenes_count ? &document->scenes[0] : nullptr;
    if (!scene) throw std::runtime_error("The player GLB has no active scene");
    Model model;
    model.authoredPose = authoredPose;
    if (authoredPose && !idleAnimation.empty()) throw std::runtime_error("A fixed player pose cannot use a native idle animation");
    std::vector<const cgltf_node*> pending(scene->nodes, scene->nodes + scene->nodes_count);
    std::vector<bool> visited(document->nodes_count);
    while (!pending.empty())
    {
        const auto* node = pending.back();
        pending.pop_back();
        const auto index = std::size_t(node - document->nodes);
        if (visited[index]) continue;
        visited[index] = true;
        for (std::size_t i = 0; i < node->children_count; ++i) pending.push_back(node->children[i]);
        if (!node->mesh) continue;
        if (!node->skin) throw std::runtime_error("Every active player mesh must be bound to the Sly rig");
        for (std::size_t i = 0; i < node->mesh->primitives_count; ++i) AddPrimitive(model, node->mesh->primitives[i], *node->skin);
    }
    if (model.parts.empty()) throw std::runtime_error("The player GLB has no skinned triangle meshes in the active scene");
    if (!idleAnimation.empty()) ReadIdleClip(model, *document, idleAnimation);
    return model;
}

} // namespace

struct SlyPlayerVariant::Data
{
    std::string id, name, idleAnimation;
    Model model;
    ALO* player = nullptr;
    uint32_t worldSerial = 0;
    std::weak_ptr<const GLOBSET> applied;
    std::vector<std::vector<GLOBBONEBIND>> nativeBindings;
    std::vector<std::vector<GLOBBONEBIND>> posedBindings;
    std::unordered_map<const XF*, std::size_t> slotByTransform;
    std::vector<glm::mat4> localOffsets, worldOffsets;
    std::vector<uint8_t> resolved;
    float idleStart = -1;

    const glm::mat4& WorldOffset(std::size_t slot)
    {
        if (resolved[slot]) return worldOffsets[slot];
        resolved[slot] = 1;
        const XF& xf = *player->axf[slot];
        const auto parent = slotByTransform.find(xf.pxfRef);
        const glm::mat4 parentOffset = parent == slotByTransform.end() ? glm::mat4(1) : WorldOffset(parent->second);
        const float determinant = glm::determinant(glm::mat3(xf.matWorld));
        worldOffsets[slot] = std::isfinite(determinant) && std::abs(determinant) > 0.00001f
            ? parentOffset * xf.matWorld * localOffsets[slot] * glm::inverse(xf.matWorld) : parentOffset;
        return worldOffsets[slot];
    }
};

SlyPlayerVariant::SlyPlayerVariant() = default;
SlyPlayerVariant::~SlyPlayerVariant() = default;

bool SlyPlayerVariant::Check(const std::string& filename, const std::string& idleAnimation, std::string& error, bool authoredPose)
{
    try { (void)ReadModel(cane::path(filename), idleAnimation, authoredPose); }
    catch (const std::exception& issue) { error = issue.what(); return false; }
    return true;
}

bool SlyPlayerVariant::Load(const std::vector<std::string>& roots, const std::string& selected, std::string& error)
{
    if (selected == kStock) return true;
    for (auto it = roots.rbegin(); it != roots.rend(); ++it)
    {
        const auto directory = cane::path(*it) / "PlayerModels";
        const auto definition = directory / "sly.json";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(definition, ec)) continue;
        try
        {
            const auto bytes = ReadFile(definition, 4096);
            const auto metadata = nlohmann::json::parse(bytes);
            auto candidate = std::make_unique<Data>();
            candidate->id = metadata.at("id").get<std::string>();
            if (!selected.empty() && selected != candidate->id) continue;
            candidate->name = metadata.at("name").get<std::string>();
            candidate->idleAnimation = metadata.value("idleAnimation", std::string());
            const auto modelFile = metadata.at("model").get<std::string>();
            const bool authored = metadata.at("schema") == 2 && metadata.at("pose") == "authored";
            if ((!authored && metadata.at("schema") != 1) || !ValidId(candidate->id) || candidate->name.empty() || candidate->name.size() > 96
                || modelFile != candidate->id + ".glb" || candidate->idleAnimation.size() > 128)
                throw std::runtime_error("Invalid PlayerModels/sly.json definition");
            candidate->model = ReadModel(directory / cane::path(modelFile), candidate->idleAnimation, authored);
            std::printf("player variant: %s (%s) loaded: %zu triangles\n", candidate->name.c_str(), candidate->id.c_str(), candidate->model.triangles);
            m_data = std::move(candidate);
            return true;
        }
        catch (const std::exception& issue) { error = issue.what(); return false; }
    }
    if (selected.empty()) return true;
    error = "No enabled package provides the Sly player variant " + selected;
    return false;
}

bool SlyPlayerVariant::Update(SW* world)
{
    if (!m_data || !world) return false;
    LO* entity = PloPoCurrent(world);
    if (!entity || !FCidDerivedFrom(entity->Cid(), S3CID(0x35))) return false;
    auto* player = static_cast<ALO*>(entity);
    if (!player->pglobset || (m_data->worldSerial == world->serial && m_data->player == player)) return false;
    if (m_data->model.authoredPose && !PxfObj(player)) return false;
    const GLOBSET& stock = *player->pglobset;
    const auto style = std::find_if(stock.aglob.begin(), stock.aglob.end(), [](const GLOB& g) {
        return g.meshk == MESHK_Strips && g.fDraw && !g.abone.empty() && !(g.grfGroup & 0x800);
    });
    if (style == stock.aglob.end()) return false;
    auto replacement = std::make_shared<GLOBSET>();
    replacement->palo = player;
    replacement->sRadius = stock.sRadius;
    replacement->posCenter = stock.posCenter;
    std::vector<std::vector<GLOBBONEBIND>> bindings;
    for (const auto& imported : m_data->model.parts)
    {
        std::vector<GLOBBONEBIND> bound;
        for (const auto& bone : imported.bones)
        {
            if (m_data->model.authoredPose)
            {
                bound.push_back({PxfObj(player), bone.inverseBind});
                continue;
            }
            if (std::size_t(bone.slot) >= player->axf.size())
            {
                std::fprintf(stderr, "player variant: %s cannot use this Sly rig: missing XF %d, original retained\n", m_data->id.c_str(), bone.slot);
                return false;
            }
            bound.push_back({player->axf[std::size_t(bone.slot)].get(), bone.inverseBind});
        }
        bindings.push_back(std::move(bound));
        replacement->aglob.push_back(imported.glob);
        auto& glob = replacement->aglob.back();
        glob.rp = style->rp;
        glob.rp3 = style->rp3;
        glob.sMRD = style->sMRD;
        glob.n0 = -int32_t(replacement->aglob.size());
        for (auto& bone : glob.abone) bone.oid = player->oid;
    }
    for (const auto& track : m_data->model.idleTracks)
        if (std::size_t(track.slot) >= player->axf.size())
        {
            std::fprintf(stderr, "player variant: %s idle clip cannot use this Sly rig: missing XF %d, original retained\n",
                m_data->id.c_str(), track.slot);
            return false;
        }
    m_data->worldSerial = world->serial;
    m_data->player = player;
    player->pglobset = std::move(replacement);
    m_data->applied = player->pglobset;
    SetAloBoneBindings(player, bindings);
    // Bind only after the actual player rig was accepted. An invalid replacement keeps Sly's inventory.
    SetActorGadgetVariant(PactorFromLo(player), m_data->id);
    m_data->idleStart = -1;
    if (!m_data->model.idleTracks.empty())
    {
        m_data->nativeBindings = std::move(bindings);
        m_data->posedBindings = m_data->nativeBindings;
        m_data->slotByTransform.clear();
        for (std::size_t i = 0; i < player->axf.size(); ++i) m_data->slotByTransform.emplace(player->axf[i].get(), i);
        m_data->localOffsets.resize(player->axf.size());
        m_data->worldOffsets.resize(player->axf.size());
        m_data->resolved.resize(player->axf.size());
    }
    if (m_data->model.authoredPose)
    {
        std::printf("player variant: %s authored pose applied to oid %d (%zu parts)\n",
                    m_data->id.c_str(), player->oid, m_data->model.parts.size());
        return true;
    }
    std::printf("player variant: %s playing on Sly oid %d, native rig with %zu transform slots\n",
                m_data->id.c_str(), player->oid, player->axf.size());
    return true;
}

// Only mask stock accessory meshes in this draw. The gameplay objects, effects and controls stay live.
void SlyPlayerVariant::FilterPose(SW* world, SCENE& scene, const std::vector<ALO*>& owners) const
{
    if (!world || !m_data || !m_data->model.authoredPose || world->serial != m_data->worldSerial) return;
    const auto* sly = PslyFromLo(PloPoCurrent(world));
    const auto applied = m_data->applied.lock();
    if (!sly || !applied || sly->palo != m_data->player || sly->palo->pglobset != applied) return;
    for (std::size_t i = 0; i < std::min(owners.size(), scene.aglobset.size()); ++i)
    {
        const auto* part = owners[i];
        if (!part || (part != sly->plo19A0 && part != sly->plo19A4 && part != sly->plo19A8)) continue;
        auto& entry = scene.aglobset[i];
        if (!entry.pglobset) continue;
        const auto& groups = entry.pglobset->aglob;
        for (std::size_t j = 0; j < std::min(entry.afVisible.size(), groups.size()); ++j)
            if (groups[j].meshk == MESHK_Strips || groups[j].meshk == MESHK_CelBorder) entry.afVisible[j] = 0;
    }
}

void SlyPlayerVariant::Animate(SW* world, float time)
{
    if (!m_data || m_data->model.idleTracks.empty() || !world || world->serial != m_data->worldSerial) return;
    auto& data = *m_data;
    const auto applied = data.applied.lock();
    if (!applied || !data.player || data.player->pglobset != applied) return;
    const auto* sly = PslyFromLo(PloPoCurrent(world));
    if (!sly || sly->palo != data.player || sly->jts != jts::Stand)
    {
        if (data.idleStart >= 0) SetAloBoneBindings(data.player, data.nativeBindings);
        data.idleStart = -1;
        return;
    }
    if (data.idleStart < 0)
    {
        data.idleStart = time;
        if (std::getenv("SLY3_PLAYER_VARIANT_TRACE"))
            std::printf("player variant: idle %s at %.3f with %zu authored tracks\n", data.idleAnimation.c_str(),
                time, data.model.idleTracks.size());
    }
    const float elapsed = std::max(0.0f, time - data.idleStart);
    const float sample = std::fmod(elapsed, data.model.idleDuration);
    const float blend = std::min(elapsed / 0.12f, 1.0f);
    std::fill(data.localOffsets.begin(), data.localOffsets.end(), glm::mat4(1));
    std::fill(data.worldOffsets.begin(), data.worldOffsets.end(), glm::mat4(1));
    std::fill(data.resolved.begin(), data.resolved.end(), uint8_t(0));
    const auto invAxes = glm::inverse(kToGame);
    for (const auto& track : data.model.idleTracks)
    {
        const glm::quat rotation = glm::slerp(glm::quat(1, 0, 0, 0), SampleRotation(track, sample), blend);
        data.localOffsets[std::size_t(track.slot)] = kToGame * glm::mat4_cast(rotation) * invAxes;
    }
    for (std::size_t i = 0; i < data.posedBindings.size(); ++i)
        for (std::size_t j = 0; j < data.posedBindings[i].size(); ++j)
        {
            const auto& original = data.nativeBindings[i][j];
            const auto& nativeWorld = original.pxfBone->matWorld;
            const float determinant = glm::determinant(glm::mat3(nativeWorld));
            const std::size_t slot = std::size_t(data.model.parts[i].bones[j].slot);
            data.posedBindings[i][j].matBind = std::isfinite(determinant) && std::abs(determinant) > 0.00001f
                ? glm::inverse(nativeWorld) * data.WorldOffset(slot) * nativeWorld * original.matBind : original.matBind;
        }
    SetAloBoneBindings(data.player, data.posedBindings);
}

#else
struct SlyPlayerVariant::Data {};
SlyPlayerVariant::SlyPlayerVariant() = default;
SlyPlayerVariant::~SlyPlayerVariant() = default;
bool SlyPlayerVariant::Load(const std::vector<std::string>&, const std::string& selected, std::string& error)
{
    if (selected.empty() || selected == "stock") return true;
    error = "This runtime does not include player variants";
    return false;
}
bool SlyPlayerVariant::Update(SW*) { return false; }
void SlyPlayerVariant::FilterPose(SW*, SCENE&, const std::vector<ALO*>&) const {}
void SlyPlayerVariant::Animate(SW*, float) {}
bool SlyPlayerVariant::Check(const std::string&, const std::string&, std::string& error, bool)
{
    error = "This runtime does not include player variants";
    return false;
}
#endif

} // namespace sly3
