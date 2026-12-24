// Static model replacement for the native Sly 3 map editor. The generated GLOBSET uses
// the same type-0 BRX layout as glob.cpp and the shader table already owned by its group.
#include "editor_impl.h"

#if SLY3_EDITOR
#include "glob.h"
#include "outfit3.h"
#include "regionids.h"
#include "core/model.h"

#include <bit>
#include <fstream>
#include <limits>

namespace edimpl
{
namespace
{
namespace md = ce::model;
constexpr std::size_t kMaxTriangles = 32768;
constexpr std::size_t kBatchVertices = 255;
constexpr float kNoValue = std::numeric_limits<float>::max();

struct Writer
{
    std::vector<uint8_t> bytes;
    void Byte(uint8_t v) { bytes.push_back(v); }
    void Short(uint16_t v) { Byte(uint8_t(v)); Byte(uint8_t(v >> 8)); }
    void Word(uint32_t v) { Short(uint16_t(v)); Short(uint16_t(v >> 16)); }
    void Float(float v) { Word(std::bit_cast<uint32_t>(v)); }
    void Vector(const glm::vec3& v) { Float(v.x); Float(v.y); Float(v.z); }
};

struct Vertex
{
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f};
    glm::vec2 uv{0.0f};
};

glm::vec3 GameAxes(const glm::vec3& v) { return {v.x, -v.z, v.y}; }

bool CollectTriangles(const md::Scene& scene, std::vector<Vertex>& vertices, std::string& error)
{
    vertices.reserve(scene.triangles() * 3);
    for (const md::Mesh& mesh : scene.meshes)
        for (const md::Primitive& prim : mesh.prims)
            for (std::size_t i = 0; i < prim.idx.size(); i += 3)
            {
                std::array<Vertex, 3> triangle{};
                for (std::size_t k = 0; k < triangle.size(); ++k)
                {
                    const uint32_t index = prim.idx[i + k];
                    Vertex& v = triangle[k];
                    v.pos = 100.0f * GameAxes(prim.pos[index]); // glTF metres to game centimetres
                    if (!prim.nrm.empty()) v.normal = GameAxes(prim.nrm[index]);
                    if (!prim.uv.empty()) v.uv = {prim.uv[index].x, 1.0f - prim.uv[index].y};
                    if (!(std::abs(v.pos.x) <= 1e7f && std::abs(v.pos.y) <= 1e7f && std::abs(v.pos.z) <= 1e7f) ||
                        !std::isfinite(glm::dot(v.normal, v.normal)) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y))
                    { error = "GLB has non-finite attributes or positions outside the supported range"; return false; }
                }
                const glm::vec3 face = glm::cross(triangle[1].pos - triangle[0].pos, triangle[2].pos - triangle[0].pos);
                const float length = glm::length(face);
                if (!std::isfinite(length) || length <= 0.0f)
                { error = "GLB has a degenerate triangle"; return false; }
                for (Vertex& v : triangle)
                {
                    const float normalLength = glm::length(v.normal);
                    v.normal = normalLength > 0.0f ? v.normal / normalLength : face / length;
                    vertices.push_back(v);
                }
            }
    return true;
}

