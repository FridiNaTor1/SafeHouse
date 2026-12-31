// The Marker entities (the goal markers): see markers.h.
#include "markers.h"

#include "../../ape-common/gui/gui_widget.h"
#include "../../ape-common/gui/hud_projection.h"
#include "agl/agl.h"
#include "agl/agl_internal.h"
#include "level.h"
#include "name_hash.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cane::sly4 {

namespace {

constexpr float kDeg = 3.14159265358979f / 180.0f;
constexpr uint32_t kFooter = 0x3d6a1c6cu, kText = 0xbd10d20cu, kType = 0xc9796122u, kSpin = 0x291411aeu;

const char* str(const ape::XmbNode& n, uint32_t key) {
    const char* v = n ? n.GetString(key) : nullptr;
    return v ? v : nullptr;
}

// the spawned prefab's part that is the node `name` (its template instance's scene record: a spawned copy has none)
const world::Part* textPart(world::World& w, const world::Entity& e, const std::string& name) {
    if (name.empty() || !w.Render()) return nullptr;
    const hp::Level& S = w.Scene();
    const uint32_t h = ape::HashName(name);
    for (const world::Part& p : e.parts)
        for (int src : {p.instance, p.templ}) {
            if (src < 0 || size_t(src) >= w.Render()->instances.size()) continue;
            const int k = w.Render()->instances[size_t(src)].sceneIndex;
            if (k >= 0 && S.instances[size_t(k)].nameHash == h) return &p;
        }
    return nullptr;
}

void removeWidget(gui::Widget*& label) {
    if (!label) return;
    if (gui::Widget* parent = label->parent)
        std::erase_if(parent->children, [&](const std::unique_ptr<gui::Widget>& c) { return c.get() == label; });
    label = nullptr;
}

}  // namespace

void Markers::dropLabel(Marker& m) { removeWidget(m.label); }

void Markers::DropLabels() {
    for (auto& [id, m] : m_markers) dropLabel(m);
}

void Markers::SetLabel(int id, const std::string& guiTemplate, const std::string& text) {
    const auto it = m_markers.find(id);
    if (it == m_markers.end()) return;
    Marker& m = it->second;
    if (!m.label) {
        const gui::Widget* tmpl = gui::Gui_Find(guiTemplate);
        if (!tmpl || !tmpl->parent) return;
        m.label = gui::Gui_CloneChild(*tmpl, tmpl->parent, "MarkerName_Inst");
        if (!m.label) return;
        m.label->SetVisible(false);
        // (vf 0x38: the colour of the definition's character type)
        for (int k = 0; k < 4; ++k) m.label->color[k] = m.def->colour[k];
    }
    m.label->SetString(text);
}

void Markers::PlaceLabels(const world::Mat4& cam, float fovY, float aspect, bool shown) {
    if (!m_level) return;
    world::World& w = m_level->World();
    float sx = 1, sy = 1;
    gui::HudGuiScale(aspect, &sx, &sy);
    for (auto& [id, m] : m_markers) {
        if (!m.label) continue;
        const world::Entity* e = w.Get(m.entity);
        bool on = shown && e && e->visible;
        if (on) {
            // the text part's world place (FUN_000d1454 / FUN_000ce688), projected (FUN_005227d0): the label's middle there
            world::Mat4 at = e->world;
            if (const world::Part* part = textPart(w, *e, m.def->text)) at = e->world * part->local;
            const float d[3]{at.at(0, 3) - cam.at(0, 3), at.at(1, 3) - cam.at(1, 3), at.at(2, 3) - cam.at(2, 3)};
            const float vx = d[0] * cam.at(0, 0) + d[1] * cam.at(1, 0) + d[2] * cam.at(2, 0);
            const float vy = d[0] * cam.at(0, 1) + d[1] * cam.at(1, 1) + d[2] * cam.at(2, 1);
            const float depth = -(d[0] * cam.at(0, 2) + d[1] * cam.at(1, 2) + d[2] * cam.at(2, 2));
            on = depth > 0;
            if (on) {
                const float t = std::tan(fovY * kDeg * 0.5f);
                // (the label is the middle-anchored child of a full-screen frame: its offset from the screen's middle in
                // the GUI's 1280x720 units, the canvas widened by the screen's aspect)
                m.label->position[0] = vx / (depth * t * aspect) * 640.0f * sx;
                m.label->position[1] = -vy / (depth * t) * 360.0f * sy;
            }
        }
        m.label->SetVisible(on);
    }
}

