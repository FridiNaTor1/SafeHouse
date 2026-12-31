// What Sly climbs on. See climb.h.
#include "climb.h"

#include "agl/agl_internal.h"
#include "director.h"
#include "name_hash.h"
#include "player.h"
#include "scene.h"
#include "spline.h"
#include "tag2.h"
#include "tuning.h"
#include "world/world.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace cane::sly4 {
namespace {

float dist3(const V3& a, const V3& b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }

V3 transformCoordinate(const world::Mat4& m, const V3& v, bool vector = false) {
    V3 r;
    for (int i = 0; i < 3; ++i)
        r[size_t(i)] = m.at(i, 0) * v[0] + m.at(i, 1) * v[1] + m.at(i, 2) * v[2] + (vector ? 0 : m.at(i, 3));
    return r;
}

bool startsWith(const std::string& s, const char* p) {
    const size_t n = std::char_traits<char>::length(p);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(p[i]))) return false;
    return true;
}

std::optional<ClimbType> sceneClimbType(const hp::Level& scene, const hp::Instance& in, ClimbPath& path) {
    // FUN_004a12c4 maps the Spline TAG2 type enum to the runtime spline type.
    // Unsupported types still take precedence over the instance's name.
    if (scene.cooked && in.chunk) {
        for (const auto& chunk : in.chunk->children) {
            if (chunk.name() != "TAG2") continue;
            const auto tag = hp::Tag2::parse(chunk.inlinePayload(scene.cooked->raw));
            if (!tag || tag->type() != ape::HashName("Spline")) continue;
            path.raycastHighlight = (tag->u8(ape::HashName("Raycast"), 0) & 1u) != 0;
            // FUN_004a14c0 copies the spring's exit flag and ballistic height from TAG2.
            path.lockExit = (tag->u8(ape::HashName("NoJump"), 0) & 1u) != 0;
            path.grindForwardOnly = (tag->u8(0x8b3aaec9, 0) & 1u) != 0;
            path.holdTrackEnd = (tag->u8(0xa8ea59b2, 0) & 1u) != 0;
            path.jumpHeight = tag->f(ape::HashName("JumpHeight"), -1);
            // (FUN_004a14c0, key 0xbc55788d: the property's word, its low byte)
            path.surface = uint8_t(tag->u32(ape::HashName("surface"), tag->u8(ape::HashName("surface"), 0)) & 0xffu);
            if (!tag->has(ape::HashName("Type"))) break;
            switch (tag->u32(ape::HashName("Type"), UINT32_MAX)) {
                case 2: return ClimbType::Rail;
                case 3: return ClimbType::Point;
                case 4: return ClimbType::Pole;
                case 5: return ClimbType::Zipline;
                case 6: return ClimbType::Swing;
                case 8: return ClimbType::Grind;
                case 9:
                    // FUN_0015e2d8 selects TAG2's second float for SuperSpring.
                    path.superSpringHeight = tag->f(0xa981483b, -1);
                    return ClimbType::Spring;
                case 10: return ClimbType::Sidle;
                case 12: return ClimbType::Crawl;
                case 17:
                    path.trackSpeed = tag->f(0xa981483b, -1);
                    return ClimbType::Track;
                default: return std::nullopt;
            }
        }
    }
    // Without that property the game hashes the complete token after the first underscore.
    std::string_view name = in.name;
    const size_t separator = name.find('_');
    if (separator == std::string_view::npos) return std::nullopt;
    name.remove_prefix(separator + 1);
    switch (ape::HashName(name.substr(0, name.find('_')))) {
        case ape::HashName("Rail"): return ClimbType::Rail;
        case ape::HashName("Point"): return ClimbType::Point;
        case ape::HashName("Pole"): return ClimbType::Pole;
        case ape::HashName("Zipline"): return ClimbType::Zipline;
        case ape::HashName("Hook"): return ClimbType::Swing;
        case ape::HashName("Grind"): return ClimbType::Grind;
        case ape::HashName("Track"): return ClimbType::Track;
        case ape::HashName("Spring"): return ClimbType::Spring;
        case ape::HashName("Sidle"): return ClimbType::Sidle;
        case ape::HashName("Crawl"): return ClimbType::Crawl;
        default: return std::nullopt;
    }
}

void finish(ClimbPath& p) {
    p.at.assign(p.pts.size(), 0.0f);
    for (size_t i = 1; i < p.pts.size(); ++i) p.at[i] = p.at[i - 1] + dist3(p.pts[i - 1], p.pts[i]);
}

// a spline definition's points (SPDP: position, out control, the next point's in control) sampled through m
std::vector<V3> sample(const std::vector<std::array<float, 9>>& points, const world::Mat4& m) {
    std::vector<V3> out;
    if (points.size() == 1) {
        out.push_back(transformCoordinate(m, {points[0][0], points[0][1], points[0][2]}));
        return out;
    }
    const ape::Spline sp = ape::BuildSpline(points, true);
    const int n = int(sp.segments.size()) * 8;
    for (int i = 0; i <= n; ++i) {
        const auto q = sp.Sample(float(i) / float(std::max(1, n)));
        out.push_back(transformCoordinate(m, {q[0], q[1], q[2]}));
    }
    return out;
}

}  // namespace

// the surface types' names (EBOOT 0xad1644, 25 entries: the index is the surface type the collision's SurfaceType
// property, a Spline TAG2's "surface" and the sounds' register 1 use; the unnamed ones are kept as their hashes)
int SurfaceTypeIndex(uint32_t nameHash) {
    static constexpr uint32_t kTable[25] = {
        0,           0x52a22276u, ape::HashName("dirt"), ape::HashName("grass"), ape::HashName("ice"),
        ape::HashName("metal"), ape::HashName("sand"), ape::HashName("stone"), 0x0431d44cu, 0x936c804cu,
        0x8828c26cu, 0x3e30d73du, 0x6c06695bu, ape::HashName("water"), ape::HashName("carpet"),
        0x03c5b738u, ape::HashName("rope"), ape::HashName("chain"), ape::HashName("pipe"), ape::HashName("vine"),
        ape::HashName("snow"), ape::HashName("bamboo"), ape::HashName("cable"), 0, 0};
    if (!nameHash) return 0;
    for (int i = 0; i < 25; ++i)
        if (kTable[i] == nameHash) return i;
    return 0;
}