std::vector<uint8_t> EncodeMesh(const std::vector<Vertex>& vertices, const GLOB& source, const SUBGLOB& material)
{
    glm::vec3 lo = vertices.front().pos, hi = lo;
    for (const Vertex& v : vertices) { lo = glm::min(lo, v.pos); hi = glm::max(hi, v.pos); }
    const glm::vec3 center = 0.5f * (lo + hi);
    float radius = 0.0f;
    for (const Vertex& v : vertices) radius = std::max(radius, glm::length(v.pos - center));

    Writer w;
    w.bytes.reserve(100 + vertices.size() * 39);
    // LoadGlobsetFromBrx: draw records, shared bounds, no animation/ID tables, one glob.
    w.Byte(0); w.Vector(center); w.Float(radius); w.Byte(0); w.Byte(0); w.Short(1);
    // Region/condition counts, type 0, no glob-local instances, inherited owner and draw phase.
    w.Byte(0); w.Byte(0); w.Byte(0); w.Short(0); w.Short(uint16_t(source.oidOwner));
    const float zOrder = (source.grfGroup & 0x400)
        ? std::copysign(std::sqrt(std::abs(source.gZOrder)), source.gZOrder) : kNoValue;
    w.Byte(uint8_t(source.rp3)); w.Float(zOrder); w.Word(uint32_t(source.n0)); w.Byte(0);
    w.Vector(center); w.Float(radius); w.Word(source.u14); w.Float(source.sMRD);
    w.Byte(0); w.Byte(0); // no bones, inline mesh data
    w.Float(source.uFog); w.Byte(uint8_t(source.rtck));
    // LoadGlobMesh0FromBrx: stock lighting/sidedness, no SAA, view-angle block or colour tables.
    w.Byte(source.grfMesh3 & 0x83); w.Byte(0xff); w.Byte(0xff); w.Byte(0);
    w.Short(uint16_t((vertices.size() + kBatchVertices - 1) / kBatchVertices));

    const bool lit = (source.grfMesh3 & 1) || material.pshd->shdk == 1 || material.pshd->shdk == 7;
    const uint32_t rgba = lit ? 0xffffffffu : 0xff808080u;
    for (std::size_t begin = 0; begin < vertices.size(); begin += kBatchVertices)
    {
        const uint32_t count = uint32_t(std::min(kBatchVertices, vertices.size() - begin));
        w.Byte(1);
        w.Word(count); w.Word(material.ishdFile); w.Word(material.grf & 7);
        w.Byte(uint8_t(count));
        for (uint32_t i = 0; i < count; ++i) w.Vector(vertices[begin + i].pos);
        for (uint32_t i = 0; i < count; ++i) { w.Float(vertices[begin + i].uv.x); w.Float(vertices[begin + i].uv.y); }
        for (uint32_t i = 0; i < count; ++i) w.Vector(vertices[begin + i].normal);
        for (uint32_t i = 0; i < count; ++i) w.Word(rgba);
        w.Byte(1); // per-vertex alpha

        // Every third strip vertex completes one independent triangle. Odd strip-end indices flip winding.
        std::array<uint8_t, 32> adc{};
        for (uint32_t i = 0; i < count; i += 3)
        {
            const uint32_t swap = i & 1;
            w.Byte(uint8_t(i + swap)); w.Byte(uint8_t(i + 1 - swap)); w.Byte(uint8_t(i + 2));
            adc[i / 8] |= uint8_t(1u << (i % 8));
            adc[(i + 1) / 8] |= uint8_t(1u << ((i + 1) % 8));
        }
        const std::size_t maskBytes = ((count + 31) / 32) * 4;
        w.bytes.insert(w.bytes.end(), adc.begin(), adc.begin() + maskBytes);
    }
    w.Short(0); // no sphere sets: this glob uses its own draw bounds
    return std::move(w.bytes);
}

// Only offer round trips through the existing importer when its single native shader is sufficient.
const SUBGLOB* SdkStaticMaterial(const GLOBSET& model)
{
    if (model.fNoDraw || !model.apsaa.empty() || !model.aids.empty()) return nullptr;
    const SUBGLOB* first = nullptr;
    for (const GLOB& glob : model.aglob)
    {
        if (glob.meshk != MESHK_Strips || glob.cbone != 0 || glob.fNoMesh || glob.fMatrix
            || glob.iglobTemplate >= 0 || !glob.fDraw || glob.fHidden || glob.pwrbg || glob.rtck != -1
            || (glob.grfMesh3 & 0x60)) return nullptr;
        for (const SUBGLOB& sub : glob.asubglob)
        {
            if (sub.indexCount == 0) continue;
            if (!sub.pshd || sub.psaa || sub.pshd->psaa || sub.indexCount % 3 != 0
                || sub.firstIndex > glob.aindex.size() || sub.indexCount > glob.aindex.size() - sub.firstIndex)
                return nullptr;
            if (first && (first->pshd != sub.pshd || first->ishdFile != sub.ishdFile
                || (first->grf & 7) != (sub.grf & 7))) return nullptr;
            if (!first) first = &sub;
        }
    }
    return first;
}

glm::vec3 GlbAxes(const glm::vec3& value) { return {value.x, value.z, -value.y}; }

std::size_t TriangleCount(const GLOBSET& model)
{
    std::size_t count = 0;
    for (const GLOB& g : model.aglob) count += g.aindex.size() / 3;
    return count;
}