void Markers::Load(LevelSession& level, const world::Vec3& offset) {
    Clear();
    m_level = &level;
    m_offset = offset;
    static const uint32_t kMarker = ape::HashName("Marker"), kProjector = ape::HashName("Projector");
    for (const ape::XmblDocument* doc : level.EntityDocs()) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode m = defs.FirstChild(kMarker); m; m = m.NextSibling(kMarker))
                if (const char* name = m.GetString("Name")) m_nodes[ape::HashName(name)] = m;
        for (ape::XmbNode cs = ents ? ents.FirstChild("components") : ape::XmbNode(); cs; cs = cs.NextSibling("components"))
            for (ape::XmbNode c = cs.FirstChild(kProjector); c; c = c.NextSibling(kProjector))
                if (const char* name = c.GetString("Name")) m_projectors[ape::HashName(name)] = c;
    }
}

void Markers::Clear() {
    DropLabels();
    if (m_level) {
        world::World& w = m_level->World();
        for (auto& [id, m] : m_markers)
            if (w.Get(m.entity)) w.Remove(m.entity);
    }
    m_markers.clear();
    m_nodes.clear();
    m_projectors.clear();
    m_defs.clear();
    m_level = nullptr;
}

bool Markers::Has(const std::string& name) const { return m_nodes.count(ape::HashName(name)) != 0; }

// FUN_0020a298: each attribute read with the FROM definition's value as its default
const Markers::Def* Markers::def(const std::string& name) {
    const uint32_t h = ape::HashName(name);
    if (const auto it = m_defs.find(h); it != m_defs.end()) return &it->second;
    std::vector<ape::XmbNode> chain;   // (the definition first, then its FROM parents)
    for (uint32_t k = h; chain.size() < 8;) {
        const auto it = m_nodes.find(k);
        if (it == m_nodes.end()) break;
        chain.push_back(it->second);
        const char* from = it->second.GetString("FROM");
        if (!from) break;
        k = ape::HashName(from);
    }
    if (chain.empty()) return nullptr;
    Def d;
    auto s = [&](uint32_t key, std::string& out) {
        for (const ape::XmbNode& n : chain)
            if (const char* v = str(n, key)) return void(out = v);
    };
    auto f = [&](const char* key, float& out) {
        for (const ape::XmbNode& n : chain)
            if (n.GetFloat(ape::HashName(key), &out, out) == 0) return;
    };
    s(ape::HashName("objInstName"), d.inst);
    s(kFooter, d.footer);
    s(kText, d.text);
    s(kType, d.type);
    f("ScaleDistMin", d.distMin), f("ScaleDistMax", d.distMax), f("ScaleMin", d.scaleMin), f("ScaleMax", d.scaleMax);
    for (const ape::XmbNode& n : chain)
        if (n.GetFloat(kSpin, &d.spin, d.spin) == 0) break;
    for (const ape::XmbNode& n : chain)
        if (n.GetBool(ape::HashName("NoScale"), &d.noScale, false) == 0) break;
    // the definition's projector component (the first <component> naming a <Projector>)
    for (const ape::XmbNode& n : chain) {
        for (ape::XmbNode cs = n.FirstChild("components"); cs && !d.projector; cs = cs.NextSibling("components"))
            for (ape::XmbNode c = cs.FirstChild("component"); c && !d.projector; c = c.NextSibling("component")) {
                const char* cn = c.GetString("Name");
                const auto it = cn ? m_projectors.find(ape::HashName(cn)) : m_projectors.end();
                if (it == m_projectors.end()) continue;
                const ape::XmbNode p = it->second;
                d.projector = true;
                if (const char* t = p.GetString("TextureName")) d.projectorTexture = t;
                const float off[3]{0, 8, 0}, ang[3]{90, 0, 0};
                p.GetVec3(ape::HashName("OffsetPos"), d.projOffset, off);
                p.GetVec3(ape::HashName("OffsetAngles"), d.projAngles, ang);
                p.GetFloat(ape::HashName("scale"), &d.projScale, 1);
                p.GetFloat(ape::HashName("CullDist"), &d.cullDist, 0);
                p.GetFloat(ape::HashName("CullRange"), &d.cullRange, 0);
                p.GetColour(ape::HashName("NormColor"), d.colour, d.colour);
                if (const ape::XmbNode pp = p.FirstChild("PerspectiveParams")) {
                    pp.GetFloat(ape::HashName("fov"), &d.fov, d.fov);
                    pp.GetFloat(ape::HashName("nearz"), &d.nearZ, d.nearZ);
                    pp.GetFloat(ape::HashName("farz"), &d.farZ, d.farZ);
                }
            }
        if (d.projector) break;
    }
    // (FUN_0020a688: the character type's colour, FUN_004883e0, for the marker's parts)
    if (!d.type.empty() && m_level) m_level->CharacterColour(d.type, d.colour);
    return &(m_defs[h] = std::move(d));
}