const char* ClimbTypeName(ClimbType t) {
    switch (t) {
        case ClimbType::Point: return "Point";
        case ClimbType::Pole: return "Pole";
        case ClimbType::Rail: return "Rail";
        case ClimbType::Zipline: return "Zipline";
        case ClimbType::Sidle: return "Sidle";
        case ClimbType::Swing: return "Swing";
        case ClimbType::Crawl: return "Crawl";
        case ClimbType::Spring: return "Spring";
        case ClimbType::Grind: return "Grind";
        case ClimbType::Track: return "Track";
        case ClimbType::Count: break;
    }
    return "";
}

V3 ClimbPath::Pos(float s) const {
    if (pts.empty()) return {0, 0, 0};
    if (pts.size() == 1 || s <= 0) return pts.front();
    if (s >= Length()) return pts.back();
    const size_t i = size_t(std::upper_bound(at.begin(), at.end(), s) - at.begin());
    const float seg = at[i] - at[i - 1];
    const float t = seg > 1e-6f ? (s - at[i - 1]) / seg : 0.0f;
    V3 r;
    for (int k = 0; k < 3; ++k) r[size_t(k)] = pts[i - 1][size_t(k)] + (pts[i][size_t(k)] - pts[i - 1][size_t(k)]) * t;
    return r;
}

V3 ClimbPath::Tangent(float s) const {
    if (pts.size() < 2) return {0, 0, 1};
    size_t i = size_t(std::upper_bound(at.begin(), at.end(), std::clamp(s, 0.0f, Length() - 1e-4f)) - at.begin());
    i = std::clamp<size_t>(i, 1, pts.size() - 1);
    // (skip zero-length pieces)
    size_t a = i - 1, b = i;
    while (b + 1 < pts.size() && dist3(pts[a], pts[b]) < 1e-4f) ++b;
    V3 d{pts[b][0] - pts[a][0], pts[b][1] - pts[a][1], pts[b][2] - pts[a][2]};
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-6f) return {0, 0, 1};
    return {d[0] / l, d[1] / l, d[2] / l};
}