glm::mat4 CharacterVertexMatrix(const VTXGLOB& vertex, const glm::mat4& placement,
    const std::vector<glm::mat4>& bones)
{
    if (bones.empty()) return placement;
    glm::mat4 skin(0);
    unsigned weight = 0;
    for (std::size_t i = 0; i < std::size(vertex.aw); ++i)
        if (vertex.aw[i] > 0 && vertex.abone[i] < bones.size())
        {
            skin += static_cast<float>(vertex.aw[i]) * bones[vertex.abone[i]];
            weight += vertex.aw[i];
        }
    return weight ? skin / static_cast<float>(weight) : placement;
}

bool ExportActorModel(const LO* actor, const glm::mat4& origin, const SCENE& source,
    const std::vector<ALO*>& objects, const std::string& path, std::string& error, bool vehicle = false)
{
    const auto destination = ce::pathOf(path);
    if (!destination.is_absolute())
    { error = vehicle ? "use an absolute vehicle preview path" : "use an absolute character preview path"; return false; }
    if (vehicle)
    {
        std::error_code ec;
        if (destination.extension() != ".glb" || cane::fs::exists(destination, ec) || ec)
        { error = "use a new local .glb file for the vehicle"; return false; }
    }
    const int cid = actor ? int(actor->Cid()) : -1;
    const bool supported = vehicle ? (cid == 0x31 || cid == 0x51 || cid == 0x52 || cid == 0x53 || cid == 0x55 || cid == 0x58)
                                   : (cid >= 0x33 && cid <= 0x43);
    if (!supported || !(std::abs(glm::determinant(origin)) >= 0.000001f))
    { error = vehicle ? "unsupported vehicle placement" : "the selected source does not have a supported character placement"; return false; }
    const glm::mat4 local = glm::inverse(origin);
    md::Scene scene;
    md::Mesh mesh;
    mesh.name = "Character " + std::to_string(actor->oid);
    std::map<std::pair<const SHD*, bool>, int> materials;
    const std::vector<glm::mat4> unskinned;
    std::size_t triangles = 0;
    // Level editing runs before gameplay scripts choose a costume. Prefer the
    // actor's own skin, never all descendants (effects, carried items, etc.).
    // A few actors are only controllers and store their mesh on a direct child.
    const ALO* body = nullptr;
    const bool ship = vehicle && cid == 0x58;
    const bool helicopter = vehicle && cid == 0x31;
    // h_biplane_hero_multi stores three mutually exclusive airframes. Use
    // the blue/yellow biplane, not its larger twin-pod variant (95753)
    // or the orange airframe (95823). The propeller is a sibling.
    const int heroPlane = vehicle && cid == 0x52
        ? (actor->oid == sly3::OidFromUsa(95691) ? sly3::OidFromUsa(95867) : -1) : -1;
    constexpr int kHeroPropeller = 35547;
    std::size_t previewPixels = 0;
    std::size_t best = 0;
    for (std::size_t entry = 0; entry < source.aglobset.size() && entry < objects.size(); ++entry)
    {
        const auto* part = objects[entry];
        const auto& placed = source.aglobset[entry];
        if (!part || !placed.pglobset) continue;
        // The RC helicopter's controller owns an intermediate transform with
        // the static airframe below it. Its direct children are effects.
        if (helicopter)
        {
            if (part->Cid() != 0x2f || !part->paloParent || part->paloParent->paloParent != actor) continue;
        }
        else if (part != actor && part->paloParent != actor) continue;
        // A galleon has geometry on the controller as well as a separate
        // hull. Prefer the actual hull, retaining the root for stand-ins.
        if (ship && part != actor && part->Cid() != 0x61) continue;
        if (heroPlane >= 0 && (part->Cid() != 0x2f || part->oid != heroPlane)) continue;
        std::size_t indices = 0;
        for (const auto& g : placed.pglobset->aglob)
            if (g.meshk == MESHK_Strips && !g.fNoMesh) indices += g.aindex.size();
        if (!indices || (!ship && part != actor && indices <= best)) continue;
        body = part;
        best = indices;
        if (ship ? part != actor : part == actor) break;
    }
    // Include the original attached superstructure and truck bed. Independently
    // spawned props and alternate wheel proxies are separate objects.
    std::vector<std::size_t> parts, fittings;
    for (std::size_t entry = 0; entry < source.aglobset.size() && entry < objects.size(); ++entry)
    {
        const auto* part = objects[entry];
        if (!body || !part || !source.aglobset[entry].pglobset) continue;
        const bool attached = vehicle && part->paloParent == body && part->Cid() == 0x2f &&
            ((ship && body != actor && part->oidInstance < 0) || (cid == 0x51 && part->oidInstance == part->oid));
        if (part == body || attached || (ship && part == actor)) parts.push_back(entry);
        else if (ship && body != actor && part->Cid() == 0x2f)
        {
            // The mast and its sails live below the yard assembly, sometimes
            // through another transform. Avoid effects and separate deck actors.
            const auto* mount = part->paloParent;
            for (int level = 0; level < 2 && mount && mount->Cid() == 0x2f && mount->oidInstance < 0; ++level)
            {
                if (mount->paloParent == body) { fittings.push_back(entry); break; }
                mount = mount->paloParent;
            }
        }
        else if (heroPlane >= 0 && part->Cid() == 0x2f &&
            ((part->paloParent == body && part->oidInstance < 0) ||
             (part->paloParent == actor && part->oid == kHeroPropeller)))
            fittings.push_back(entry);
    }
    if (vehicle)
        std::stable_sort(parts.begin(), parts.end(), [&](std::size_t a, std::size_t b) {
            if ((objects[a] == body) != (objects[b] == body)) return objects[a] == body;
            return objects[a]->oid < objects[b]->oid;
        });
    // Keep the original part numbers stable. Identical mast templates are
    // disambiguated by their parent assembly and instance within that assembly.
    std::stable_sort(fittings.begin(), fittings.end(), [&](std::size_t a, std::size_t b) {
        const auto* left = objects[a];
        const auto* right = objects[b];
        if (left->paloParent->oid != right->paloParent->oid) return left->paloParent->oid < right->paloParent->oid;
        if (left->oid != right->oid) return left->oid < right->oid;
        return left->oidInstance < right->oidInstance;
    });
    parts.insert(parts.end(), fittings.begin(), fittings.end());
    for (std::size_t entry : parts)
    {
        const auto& placed = source.aglobset[entry];
        const auto& globs = placed.pglobset->aglob;
        // If only accessory geometry is visible, use one coherent body
        // variant. Do not mix every hidden LOD or override a visible skin.
        bool visibleSkin = false;
        std::size_t visible = 0;
        std::map<int32_t, std::size_t> variants;
        for (std::size_t i = 0; i < globs.size() && i < placed.afVisible.size(); ++i)
        {
            const auto& g = globs[i];
            if (g.meshk != MESHK_Strips || g.fNoMesh || g.aindex.empty()) continue;
            if (placed.afVisible[i])
            {
                visible += g.aindex.size();
                visibleSkin |= !g.abone.empty();
            }
            else variants[g.n0] += g.aindex.size();
        }
        const auto variant = std::max_element(variants.begin(), variants.end(),
            [](auto a, auto b) { return a.second < b.second; });
        const bool fallback = objects[entry] == body && !visibleSkin && variant != variants.end() && variant->second > visible;
        for (std::size_t i = 0; i < globs.size() && i < placed.amatGlob.size() && i < placed.afVisible.size(); ++i)
        {
            if (!placed.afVisible[i] && !(fallback && globs[i].n0 == variant->first)) continue;
            const auto& g = globs[i];
            const auto& geometry = g.iglobTemplate >= 0 && std::size_t(g.iglobTemplate) < globs.size()
                ? globs[std::size_t(g.iglobTemplate)] : g;
            if (geometry.meshk != MESHK_Strips || geometry.fNoMesh) continue;
            const auto& bones = i < placed.aamatBone.size() ? placed.aamatBone[i] : unskinned;
            for (const auto& sub : geometry.asubglob)
            {
                if (!sub.indexCount || sub.indexCount % 3 || sub.firstIndex > geometry.aindex.size()
                    || sub.indexCount > geometry.aindex.size() - sub.firstIndex) continue;
                if ((triangles += sub.indexCount / 3) > kMaxTriangles)
                { error = vehicle ? "vehicle exceeds the local preview triangle limit" : "character exceeds the local preview triangle limit"; return false; }
                const bool doubleSided = (geometry.grfMesh3 & 0x80) != 0;
                auto [material, added] = materials.try_emplace({sub.pshd, doubleSided}, int(scene.materials.size()));
                if (added)
                {
                    if (materials.size() > 128)
                    { error = vehicle ? "vehicle has too many preview materials" : "character has too many preview materials"; return false; }
                    md::Material surface;
                    surface.name = "Native shader " + std::to_string(sub.ishdFile);
                    surface.doubleSided = doubleSided;
                    if (sub.pshd)
                    {
                        const TEXSEL texture = TexselFromShd(sub.pshd, 0, 0);
                        if (texture.pbmp && texture.pbmp->dx > 0 && texture.pbmp->dy > 0
                            && texture.pbmp->dx <= 1024 && texture.pbmp->dy <= 1024
                            && (vehicle || scene.images.size() < 32))
                        {
                            md::Image image;
                            image.name = surface.name;
                            image.w = texture.pbmp->dx;
                            image.h = texture.pbmp->dy;
                            std::string issue;
                            if (FDecodeTexture(texture.pbmp, texture.pclut, image.rgba, issue))
                            {
                                // The game's GS texture alpha treats 0x80 as opaque.
                                std::size_t opaque = 0;
                                for (std::size_t alpha = 3; alpha < image.rgba.size(); alpha += 4)
                                {
                                    image.rgba[alpha] = uint8_t(std::min(255, int(image.rgba[alpha]) * 255 / 128));
                                    surface.blend |= image.rgba[alpha] != 255;
                                    if (image.rgba[alpha] == 255) ++opaque;
                                }
                                // Ships have translucent damage and shadow passes over
                                // the wooden hull and deck. In an opaque preview those
                                // passes hide the deck. Keep the opaque-dominant sail art.
                                if (ship && opaque * 2 < std::size_t(image.w) * std::size_t(image.h))
                                {
                                    material->second = -1;
                                    continue;
                                }
                                // Different native shaders can share the same pixels. Count only
                                // distinct images against the local vehicle preview budget.
                                auto same = scene.images.end();
                                if (vehicle)
                                    same = std::find_if(scene.images.begin(), scene.images.end(), [&](const md::Image& other) {
                                        return image.w == other.w && image.h == other.h && image.rgba == other.rgba;
                                    });
                                surface.image = int(same - scene.images.begin());
                                if (same == scene.images.end())
                                {
                                    previewPixels += std::size_t(image.w) * std::size_t(image.h);
                                    if (vehicle && (scene.images.size() >= 128 || previewPixels > 2 * 1024 * 1024))
                                    { error = "vehicle textures exceed the local preview budget"; return false; }
                                    scene.images.push_back(std::move(image));
                                }
                            }
                        }
                    }
                    scene.materials.push_back(std::move(surface));
                }
                if (material->second < 0) continue;
                md::Primitive primitive;
                primitive.material = material->second;
                for (std::size_t j = sub.firstIndex; j < std::size_t(sub.firstIndex) + sub.indexCount; j += 3)
                {
                    std::array<Vertex, 3> face;
                    for (std::size_t k = 0; k < face.size(); ++k)
                    {
                        const auto index = geometry.aindex[j + k];
                        if (index >= geometry.avtx.size())
                        { error = vehicle ? "vehicle contains an invalid vertex index" : "character contains an invalid vertex index"; return false; }
                        const auto& vertex = geometry.avtx[index];
                        const glm::mat4 matrix = local * CharacterVertexMatrix(vertex, placed.amatGlob[i], bones);
                        face[k].pos = GlbAxes(glm::vec3(matrix * glm::vec4(vertex.pos, 1))) / 100.0f;
                        face[k].normal = GlbAxes(glm::mat3(matrix) * vertex.normal);
                        // The decoded rows and glTF UVs both start at the top.
                        face[k].uv = vertex.uv;
                    }
                    const auto normal = glm::cross(face[1].pos - face[0].pos, face[2].pos - face[0].pos);
                    const float area = glm::length(normal);
                    if (!std::isfinite(area) || area <= 0.00000001f) continue;
                    for (const auto& vertex : face)
                    {
                        const float length = glm::length(vertex.normal);
                        primitive.idx.push_back(uint32_t(primitive.pos.size()));
                        primitive.pos.push_back(vertex.pos);
                        primitive.nrm.push_back(std::isfinite(length) && length > 0.0f ? vertex.normal / length : normal / area);
                        primitive.uv.push_back(vertex.uv);
                    }
                }
                if (!primitive.idx.empty()) mesh.prims.push_back(std::move(primitive));
            }
            // Preserve each visible native geometry group as an addressable GLB node.
            // Vertices are in the actor's rest frame. This exports geometry, not a rig.
            if (vehicle && !mesh.prims.empty())
            {
                mesh.name = "Vehicle_" + std::to_string(actor->oid) + "_Part_" + std::to_string(scene.meshes.size());
                scene.meshes.push_back(std::move(mesh));
                mesh = {};
            }
        }
    }
    if (!mesh.prims.empty()) scene.meshes.push_back(std::move(mesh));
    if (scene.meshes.empty())
    { error = vehicle ? "the vehicle has no supported visible triangles here" : "the character has no supported visible triangles here"; return false; }
    if (!md::saveGlb(destination, scene, error)) return false;
    std::printf("editor: %s preview ok oid=%d triangles=%zu textures=%zu\n",
        vehicle ? "vehicle" : "character", actor->oid, scene.triangles(), scene.images.size());
    return true;
}
} // namespace