int Markers::Spawn(const std::string& name, const world::Vec3& pos) {
    if (!m_level) return -1;
    const Def* d = def(name);
    if (!d || d->inst.empty()) return -1;
    world::World& w = m_level->World();
    const world::Vec3 at{pos[0] + m_offset[0], pos[1] + m_offset[1], pos[2] + m_offset[2]};
    world::Entity* e = w.SpawnGeom(d->inst, world::Translate(at));
    if (!e) return -1;
    Marker m;
    m.def = d, m.entity = e->id, m.pos = pos;
    const int id = m_next++;
    m_markers[id] = m;
    return id;
}

void Markers::Move(int id, const world::Vec3& pos) {
    if (const auto it = m_markers.find(id); it != m_markers.end()) it->second.pos = pos;
}

void Markers::SetHidden(int id, bool hidden) {
    const auto it = m_markers.find(id);
    if (it == m_markers.end() || !m_level) return;
    if (world::Entity* e = m_level->World().Get(it->second.entity); e && e->visible == hidden)
        m_level->World().SetVisible(*e, !hidden, true);
}

void Markers::Remove(int id) {
    const auto it = m_markers.find(id);
    if (it == m_markers.end()) return;
    if (m_level && m_level->World().Get(it->second.entity)) m_level->World().Remove(it->second.entity);
    dropLabel(it->second);
    m_markers.erase(it);
}

void Markers::Update(float dt, const world::Vec3& camera) {
    if (!m_level) return;
    world::World& w = m_level->World();
    for (auto& [id, m] : m_markers) {
        world::Entity* e = w.Get(m.entity);
        if (!e) continue;
        const Def& d = *m.def;
        // FUN_0020b060: the prefab at the place + Entity.Marker.Offset, unrotated, scaled by the camera's distance
        const world::Vec3 at{m.pos[0] + m_offset[0], m.pos[1] + m_offset[1], m.pos[2] + m_offset[2]};
        float scale = 1;
        if (!d.noScale) {
            const float dist = std::hypot(at[0] - camera[0], at[1] - camera[1], at[2] - camera[2]);
            scale = d.scaleMin;
            if (dist > d.distMin && d.distMax != d.distMin)
                scale = d.scaleMin + (d.scaleMax - d.scaleMin) * (dist - d.distMin) / (d.distMax - d.distMin);
            if (d.scaleMax - scale < 0) scale = d.scaleMax;
        }
        // (unrotated: the prefab's card is a GINS facing mode 2 instance, flags 0x80, turned about the vertical to the
        // camera by the draw, agl InstanceDrawWorld / FUN_00572b30)
        world::Mat4 t = world::Translate(at);
        for (int k = 0; k < 3; ++k) t.at(k, k) = scale;
        w.SetTransform(*e, t);
        // FUN_0020ad00: the projector's turn
        m.spin += dt * d.spin;
    }
}