float ClimbPath::Closest(const V3& p, float* dist) const {
    float best = 1e30f, bestS = 0;
    if (pts.size() == 1) {
        *dist = dist3(p, pts[0]);
        return 0;
    }
    for (size_t i = 1; i < pts.size(); ++i) {
        const V3& a = pts[i - 1];
        const V3& b = pts[i];
        const V3 ab{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        float t = l2 > 1e-9f ? ((p[0] - a[0]) * ab[0] + (p[1] - a[1]) * ab[1] + (p[2] - a[2]) * ab[2]) / l2 : 0.0f;
        t = std::clamp(t, 0.0f, 1.0f);
        const V3 q{a[0] + ab[0] * t, a[1] + ab[1] * t, a[2] + ab[2] * t};
        const float d = dist3(p, q);
        if (d < best) best = d, bestS = at[i - 1] + (at[i] - at[i - 1]) * t;
    }
    *dist = best;
    return bestS;
}

void ClimbSet::Build(world::World& w, const ape::DirectorRuntime& directors, const Tuning& tuning) {
    m_cameras = LoadSplineCameras(w, tuning);
    m_paths.clear();
    m_highlights.clear();
    m_parentedSplines.clear();
    m_placedSplineTemplates.clear();
    const hp::Level& scene = w.Scene();
    const auto trackParent = [&](const ClimbPath& path, int parent, const world::Mat4& rest, int owner = -1, int bone = -1) {
        if (parent < 0 && bone < 0) return;
        ParentedSpline live;
        live.path = m_paths.size();
        live.parent = parent;
        live.owner = owner;
        live.bone = bone;
        const auto local = rest.inverse();
        live.right = transformCoordinate(local, path.right, true);
        live.forward = transformCoordinate(local, path.forward, true);
        for (const auto& pos : path.pts) live.points.push_back(transformCoordinate(local, pos));
        m_parentedSplines.push_back(std::move(live));
    };
    // the iProps' spline templates by name: Japan's are "Spline_Point_<Prop>" / "Spline_Pole_<Prop>", not
    // only "SPLINE_*": they are placed below with their iProps, not as level splines at the origin
    std::set<uint32_t> templates;
    for (const hp::Instance& in : scene.instances) {
        if (in.kind != "GINS" || !(in.flags & 0x400) || !startsWith(in.name, "INST_")) continue;
        const auto g = scene.geoms.find(in.defHash);
        if (g == scene.geoms.end() || !startsWith(g->second.name, "STATIC_")) continue;
        const world::EntityDef* def = w.Def(g->second.name.substr(7));
        if (!def || def->lifetime.empty()) continue;
        if (const ape::XmbNode life = directors.Def(def->lifetime))
            for (auto st = life.FirstChild("state"); st; st = st.NextSibling("state"))
                for (auto ev = st.FirstChild(); ev; ev = ev.NextSibling())
                    for (auto a = ev.FirstChild(); a; a = a.NextSibling())
                        if (const char* d = a.GetString("Def"); d && a.NameHash() == ape::HashName("SpawnObject") && startsWith(d, "SPLINE_"))
                            templates.insert(ape::HashName(d));
    }
    // A placed prefab also places the SPIS children of its geometry template.
    std::multimap<uint32_t, const hp::Instance*> placements;
    for (const hp::Instance& in : scene.instances)
        if (in.kind == "GINS" && (in.flags & 1) && in.nameHash != in.defHash)
            placements.emplace(in.defHash, &in);
    // the level's authored climb splines
    std::vector<int> scenePaths(scene.instances.size(), -1);
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const hp::Instance& in = scene.instances[i];
        if (in.kind != "SPIS" || in.name.starts_with("SPLINE_")) continue;   // (the iProps' templates: placed below)
        if (templates.count(in.nameHash)) continue;
        ClimbPath p;
        const auto type = sceneClimbType(scene, in, p);
        if (!type) continue;
        const auto pts = scene.splinePoints.find(in.defHash);
        if (pts == scene.splinePoints.end() || pts->second.empty()) continue;
        p.type = *type;
        p.name = in.name;
        const world::Mat4 transform = w.InstanceWorld(in);
        if (in.parent >= 0) {
            const hp::Instance* root = &in;
            for (int depth = 0; root->parent >= 0 && depth < 64; ++depth) root = &scene.instances[size_t(root->parent)];
            const auto [first, last] = placements.equal_range(root->nameHash);
            if (first != last && root->kind == "GINS" && (root->flags & 0x401) == 0x400) {
                const hp::Instance& part = scene.instances[size_t(in.parent)];
                const world::Mat4 partWorld = w.InstanceWorld(part);
                const world::Mat4 local = partWorld.inverse() * transform;
                const world::Mat4 fromRoot = w.InstanceWorld(*root).inverse() * partWorld;
                const auto points = sample(pts->second, local);
                for (auto it = first; it != last; ++it) {
                    const hp::Instance& placed = *it->second;
                    const world::Mat4 partPlaced = w.InstanceWorld(placed) * fromRoot;
                    ParentedSpline binding;
                    binding.path = m_paths.size();
                    binding.prefabPlacement = &placed;
                    binding.prefabRoot = root;
                    binding.prefabPart = &part;
                    binding.points = points;
                    if (p.type == ClimbType::Point && binding.points.size() > 1) binding.points.resize(1);
                    binding.right = {local.at(0, 0), local.at(1, 0), local.at(2, 0)};
                    binding.forward = {local.at(0, 2), local.at(1, 2), local.at(2, 2)};
                    ClimbPath clone = p;
                    clone.name = placed.name;
                    clone.right = transformCoordinate(partPlaced, binding.right, true);
                    clone.forward = transformCoordinate(partPlaced, binding.forward, true);
                    for (const V3& q : binding.points) clone.pts.push_back(transformCoordinate(partPlaced, q));
                    finish(clone);
                    m_paths.push_back(std::move(clone));
                    m_parentedSplines.push_back(std::move(binding));
                }
                continue;
            }
        }
        p.pts = sample(pts->second, transform);
        p.right = {transform.at(0, 0), transform.at(1, 0), transform.at(2, 0)};
        p.forward = {transform.at(0, 2), transform.at(1, 2), transform.at(2, 2)};
        // (a spire is the top of its two points: the point Sly perches on)
        if (p.type == ClimbType::Point && p.pts.size() > 1) p.pts = {p.pts.front()};
        for (int parent = in.parent, depth = 0; parent >= 0 && depth < 64; parent = scene.instances[size_t(parent)].parent, ++depth) {
            const auto& node = scene.instances[size_t(parent)];
            const int render = w.RenderInstance(node.nameHash);
            if (render < 0) continue;
            trackParent(p, render, w.InstanceWorld(node));
            break;
        }
        finish(p);
        if (p.type == ClimbType::Sidle) {
            scenePaths[i] = int(m_paths.size());
            p.closed = p.pts.size() > 2 && ape::BuildSpline(pts->second, true).Closed();
        }
        m_paths.push_back(std::move(p));
    }
    // The retail attachment keeps the ledge and its child as a pair.
    // Only the parent accepts attachments. The child selects the facing.
    for (size_t i = 0; i < scenePaths.size(); ++i) {
        const int guide = scenePaths[i], parent = scene.instances[i].parent;
        if (guide < 0 || parent < 0 || scenePaths[size_t(parent)] < 0) continue;
        m_paths[size_t(scenePaths[size_t(parent)])].sidleGuide = guide;
        m_paths[size_t(guide)].enabled = false;
    }
    // ropes: Rope_<kind><Name>_01 and _02
    std::map<std::string, std::pair<V3, V3>> ropes;
    std::map<std::string, int> ends;
    for (const hp::Instance& in : scene.instances) {
        if (in.kind != "PNTC" || !startsWith(in.name, "Rope_") || in.name.size() < 4) continue;
        const std::string suffix = in.name.substr(in.name.size() - 3);
        if (suffix != "_01" && suffix != "_02") continue;
        const std::string base = in.name.substr(0, in.name.size() - 3);
        const world::Mat4 m = w.InstanceWorld(in);
        const V3 p{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        (suffix == "_01" ? ropes[base].first : ropes[base].second) = p;
        ends[base] |= suffix == "_01" ? 1 : 2;
    }
    for (const auto& [base, ab] : ropes) {
        if (ends[base] != 3) continue;
        ClimbPath p;
        p.type = startsWith(base, "Rope_zip") ? ClimbType::Zipline : ClimbType::Rail;
        p.name = base;
        // (a zipline runs from its high end down)
        V3 a = ab.first, b = ab.second;
        if (p.type == ClimbType::Zipline && b[1] > a[1]) std::swap(a, b);
        p.pts = {a, b};
        finish(p);
        m_paths.push_back(std::move(p));
    }
    // the iProps' splines: their lifetime's SpawnObject Def="SPLINE_*" with its AttachObject offset
    for (const hp::Instance& in : scene.instances) {
        if (in.kind != "GINS" || !(in.flags & 0x400) || !startsWith(in.name, "INST_")) continue;
        const auto g = scene.geoms.find(in.defHash);
        if (g == scene.geoms.end() || !startsWith(g->second.name, "STATIC_")) continue;
        const world::EntityDef* def = w.Def(g->second.name.substr(7));
        if (!def || def->lifetime.empty()) continue;
        const ape::XmbNode life = directors.Def(def->lifetime);
        if (!life) continue;
        std::string spline, splineObject;
        ape::XmbNode attachment;
        V3 offset{0, 0, 0};
        for (auto st = life.FirstChild("state"); st; st = st.NextSibling("state"))
            for (auto ev = st.FirstChild(); ev; ev = ev.NextSibling())
                for (auto a = ev.FirstChild(); a; a = a.NextSibling()) {
                    const char* d = a.GetString("Def");
                    if (a.NameHash() == ape::HashName("SpawnObject") && d && startsWith(d, "SPLINE_")) {
                        spline = d;
                        attachment = {};
                        const char* object = a.GetString("object");
                        splineObject = object ? object : "";
                    }
                    const char* object = a.GetString("object");
                    const char* target = a.GetString("target");
                    if (a.NameHash() == ape::HashName("AttachObject") && object && target &&
                        ape::HashName(splineObject) == ape::HashName(object) && ape::HashName(target) == ape::HashName("This")) {
                        attachment = a;
                        a.GetFloat(ape::HashName("PosX"), &offset[0], 0);
                        a.GetFloat(ape::HashName("PosY"), &offset[1], 0);
                        a.GetFloat(ape::HashName("POSZ"), &offset[2], 0);
                    }
                }
        if (spline.empty() || !attachment) continue;
        const auto pts = scene.splinePoints.find(ape::HashName(spline));
        if (pts == scene.splinePoints.end() || pts->second.empty()) continue;
        const uint32_t splineHash = ape::HashName(spline);
        const auto instance = std::find_if(scene.instances.begin(), scene.instances.end(), [&](const auto& src) {
            return src.kind == "SPIS" && src.nameHash == splineHash;
        });
        world::Mat4 m = w.InstanceWorld(in);
        world::Mat4 anchorRest = m;
        int renderParent = w.RenderInstance(in.nameHash);
        int owner = -1, bone = -1;
        const auto& p0 = pts->second.front();
        if (std::fabs(p0[0]) + std::fabs(p0[1]) + std::fabs(p0[2]) < 0.5f) {
            // AttachObject's executor (FUN_004c3750, parser FUN_004c3148) sets the spawned object's local transform
            // to the action's own frame: the rotation from RotX / RotY / RotZ (none of the iProps' spline attachments
            // has one: identity) and PosX / PosY / PosZ, under the target's part. The spline template's authored
            // basis is not kept: the live drain pipe spline's x row is its bone's (+z), not the template's turned twice.
            world::Mat4 attachmentFrame;
            for (int i = 0; i < 3; ++i) attachmentFrame.at(i, 3) = offset[size_t(i)];
            const char* part = attachment.GetString("Part");
            bool resolvedPart = false;
            if (auto* target = w.Find(in.name)) {
                world::Entity resolved;
                const char* locator = attachment.GetString("LOCATOR");
                w.Attach(resolved, *target, part ? part : "", locator ? locator : "", attachmentFrame);
                if (resolved.attachBone >= 0 && size_t(resolved.attachBone) < target->model.size()) {
                    owner = target->id;
                    bone = resolved.attachBone;
                    anchorRest = m * target->model[size_t(bone)];
                    m = anchorRest * resolved.attachLocal;
                    resolvedPart = true;
                } else if (resolved.attachPart >= 0) {
                    owner = target->id;
                    const auto& attachmentPart = target->parts[size_t(resolved.attachPart)];
                    anchorRest = m * attachmentPart.local;
                    renderParent = attachmentPart.instance;
                    m = anchorRest * resolved.attachLocal;
                    resolvedPart = true;
                }
            }
            if (!resolvedPart) {
                // Physics-driven parts can have a BONS bind pose without an animation skeleton.
                const uint32_t partName = part ? ape::HashName(part) : 0;
                const auto& binds = g->second.bones;
                const auto bind = std::find_if(binds.begin(), binds.end(), [partName](const hp::Bone& b) {
                    return partName && b.nameHash == partName;
                });
                if (bind != binds.end()) {
                    const auto local = hp::Transform::fromBasis(bind->xBasis, bind->zBasis, bind->position, {1, 1, 1});
                    m = m * world::FromTransform(local) * attachmentFrame;
                } else {
                    m = m * attachmentFrame;
                }
            }
        }
        ClimbPath p;
        p.type = startsWith(spline, "SPLINE_POLE") ? ClimbType::Pole : ClimbType::Point;
        p.right = {m.at(0, 0), m.at(1, 0), m.at(2, 0)};
        if (instance != scene.instances.end()) {
            const auto type = sceneClimbType(scene, *instance, p);
            if (type == ClimbType::Swing || type == ClimbType::Spring ||
                type == ClimbType::Grind || type == ClimbType::Track)
                p.type = *type;
        }
        p.forward = {m.at(0, 2), m.at(1, 2), m.at(2, 2)};
        p.name = in.name;
        if (const char* part = attachment.GetString("Part"); part && *part) {
            p.colPartOwner = in.nameHash;
            p.colPartName = ape::HashName(part);
        }
        // the curve through the points and their handles, as the other placed splines: retail's climb states sample
        // the spline itself (FUN_005927c8), and the drain pipe's handles bow it by a few cm between its ends
        p.pts = sample(pts->second, m);
        if (p.type == ClimbType::Point) p.pts = {p.pts.front()};
        m_placedSplineTemplates.insert(splineHash);
        trackParent(p, renderParent, anchorRest, owner, bone);
        finish(p);
        m_paths.push_back(std::move(p));
    }
}

bool ClimbSet::AddScriptSpline(world::World& w, const hp::Instance& source, int entity) {
    if (m_placedSplineTemplates.contains(source.nameHash)) return false;
    const auto* clone = w.Get(entity);
    if (!clone) return false;
    const auto& scene = w.Scene();
    ClimbPath path;
    const auto type = sceneClimbType(scene, source, path);
    const auto points = scene.splinePoints.find(source.defHash);
    if (!type || points == scene.splinePoints.end() || points->second.empty()) return false;

    // The director clone follows the entity's attachment transform and visibility.
    auto basis = w.InstanceWorld(source);
    for (int i = 0; i < 3; ++i) basis.at(i, 3) = 0;
    ParentedSpline binding;
    binding.path = m_paths.size();
    binding.owner = clone->id;
    binding.scriptSpawn = true;
    binding.points = sample(points->second, basis);
    if (*type == ClimbType::Point) binding.points.resize(1);
    binding.right = {basis.at(0, 0), basis.at(1, 0), basis.at(2, 0)};
    binding.forward = {basis.at(0, 2), basis.at(1, 2), basis.at(2, 2)};

    path.type = *type;
    path.name = clone->object.empty() ? clone->name : clone->object;
    path.enabled = clone->visible;
    for (const auto& point : binding.points) path.pts.push_back(transformCoordinate(clone->world, point));
    path.right = transformCoordinate(clone->world, binding.right, true);
    path.forward = transformCoordinate(clone->world, binding.forward, true);
    finish(path);
    Enable(source.name, false);
    m_paths.push_back(std::move(path));
    m_parentedSplines.push_back(std::move(binding));
    return true;
}

void ClimbSet::UpdateSplineParents(world::World& w, const Player& collision) {
    if (!w.Render()) return;
    const auto& instances = w.Render()->instances;
    for (auto& spline : m_parentedSplines) {
        const auto* owner = spline.owner >= 0 ? w.Get(spline.owner) : nullptr;
        auto& path = m_paths[spline.path];
        world::Mat4 transform;
        if (spline.prefabPlacement) {
            if (!owner) owner = w.Find(spline.prefabPlacement->name);
            if (!owner) {
                path.parentVisible = spline.owner < 0;
                continue;
            }
            spline.owner = owner->id;
            path.parentVisible = owner->visible;
            // The same prefab part that carries the ring follows the entity's skeleton.
            const auto part = std::find_if(owner->parts.begin(), owner->parts.end(), [&](const world::Part& candidate) {
                return candidate.instance >= 0 && size_t(candidate.instance) < instances.size() &&
                       instances[size_t(candidate.instance)].nameHash == spline.prefabPart->nameHash;
            });
            if (part != owner->parts.end()) {
                path.parentVisible &= !part->hidden;
                transform = instances[size_t(part->instance)].world;
            } else {
                transform = owner->world * w.InstanceWorld(*spline.prefabRoot).inverse() * w.InstanceWorld(*spline.prefabPart);
            }
        } else if (spline.scriptSpawn) {
            path.enabled = owner && owner->visible;
            if (!owner) continue;
            transform = owner->world;
        } else if (spline.bone >= 0) {
            if (!owner || size_t(spline.bone) >= owner->model.size()) continue;
            transform = owner->world * owner->model[size_t(spline.bone)];
        } else {
            if ((spline.owner >= 0 && !owner) || size_t(spline.parent) >= instances.size()) continue;
            transform = instances[size_t(spline.parent)].world;
            // a level spline is a part of the geometry it hangs under: it is there while that instance is (a
            // parked prefab template -- GINS 0x410 without the placed bit, World::Load hides it -- has no climb either:
            // Japan Village's STATIC_RopeA10m..35m art layout at x -10..-35, z 0, nowhere placed, left six invisible
            // poles Sly climbed over the bridge; an adopted or shown template's parts are visible again)
            if (spline.owner < 0) {
                const bool shown = instances[size_t(spline.parent)].visible;
                if (shown != path.parentVisible && std::getenv("SLY4_CLIMB_DEBUG"))
                    std::fprintf(stderr, "climb %s: its geometry %s\n", path.name.c_str(), shown ? "shown" : "hidden");
                path.parentVisible = shown;
            }
        }
        if (path.colPartName)
            transform = collision.ClimbPartMotion(path.colPartOwner, path.colPartName) * transform;
        world::Mat4 delta;
        if (spline.hasLast) {
            world::Mat4 last;
            last.m = spline.last;
            delta = transform * last.inverse();
        }
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) path.motion[size_t(r * 4 + c)] = delta.at(r, c);
        spline.last = transform.m;
        spline.hasLast = true;
        path.right = transformCoordinate(transform, spline.right, true);
        path.forward = transformCoordinate(transform, spline.forward, true);
        for (size_t i = 0; i < path.pts.size(); ++i) path.pts[i] = transformCoordinate(transform, spline.points[i]);
        finish(path);
    }
}