bool CEditor::FFieldRange(LO* plo, EDITFK fk, std::string& rel, std::size_t& ib, std::size_t& cb) const
{
    const auto it = m_mpobj.find(plo);
    if (it == m_mpobj.end()) return false;
    const int field = fk == EDITFK_Globset ? it->second.iglobset : fk == EDITFK_Soes ? it->second.isoes : -1;
    if (field < 0 || std::size_t(field) >= m_rec.afield.size()) return false;
    const EDITFIELD& f = m_rec.afield[std::size_t(field)];
    if (f.ibEnd <= f.ib) return false;
    cb = f.ibEnd - f.ib;
    return FLocate(f.ib, cb, rel, ib);
}

bool CEditor::FExportOutfit(LO* actor, int id, const std::string& path, std::string& error)
{
    auto* player = dynamic_cast<ALO*>(actor);
    SCENE preview;
    preview.aglobset.emplace_back();
    if (!m_eo.fHidden || !FBuildOutfitPose3(player, id, preview.aglobset.back()))
    {
        error = "outfit unavailable for this character and world";
        return false;
    }
    return ExportActorModel(actor, MatWorld(actor), preview, {player}, path, error);
}

bool CEditor::FCanEditSdkModel(LO* plo) const
{
    const auto* model = dynamic_cast<const ALO*>(plo);
    std::string part;
    std::size_t offset = 0, size = 0;
    return model && plo->Cid() == EDCID(0x30) && plo->oid > 0 && model->pglobset
        && FFieldRange(plo, EDITFK_Globset, part, offset, size) && part.ends_with("/Objects.bin")
        && TriangleCount(*model->pglobset) <= kMaxTriangles && SdkStaticMaterial(*model->pglobset);
}