// FUN_0020ad00 places the projector component (type 0x14) at the entity's place + OffsetPos, turned by OffsetAngles
// with the accumulated turn added to the y angle; the component (the searchlights' ProjTxr_Deferred) projects its texture
// x the character's colour down onto the scene
void Markers::Draw() {
    if (!m_level) return;
    world::World& w = m_level->World();
    agl::Level* L = w.Render();
    if (!L) return;
    for (const auto& [id, m] : m_markers) {
        const Def& d = *m.def;
        const world::Entity* e = w.Get(m.entity);
        // (FUN_0020a688: +0x1bc bit 7 = the definition has no character type; FUN_0020b060 / FUN_0020b9d0 enable the
        // projector only then -- a goal marker of a character's colour shows none)
        if (!d.projector || d.projectorTexture.empty() || !d.type.empty() || !e || !e->visible) continue;
        const float ax = d.projAngles[0] * kDeg, ay = (d.projAngles[1] + m.spin) * kDeg, az = d.projAngles[2] * kDeg;
        // Ry(y + turn) Rx(x) Rz(z): pitched down by OffsetAngles' x, then turned about the vertical
        auto rot = [&](std::array<float, 3> v) {
            const std::array<float, 3> t{v[0] * std::cos(az) - v[1] * std::sin(az), v[0] * std::sin(az) + v[1] * std::cos(az), v[2]};
            const std::array<float, 3> u{t[0], t[1] * std::cos(ax) - t[2] * std::sin(ax), t[1] * std::sin(ax) + t[2] * std::cos(ax)};
            return std::array<float, 3>{u[0] * std::cos(ay) + u[2] * std::sin(ay), u[1], -u[0] * std::sin(ay) + u[2] * std::cos(ay)};
        };
        const auto xs = rot({1, 0, 0}), ys = rot({0, 1, 0}), zs = rot({0, 0, 1});
        const std::array<float, 3> apex{m.pos[0] + d.projOffset[0], m.pos[1] + d.projOffset[1], m.pos[2] + d.projOffset[2]};
        // (OpenGL: the light looks down -z, so its +z axis is the view's -z)
        agl::Mat4 view, proj;
        const std::array<float, 3> zb{-zs[0], -zs[1], -zs[2]};
        auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        for (int k = 0; k < 3; ++k) view.at(0, k) = xs[size_t(k)], view.at(1, k) = ys[size_t(k)], view.at(2, k) = zb[size_t(k)];
        view.at(0, 3) = -dot(xs, apex), view.at(1, 3) = -dot(ys, apex), view.at(2, 3) = -dot(zb, apex);
        proj.m.fill(0);
        const float n = std::max(0.05f, d.nearZ), f = std::max(n + 0.01f, d.farZ);
        const float tanA = std::tan(d.fov * 0.5f * kDeg) * (d.projScale > 0 ? d.projScale : 1);
        proj.at(0, 0) = proj.at(1, 1) = 1.0f / tanA;
        proj.at(2, 2) = -(f + n) / (f - n), proj.at(2, 3) = -2.0f * f * n / (f - n), proj.at(3, 2) = -1.0f;
        const float colour[4]{d.colour[0] / 255.0f, d.colour[1] / 255.0f, d.colour[2] / 255.0f, d.colour[3] / 255.0f};
        agl::ProjectorFade fade;
        for (int k = 0; k < 3; ++k) fade.centre[k] = apex[size_t(k)] + zs[size_t(k)] * (n + f) * 0.5f;
        fade.cullDist = d.cullDist, fade.cullRange = d.cullRange;
        agl::ProjectLight(*L, d.projectorTexture, proj * view, colour, fade);
    }
}

}  // namespace cane::sly4