void ClimbSet::Enable(const std::string& name, bool on) {
    std::string base = name;
    if (base.size() > 3 && (base.ends_with("_01") || base.ends_with("_02"))) base = base.substr(0, base.size() - 3);
    for (ClimbPath& p : m_paths)
        if (ape::HashName(p.name) == ape::HashName(base)) p.enabled = on;
}

int ClimbSet::Nearest(const V3& p, unsigned mask, float radius, float below, float above, float* s) const {
    int best = -1;
    float bestD = 1e30f;
    for (size_t i = 0; i < m_paths.size(); ++i) {
        const ClimbPath& c = m_paths[i];
        if (!c.IsEnabled() || !(mask & ClimbMask(c.type))) continue;
        float d = 0;
        float at = c.Closest(p, &d);
        V3 q = c.Pos(at);
        // a pole: the point at Sly's height within its length
        const float dy = q[1] - p[1];
        const float h = std::hypot(q[0] - p[0], q[2] - p[2]);
        if (h > radius || dy < -below || dy > above) continue;
        if (d < bestD) bestD = d, best = int(i), *s = at;
    }
    return best;
}

}  // namespace cane::sly4

namespace cane::sly4 {
namespace {

world::Mat4 ropeSegmentTransform(const ClimbPath& path, float s, int axis, float start) {
    const V3 at = path.Pos(s), t = path.Tangent(s);
    const bphys::Vec3 along{t[0], t[1], t[2]};
    const bphys::Vec3 up = std::fabs(t[1]) > 0.95f ? bphys::Vec3{1, 0, 0} : bphys::Vec3{0, 1, 0};
    const bphys::Vec3 side = normalized(cross(along, up));
    const bphys::Vec3 normal = cross(side, along);
    bphys::Vec3 cols[3];
    cols[axis] = along;
    cols[(axis + 1) % 3] = axis == 1 ? side : normal;
    cols[(axis + 2) % 3] = axis == 1 ? normal : side;
    world::Mat4 m;
    for (int row = 0; row < 3; ++row) {
        for (int c = 0; c < 3; ++c) m.at(row, c) = cols[c][row];
        m.at(row, 3) = at[size_t(row)] - along[row] * start;
    }
    return m;
}

}  // namespace

void ClimbSet::UpdateHighlights(world::World& w, ape::DirectorRuntime& directors, const Tuning& tuning,
                                std::span<const Player* const> players) {
    // Script hashes by attach type in FUN_0012eb80's table at 0xacac68.
    struct Style {
        const char* ability;
        const char* script;
    };
    static constexpr Style styles[]{
        {"ClimbPoint", "Sly_AttachFX_Point"},
        {"ClimbPole", "Sly_AttachFX_Pole"},
        {"ClimbRail", "Sly_AttachFX_Rail"},
        {"ClimbZipline", "Sly_AttachFX_Rail"},
        {"ClimbSidle", "Sly_AttachFX_Rail"},
        {"ClimbSwing", "Sly_AttachFX_Rail"},
        {"ClimbSpring", "Sly_AttachFX_Point"},
        {"ClimbGrind", "Sly_AttachFX_Rail"},
        {"ClimbGrind", "Sly_AttachFX_Rail"},
        {"Crawl", "Sly_AttachFX_Crawl"},
    };
    static_assert(std::size(styles) == size_t(ClimbType::Count));
    struct Location {
        size_t path;
        float along;
        float distance;
    };
    constexpr size_t maxNearby = 8;
    const float range = tuning.Float("Entity.Character.ClimbHighlights.Distance", 15.0f);
    const int raycast = int(tuning.Float("Entity.Character.ClimbHighlights.Raycast", 7.0f));
    const float margin = tuning.Float("Entity.Character.ClimbHighlights.OccludeDistMin", 0.5f);
    std::map<size_t, Location> visible;
    for (const Player* player : players) {
        if (!player || player->Dead() || player->Rewinding()) continue;
        const float* p = player->Position();
        const V3 origin{p[0], p[1], p[2]};
        unsigned mask = 0;
        for (size_t i = 0; i < std::size(styles); ++i)
            if (player->HasAbility(styles[i].ability)) mask |= 1u << i;
        std::vector<Location> nearby;
        nearby.reserve(maxNearby);
        // FUN_0012d3b0 ranks eight enabled paths the character can use.
        for (size_t i = 0; i < m_paths.size(); ++i) {
            const ClimbPath& path = m_paths[i];
            if (!path.IsEnabled() || path.pts.empty() || int(i) == player->ClimbIndex() ||
                !(mask & ClimbMask(path.type))) continue;
            float distance;
            const float along = path.Closest(origin, &distance);
            if (distance > range) continue;
            const auto at = std::upper_bound(nearby.begin(), nearby.end(), distance,
                [](float d, const Location& location) { return d < location.distance; });
            if (nearby.size() == maxNearby && at == nearby.end()) continue;
            nearby.insert(at, {i, along, distance});
            if (nearby.size() > maxNearby) nearby.pop_back();
        }
        for (const Location& location : nearby) {
            const ClimbPath& path = m_paths[location.path];
            if ((raycast & 3) && (!(raycast & 4) || path.raycastHighlight) && location.distance > margin) {
                const V3 pos = path.Pos(location.along);
                V3 end;
                const float t = 1.0f - margin / location.distance;
                for (size_t axis = 0; axis < end.size(); ++axis)
                    end[axis] = std::lerp(origin[axis], pos[axis], t);
                if (player->RayHit(origin.data(), end.data(), nullptr, nullptr)) continue;
            }
            // Split-screen players who see the same path share one world effect.
            const auto [where, inserted] = visible.try_emplace(location.path, location);
            if (!inserted && location.distance < where->second.distance) where->second = location;
        }
    }

    std::erase_if(m_highlights, [&](const Highlight& highlight) {
        if (visible.contains(highlight.path)) return false;
        highlight.script->ChangeState("end");
        highlight.script->oneShot = true;
        return true;
    });
    static constexpr const char* emitters[]{"Emitter", "Emitter2", "Emitter3", "Emitter4", "Emitter5"};
    for (const auto& [index, location] : visible) {
        const ClimbPath& path = m_paths[index];
        auto at = std::find_if(m_highlights.begin(), m_highlights.end(),
                               [&](const Highlight& active) { return active.path == index; });
        if (at == m_highlights.end()) {
            const char* script = styles[size_t(path.type)].script;
            if (!directors.Def(script)) continue;
            auto* started = directors.Start(script, "start", nullptr, nullptr, nullptr,
                ape::Director_OwnEffectsFlag | ape::Director_ReleaseEffectsOnEndFlag);
            if (!started) continue;
            m_highlights.push_back({index, started});
            at = std::prev(m_highlights.end());
        }
        std::array<world::Entity*, std::size(emitters)> effects{};
        size_t count = 0;
        for (const char* name : emitters) {
            auto* effect = w.Get(at->script->Object(name));
            if (!effect) break;
            effects[count++] = effect;
        }
        if (!count) continue;
        // The original distributes the emitters over up to two metres of the path around the nearest point.
        const float half = std::min(path.Length() * 0.5f, 1.0f);
        const float centre = std::clamp(location.along, half, path.Length() - half);
        const float step = 2.0f * half / float(count);
        const bool point = path.type == ClimbType::Point || path.type == ClimbType::Spring || half == 0;
        for (size_t slot = 0; slot < count; ++slot) {
            if (point) {
                w.SetTransform(*effects[slot], world::Translate(path.Pos(0)));
                continue;
            }
            const float start = centre - half + float(slot) * step;
            const V3 a = path.Pos(start), b = path.Pos(start + step);
            const V3 tangent = path.Tangent(start + step * 0.5f);
            const bphys::Vec3 chord{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            const bphys::Vec3 direction = bphys::len2(chord) > 1.0e-10f
                ? bphys::normalized(chord) : bphys::Vec3{tangent[0], tangent[1], tangent[2]};
            std::array<bphys::Vec3, 3> axis;
            if (path.type == ClimbType::Pole) {
                axis[1] = direction;
                const bphys::Vec3 z = bphys::cross(bphys::Vec3{1, 0, 0}, direction);
                axis[2] = bphys::len2(z) > 1.0e-10f ? bphys::normalized(z) : bphys::perpendicular(direction);
                axis[0] = bphys::cross(axis[1], axis[2]);
            } else {
                axis[0] = direction;
                const bphys::Vec3 z = bphys::cross(direction, bphys::Vec3{0, 1, 0});
                axis[2] = bphys::len2(z) > 1.0e-10f ? bphys::normalized(z) : bphys::perpendicular(direction);
                axis[1] = bphys::cross(axis[2], axis[0]);
            }
            world::Mat4 transform;
            for (int k = 0; k < 3; ++k) {
                transform.at(0, k) = axis[k].x;
                transform.at(1, k) = axis[k].y;
                transform.at(2, k) = axis[k].z;
                transform.at(k, 3) = (a[k] + b[k]) * 0.5f;
            }
            w.SetTransform(*effects[slot], transform);
        }
    }
}

void ClimbSet::BuildRopes(world::World& w, const std::vector<const ape::XmblDocument*>& entityDocs, const Tuning& tuning) {
    for (const RopeVisual& r : m_ropes)
        for (int id : r.segments) w.Remove(id);
    m_ropes.clear();
    m_ropeTime = 0;
    // the rope definitions: by name, and the level's by SplineType (rail / zipline)
    std::map<uint32_t, ape::XmbNode> byName;
    std::map<uint32_t, ape::XmbNode> bySpline;
    for (const ape::XmblDocument* doc : entityDocs) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode r = defs.FirstChild("rope"); r; r = r.NextSibling("rope")) {
                const char* n = r.GetString("Name");
                if (!n) continue;
                byName[ape::HashName(n)] = r;
                if (const char* st = r.GetString("SplineType")) bySpline[ape::HashName(st)] = r;
            }
    }
    const hp::Level& scene = w.Scene();
    for (size_t i = 0; i < m_paths.size(); ++i) {
        ClimbPath& p = m_paths[i];
        if (!startsWith(p.name, "Rope_") || p.pts.size() < 2) continue;
        const auto startPoint = scene.instanceByName.find(ape::HashName(p.name + "_01"));
        ape::XmbNode def;
        if (scene.cooked && startPoint != scene.instanceByName.end()) {
            const auto* chunk = scene.instances[size_t(startPoint->second)].chunk;
            if (chunk) for (const auto& child : chunk->children) {
                if (child.name() != "TAG2") continue;
                const auto tag = hp::Tag2::parse(child.inlinePayload(scene.cooked->raw));
                if (!tag || tag->type() != ape::HashName("Rope")) continue;
                // FUN_000d06b0 looks up the rope entity definition from this property.
                const auto found = byName.find(tag->u32(0x79f40122, 0));
                if (found != byName.end()) def = found->second;
            }
        }
        const bool tagged = bool(def);
        if (!def) {
            const auto fallback = bySpline.find(ape::HashName(p.type == ClimbType::Zipline ? "zipline" : "rail"));
            if (fallback == bySpline.end()) continue;
            def = fallback->second;
        }
        std::string segment;
        const char* type = nullptr;
        const char* surfaceType = nullptr;
        float axialScale = 1;
        std::map<uint32_t, float> attributes;
        std::set<uint32_t> inherited;
        for (auto r = def; r;) {
            const auto name = ape::HashName(r.GetString("Name"));
            if (!inherited.insert(name).second) break;
            if (const ape::XmbNode sg = r.FirstChild("segment"); sg && segment.empty())
                if (const char* d = sg.GetString("Def")) segment = d;
            if (!type) type = r.GetString("SplineType");
            if (!surfaceType) surfaceType = r.GetString("SurfaceType");
            for (const char* name : {"Spacing", "Tension", "SegmentMass", "DampingLocal", "DampingWorld", "SpringRetract", "SpringExtend"}) {
                float value;
                if (const auto hash = ape::HashName(name); r.GetFloat(hash, &value, 0) == 0)
                    attributes.try_emplace(hash, value);
            }
            const float unit[2]{1, 1};
            float scale[2];
            if (!attributes.contains(ape::HashName("SegmentScale")) && r.GetVec2(ape::HashName("SegmentScale"), scale, unit) == 0) {
                axialScale = scale[1];
                attributes.emplace(ape::HashName("SegmentScale"), axialScale);
            }
            const char* from = r.GetString("FROM");
            const auto it = from ? byName.find(ape::HashName(from)) : byName.end();
            r = it == byName.end() ? ape::XmbNode() : it->second;
        }
        const auto value = [&](const char* name, float defValue) {
            const auto it = attributes.find(ape::HashName(name));
            return it != attributes.end() ? it->second : defValue;
        };
        const auto tuned = [&](const char* name, const char* key, float defValue) {
            const float authored = value(name, -1);
            return authored >= 0 ? authored : tuning.Float(key, defValue);
        };
        // FUN_001baffc: the definition's SurfaceType (inherited through FROM) as its index in the surface table
        if (surfaceType)
            if (const int index = SurfaceTypeIndex(ape::HashName(surfaceType)); index > 0) p.surface = uint8_t(index);
        if (tagged && type) {
            switch (ape::HashName(type)) {
                case ape::HashName("Rail"): p.type = ClimbType::Rail; break;
                case ape::HashName("Zipline"): p.type = ClimbType::Zipline; break;
                case ape::HashName("Pole"): p.type = ClimbType::Pole; break;
                default: break;
            }
        }
        const auto g = scene.geoms.find(ape::HashName(segment));
        if (segment.empty() || g == scene.geoms.end()) continue;
        // the segment's long axis and length (its bounds)
        int axis = 0;
        float ext[3];
        for (int k = 0; k < 3; ++k) ext[k] = g->second.bboxMax[size_t(k)] - g->second.bboxMin[size_t(k)];
        for (int k = 1; k < 3; ++k)
            if (ext[k] > ext[axis]) axis = k;
        RopeVisual rv;
        rv.path = i;
        rv.segmentAxis = axis;
        rv.segmentStart = g->second.bboxMin[size_t(axis)];
        const float spacing = value("Spacing", 0);
        rv.restLength = ext[1] * axialScale * (1.0f + spacing);
        rv.mass = tuned("SegmentMass", "Entity.Rope.SegmentMass", 7.5f);
        rv.localDamp = tuned("DampingLocal", "Entity.Rope.DampingLocal", 0.085f);
        rv.worldDamp = tuned("DampingWorld", "Entity.Rope.DampingWorld", 0.015f);
        rv.retract = tuned("SpringRetract", "Entity.Rope.SpringConstRetract", 400.0f);
        rv.extend = tuned("SpringExtend", "Entity.Rope.SpringConstExtend", 0.75f);
        const float tension = tuned("Tension", "Entity.Rope.Tension", 2.5f);
        if (tagged && tension > 0 && rv.restLength > 0 && rv.mass > 0 && p.Length() > 0) {
            // The point-pair constructor divides the span by the tension-scaled rest length.
            const int count = std::max(1, int(std::round(p.Length() / (rv.restLength * tension))));
            rv.nodes.resize(size_t(count) + 1);
            for (int node = 0; node <= count; ++node) {
                const auto pos = p.Pos(p.Length() * float(node) / float(count));
                rv.nodes[size_t(node)].pos = {pos[0], pos[1], pos[2]};
            }
            p.pts.resize(rv.nodes.size());
            for (size_t node = 0; node < rv.nodes.size(); ++node) {
                const auto& pos = rv.nodes[node].pos;
                p.pts[node] = {pos.x, pos.y, pos.z};
            }
            finish(p);
        }
        const float step = std::max(0.05f, ext[axis] + spacing);
        for (float s = 0; s < p.Length(); s += step) {
            if (world::Entity* e = w.SpawnGeom(segment, ropeSegmentTransform(p, s, axis, rv.segmentStart)))
                rv.segments.push_back(e->id);
        }
        m_ropes.push_back(std::move(rv));
    }
}