bool CEditor::FExportGlb(LO* plo, int kind, const std::string& path, std::string& error)
{
    if ((kind == 3 || (kind == 4 && m_eo.fHidden)) && plo && FHasMatrix(plo))
        return ExportActorModel(plo, MatWorld(plo), m_scene, m_apalo, path, error, kind == 4);
    if (kind != 0 || !FCanEditSdkModel(plo))
    {
        error = "select an editable static object with one native shader";
        return false;
    }
    const auto destination = ce::pathOf(path);
    if (!destination.is_absolute()) { error = "use an absolute path for the model export"; return false; }
    const GLOBSET& model = *static_cast<const ALO*>(plo)->pglobset;
    const SUBGLOB& surface = *SdkStaticMaterial(model);
    md::Scene scene;
    md::Material material;
    material.name = "Native shader " + std::to_string(surface.ishdFile);
    material.doubleSided = (model.aglob.front().grfMesh3 & 0x80) != 0;
    const TEXSEL texture = TexselFromShd(surface.pshd, 0, 0);
    if (texture.pbmp && texture.pbmp->dx > 0 && texture.pbmp->dy > 0
        && texture.pbmp->dx <= 4096 && texture.pbmp->dy <= 4096)
    {
        md::Image image;
        image.name = material.name;
        image.w = texture.pbmp->dx;
        image.h = texture.pbmp->dy;
        std::string textureError;
        if (FDecodeTexture(texture.pbmp, texture.pclut, image.rgba, textureError))
        {
            material.image = 0;
            scene.images.push_back(std::move(image));
        }
    }
    scene.materials.push_back(std::move(material));
    md::Mesh mesh;
    mesh.name = "Object " + std::to_string(plo->oid);
    md::Primitive primitive;
    primitive.material = 0;
    for (const GLOB& glob : model.aglob)
        for (const SUBGLOB& sub : glob.asubglob)
            for (std::size_t i = sub.firstIndex; i < std::size_t(sub.firstIndex) + sub.indexCount; i += 3)
            {
                std::array<const VTXGLOB*, 3> triangle{};
                for (std::size_t j = 0; j < triangle.size(); ++j)
                {
                    if (glob.aindex[i + j] >= glob.avtx.size())
                    {
                        error = "native model contains an out-of-range vertex";
                        return false;
                    }
                    triangle[j] = &glob.avtx[glob.aindex[i + j]];
                }
                const glm::vec3 face = glm::cross(triangle[1]->pos - triangle[0]->pos, triangle[2]->pos - triangle[0]->pos);
                const float squared = glm::dot(face, face);
                if (!std::isfinite(squared)) { error = "native model has a non-finite triangle"; return false; }
                if (squared == 0.0f) continue;
                for (const VTXGLOB* vertex : triangle)
                {
                    primitive.idx.push_back(uint32_t(primitive.pos.size()));
                    primitive.pos.push_back(GlbAxes(vertex->pos) / 100.0f);
                    const float n2 = glm::dot(vertex->normal, vertex->normal);
                    primitive.nrm.push_back(GlbAxes(std::isfinite(n2) && n2 > 0.0f
                        ? vertex->normal / std::sqrt(n2) : face / std::sqrt(squared)));
                    primitive.uv.emplace_back(vertex->uv.x, 1.0f - vertex->uv.y);
                }
            }
    if (primitive.idx.empty()) { error = "selected model has no exportable triangles"; return false; }
    mesh.prims.push_back(std::move(primitive));
    scene.meshes.push_back(std::move(mesh));
    if (!md::saveGlb(destination, scene, error)) return false;
    Status("model export ok oid=" + std::to_string(plo->oid) + " triangles=" + std::to_string(scene.triangles()));
    return true;
}

#if defined(_WIN32)
void CEditor::RequestSdkModelEdit(LO* plo)
{
    if (!m_fLibraryRun || m_eo.sdkDirectory.empty()) return;
    const auto directory = ce::pathOf(m_eo.sdkDirectory);
    const auto marker = directory / "edit-object.txt";
    const auto pending = directory / "edit-object-pending.txt";
    const auto model = directory / "edit-object.glb";
    std::error_code ec;
    if (cane::fs::exists(marker, ec) || ec) return;
    std::string part, error;
    std::size_t offset = 0, size = 0;
    if (!FFieldRange(plo, EDITFK_Globset, part, offset, size) || !FExportGlb(plo, 0, ce::utf8(model), error))
    {
        Status("export: " + error);
        return;
    }
    std::ofstream request(pending, std::ios::binary | std::ios::trunc);
    request << plo->oid << '\n' << plo->oidInstance << '\n' << part << '\n';
    request.close();
    if (!request || !cane::atomicReplace(pending, marker)) Status("export: could not notify SlyForge");
}

void CEditor::ApplySdkModelEdit()
{
    const auto directory = ce::pathOf(m_eo.sdkDirectory);
    const auto reading = directory / "apply-object-reading.txt";
    if (!cane::atomicReplace(directory / "apply-object.txt", reading)) return;

    int oid = 0, instance = 0;
    std::string part, error;
    {
        std::ifstream request(reading, std::ios::binary);
        if (!(request >> oid >> instance) || oid <= 0 ||
            !std::getline(request >> std::ws, part) || !part.ends_with("/Objects.bin"))
            error = "invalid SlyForge model request";
    }
    LO* target = nullptr;
    if (error.empty())
    {
        for (const auto& candidate : m_psw->aploAll)
        {
            LO* object = candidate.get();
            if (object->oid != oid || object->oidInstance != instance || object->Cid() != EDCID(0x30)) continue;
            std::string candidatePart;
            std::size_t offset = 0, size = 0;
            if (!FFieldRange(object, EDITFK_Globset, candidatePart, offset, size) || candidatePart != part) continue;
            if (target) { error = "several live objects match the original model selection"; break; }
            target = object;
        }
        if (error.empty() && (!target || !FCanEditSdkModel(target))) error = "the original static model is no longer available";
        if (error.empty())
        {
            SelectOnly(target);
            if (!FImportModel(ce::utf8(directory / "apply-object.glb"), target, false, error) && error.empty())
                error = "the game rejected the edited model";
        }
    }

    const auto pending = directory / "applied-object-pending.txt";
    std::ofstream reply(pending, std::ios::binary | std::ios::trunc);
    if (error.empty()) reply << "ok";
    else reply << "error\n" << error;
    reply.close();
    if (!reply || !cane::atomicReplace(pending, directory / "applied-object.txt"))
        Status("import: could not notify SlyForge");
    std::error_code ec;
    cane::fs::remove(reading, ec);
}
#endif