void ClimbSet::UpdateRopes(world::World& w, const Tuning& tuning, float dt, std::span<const RopeRider> riders) {
    if (m_ropes.empty()) return;
    m_ropeTime += dt;
    const float frequency = tuning.Float("Entity.Rope.SolverFreqMin", 180);
    const int steps = std::max(1, int(std::round(dt * frequency)));
    const float h = dt / float(steps);
    constexpr float degreesToRadians = 0.0174532925f;
    const float heading = tuning.Float("Entity.Rope.Wind.Heading", 33) * degreesToRadians;
    const auto freqs = tuning.Has("Entity.Rope.Wind.Freq") ? tuning.Vec3("Entity.Rope.Wind.Freq") : V3{0.15f, 0.231f, 0.934f};
    const auto magnitudes = tuning.Has("Entity.Rope.Wind.Magnitude") ? tuning.Vec3("Entity.Rope.Wind.Magnitude") : V3{15.8f, 24.4f, 18.7f};
    float gust = 0;
    for (size_t i = 0; i < freqs.size(); ++i)
        gust += 0.5f * magnitudes[i] * (1.0f + std::sin(m_ropeTime * freqs[i]));
    const bphys::Vec3 wind = bphys::Vec3{std::cos(heading), 0, std::sin(heading)} * (gust * h);
    const bphys::Vec3 gravity{0, -std::fabs(tuning.Float("Havok.Default.Gravity", 9.8f)) *
        tuning.Float("Entity.Rope.GravityScalar", 2.25f) * h, 0};
    const bool simulate = int(tuning.Float("Entity.Rope.UpdateMode", 3)) != 0 && dt > 0;
    for (RopeVisual& r : m_ropes) {
        ClimbPath& path = m_paths[r.path];
        if (path.IsEnabled() != r.shown) {
            r.shown = path.IsEnabled();
            for (int id : r.segments)
                if (world::Entity* e = w.Get(id)) w.SetVisible(*e, r.shown);
        }
        if (!r.shown || !simulate || r.nodes.empty()) continue;

        // FUN_001bc5c8 adds each attached character's mass at its spline parameter.
        for (auto& node : r.nodes) node.mass = r.mass;
        const size_t last = r.nodes.size() - 1;
        for (const RopeRider& rider : riders) {
            if (rider.path != int(r.path)) continue;
            const float at = std::clamp(rider.parameter, 0.0f, 1.0f) * float(last);
            const size_t left = std::min(size_t(at), last - 1);
            const float fraction = at - float(left);
            r.nodes[left].mass += 100.0f * (1.0f - fraction);
            r.nodes[left + 1].mass += 100.0f * fraction;
        }
        // FUN_001bc0f0 integrates spring and tangent damping impulses before moving the nodes.
        for (int step = 0; step < steps; ++step) {
            for (size_t i = 0; i < last; ++i) {
                auto& a = r.nodes[i];
                auto& b = r.nodes[i + 1];
                const auto delta = b.pos - a.pos;
                const float length = len(delta);
                if (length < 1e-5f) continue;
                const auto dir = delta / length;
                const float stretch = length - r.restLength;
                const float spring = stretch * (stretch >= 0 ? r.retract : r.extend);
                const float damping = dot(b.vel - a.vel, dir) * r.localDamp;
                a.impulse += dir * (spring + damping * a.mass);
                b.impulse -= dir * (spring + damping * b.mass);
            }
            for (size_t i = 1; i < last; ++i) {
                auto& node = r.nodes[i];
                node.vel = (node.vel + gravity + (node.impulse + wind) / node.mass) * (1.0f - r.worldDamp);
                node.pos += node.vel * h;
            }
            for (auto& node : r.nodes) node.impulse = {};
        }
        for (size_t i = 0; i < r.nodes.size(); ++i) {
            const auto& pos = r.nodes[i].pos;
            path.pts[i] = {pos.x, pos.y, pos.z};
        }
        finish(path);
        for (size_t i = 0; i < r.segments.size(); ++i) {
            if (world::Entity* e = w.Get(r.segments[i])) {
                const float s = path.Length() * float(i) / float(r.segments.size());
                w.SetTransform(*e, ropeSegmentTransform(path, s, r.segmentAxis, r.segmentStart));
            }
        }
    }
}

size_t ClimbSet::RopeSegments() const {
    size_t n = 0;
    for (const RopeVisual& r : m_ropes) n += r.segments.size();
    return n;
}

}  // namespace cane::sly4