void CEditor::PrintModelInfo(LO* plo)
{
    const auto* alo = dynamic_cast<const ALO*>(plo);
    if (!alo || !alo->pglobset) { Status("model: the selection has no loaded mesh"); return; }
    Status("model info oid=" + std::to_string(alo->oid) + " triangles=" +
        std::to_string(TriangleCount(*alo->pglobset)) + " globs=" + std::to_string(alo->pglobset->aglob.size()));
}

bool CEditor::FImportModel(const std::string& path, LO* plo, bool newObject, std::string& error)
{
    if (newObject) { error = "Sly 3 static mesh import requires an existing object"; return false; }
    const auto* alo = dynamic_cast<const ALO*>(plo);
    std::string rel;
    std::size_t ib = 0, cb = 0;
    if (!alo || !alo->pglobset || !FFieldRange(plo, EDITFK_Globset, rel, ib, cb) || !rel.ends_with("/Objects.bin"))
    { error = "select an object with a native model stored in a world group"; return false; }

    const GLOBSET& old = *alo->pglobset;
    if (old.fNoDraw || !old.apsaa.empty() || !old.aids.empty())
    { error = "the target has level geometry, shader animation or keyed mesh data"; return false; }
    const GLOB* source = nullptr;
    const SUBGLOB* material = nullptr;
    for (const GLOB& glob : old.aglob)
    {
        if (glob.cbone != 0) { error = "the target is skinned"; return false; }
        if (glob.fNoMesh) { error = "the target streams keyed mesh data"; return false; }
        // The GLB describes the entire replacement; it includes any visual copies the author wants.
        // World proxies still place this group's object. These glob-local copies are not world proxies.
        if (source || glob.fMatrix || glob.iglobTemplate >= 0 || glob.meshk != MESHK_Strips || !glob.fDraw ||
            glob.fHidden || glob.pwrbg || glob.rtck != -1 || (glob.grfMesh3 & 0x60)) continue;
        for (const SUBGLOB& sub : glob.asubglob)
            if (sub.pshd && !sub.psaa && sub.indexCount > 0)
            {
                source = &glob;
                material = &sub;
                break;
            }
    }
    if (!source) { error = "the target has no drawable static surface with an existing group shader"; return false; }

    const auto file = ce::pathOf(path);
    if (!file.is_absolute()) { error = "use an absolute path to the replacement GLB"; return false; }
    md::Scene scene;
    if (!md::loadStaticGlb(file, kMaxTriangles, scene, error)) return false;
    std::vector<Vertex> vertices;
    if (!CollectTriangles(scene, vertices, error)) return false;
    const std::size_t triangles = vertices.size() / 3;
    const uint32_t shaderIndex = material->ishdFile;
    const auto bytes = EncodeMesh(vertices, *source, *material);

    const int oid = alo->oid;
    const auto sizeFields = EnclosingSizeFields(rel, ib);
    if (sizeFields.empty()) { error = "could not locate the native model record's size fields"; return false; }
    m_proj.begin("Replace model " + std::to_string(oid), true);
    const bool edited = m_proj.spliceBytes(rel, ib, cb, bytes, sizeFields);
    m_proj.end();
    if (!edited) { error = "could not write the replacement to " + rel; return false; }
    Reload(oid);
    const auto* loaded = dynamic_cast<const ALO*>(m_plSel);
    const GLOBSET* model = loaded ? loaded->pglobset.get() : nullptr;
    const bool verified = model && model->aglob.size() == 1 && TriangleCount(*model) == triangles &&
        std::all_of(model->aglob[0].asubglob.begin(), model->aglob[0].asubglob.end(), [shaderIndex](const SUBGLOB& sub) {
            return sub.pshd && sub.ishdFile == shaderIndex;
        });
    if (!verified)
    {
        // Reload rolls back parse failures. Roll back here only when our data survived the reload.
        const auto* part = m_proj.partRef(rel);
        if (part && ib <= part->size() && bytes.size() <= part->size() - ib &&
            std::equal(bytes.begin(), bytes.end(), part->begin() + ib))
        {
            m_proj.undo();
            Reload(oid);
        }
        error = "Sly 3 could not reload the replacement mesh";
        return false;
    }
    Status("model import ok oid=" + std::to_string(oid) + " triangles=" + std::to_string(triangles));
    return true;
}
} // namespace edimpl
#endif
