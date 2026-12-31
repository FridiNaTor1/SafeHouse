// The binocucom and its photos: see photo.h.
#include "photo.h"
#include "game.h"
#include "tuning.h"

#include "agl/agl_internal.h"
#include "gui/gui_render.h"
#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "world/goals.h"
#include "world/world.h"
#include "world/hud3d.h"
#include "xmbl.h"
#include "audio/soundmgr.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <limits>
#include <map>

namespace cane::sly4 {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kGuiHeight = 720.0f;
// the view's camera is the original's (FUN_0010d258; defaults from FUN_00117748, Tuning.xmb's values over
// them): the FOV starts at Camera.Binocucom.FOV.Max and is zoomed by the left stick, the right stick turns it
struct BicomTuning {
    float fovMin = 5, fovMax = 52, fovScale = 0.05f, rotDamp = 0.1f, deadZone = 0.3f, threshold = 1.3f;
    float minPitch = -55, maxPitch = 55;
    float vel1[2]{47, 57}, vel2[2]{85, 85}, damping[2]{0.15f, 0.15f};   // (pitch, yaw: degrees a second)
    void load(const Tuning& t) {
        auto f = [&](const char* k, float& v) { v = t.Float(k, v); };
        auto v2 = [&](const char* k, float* v) {
            if (t.Has(k)) v[0] = t.Vec3(k)[0], v[1] = t.Vec3(k)[1];
        };
        f("Camera.Binocucom.FOV.Min", fovMin), f("Camera.Binocucom.FOV.Max", fovMax), f("Camera.Binocucom.FOV.Scale", fovScale);
        f("Camera.Binocucom.FOV.RotDamp", rotDamp), f("Camera.Binocucom.ZoomInputDeadZone", deadZone);
        f("Camera.Binocucom.AngVelThresholdTime", threshold), f("Camera.Binocucom.MinPitchAngle", minPitch);
        f("Camera.Binocucom.MaxPitchAngle", maxPitch);
        v2("Camera.Binocucom.AngularVelocity1", vel1), v2("Camera.Binocucom.AngularVelocity2", vel2);
        v2("Camera.Binocucom.AngularDamping", damping);
    }
};
// FUN_004a8458: towards the target by 1 - (1 - damping)^(frames at 60 a second)
float damped(float cur, float target, float damping, float dt) {
    return cur + (target - cur) * (1.0f - std::pow(1.0f - damping, std::max(dt, 0.0f) * 60.0f));
}
// FUN_002a2998 pushes the binocucom camera with zero blend time (FUN_000fc040).
// The follow camera stays fixed during the equip clip, then cuts to the binocucom.
// Photo goal fields from FUN_0032b358. DisplayTime is the polaroid hold in state 8.
constexpr uint32_t kDistMaxClose = 0xa1d8e6bau, kDistCull = 0x3fd88018u, kDisplayTime = 0x001d691du,
                   kFacing = 0xb095de33u, kPictureName = 0xe68df62du;

enum class Focus { NoTarget, BadFraming, ZoomIn, ZoomOut, Locked };
struct Target {
    std::string name, label;
    world::Vec3 pos{};
    std::array<float, 2> screen{};
    float score = -std::numeric_limits<float>::infinity();
    float displayTime = 2.0f;
    Focus focus = Focus::NoTarget;
};

}  // namespace

struct Binocucom::Impl {
    GameApp& app;
    bool active = false;
    float yaw = 0, pitch = 0, fovDeg = 52;
    float yawVel = 0, pitchVel = 0, fullTime = 0;   // (radians a second; the time the stick has been at full deflection)
    BicomTuning tune;
    float openCam[16]{}, openFov = 55, equipTime = 0, equipDuration = 0;
    float eye[3]{};
    std::string focused;
    float photoTime = -1, errorTime = -1;
    std::function<void(const char*, int)> script;   // (the level's director scripts, for the frame once it is drawn)
    // the character's shot through it (Bentley's darts): see SetShooter
    std::function<bool(const float eye[3], const float fwd[3], float fovDeg, bool fire)> shooter;
    // the 3D frame (the Binocucom component's h_1914c72b geometry, STATIC_SlyBicom: goggles, radar, mask) on the view
    std::string prefix = "Sly", geometry = Binocucom::kDefaultFrame;
    int frame = -1;
    bool frameIdle = false;
    world::World* world = nullptr;
    // ---- the conversations (the component's states 1..5, FUN_002a9190)
    struct Speaker {   // the speaker table (h_fa405f99, FUN_0036196c: Name, Entity, Camera, BGColor0 / 1, IdleAnim)
        uint32_t name = 0;
        std::string entity, camera, idle;
        uint8_t bg[2][4]{};
    };
    std::vector<Speaker> speakers;
    struct Slot {   // a screen's speaker (comp +0x44 + i x 0x18: the definition, its actor)
        const Speaker* speaker = nullptr;
        uint32_t name = 0;
        int actor = -1;
    };
    Slot slots[2];
    int talkState = 0;            // comp +0xf4 bits 20..27
    int talkType = 1;             // bits 28..31
    bool pendingClose = false;    // bit 15 (closed while still opening)
    bool talkStatic = false;      // bit 12 (h_822aa3ab: the static script)
    bool talkFrameVisible = false;   // (the frame entity's visibility, FUN_002a6044: SetVisible This by the scripts)
    int owner = -1;               // the component's entity (hidden through the conversation)
    uint32_t ambient = 0;         // the ambient sound of the open frame (+0x8f8)
    uint32_t speaking = 0;        // the line's speaker (+0x188)
    std::string lineClip[2];      // +0x19c / +0x1a0
    bool lineStart = false;       // +0x198 bit 30
    // the component's fields (FUN_0029fe68; Tuning defaults): show / hide scripts by type, the screens' scripts, sounds
    std::string showScript[3], hideScript[3], showLeft, showRight, showStatic, showSfx, hideSfx, ambientSfx;
    bool componentSet = false;
    void componentDefaults() {
        const Tuning& t = app.GameTuning();
        showScript[0] = t.String("EntityComp.Binocucom.DefaultInGameShowScript", "SlyBicom_Show");
        showScript[1] = t.String("EntityComp.Binocucom.DefaultCinematicShowScript", "SlyBicom_Show");
        showScript[2] = t.String("EntityComp.Binocucom.DefaultTutorialShowScript", "SlyBicom_Show_Tutorial");
        hideScript[0] = t.String("EntityComp.Binocucom.DefaultInGameHideScript", "SlyBicom_Hide");
        hideScript[1] = t.String("EntityComp.Binocucom.DefaultCinematicHideScript", "SlyBicom_Hide");
        hideScript[2] = t.String("EntityComp.Binocucom.DefaultTutorialHideScript", "SlyBicom_Hide_Tutorial");
        showLeft = t.String("EntityComp.Binocucom.DefaultShowLCharScript", "SlyBicom_Show_Left");
        showRight = t.String("EntityComp.Binocucom.DefaultShowRCharScript", "SlyBicom_Show_Right");
        showStatic = t.String("EntityComp.Binocucom.DefaultShowStaticScript", "SlyBicom_Show_Static");
        showSfx = t.String("EntityComp.Binocucom.DefaultShowSFX", "UI_BINOC_ON");
        hideSfx = t.String("EntityComp.Binocucom.DefaultHideSFX", "UI_BINOC_OFF");
        ambientSfx = t.String("EntityComp.Binocucom.DefaultAmbientSFX", "UI_BINOC_AMBIENT");
    }
    // the frame entity, made when first needed (the original's component keeps it from its creation)
    world::Entity* frameEntity(world::World& w) {
        world = &w;
        if (world::Entity* f = frame >= 0 ? w.Get(frame) : nullptr) return f;
        const world::AnimClip* c = w.Anims().Find(prefix + "Bicom_Intro");
        const std::string skel = c && c->skeleton ? c->skeleton->name : std::string();
        // (authored in the HUD camera's space: UI.3D.CameraPos (0, 0, 7.7) looking at the origin, fov UI.3D.FOV 65; the
        // frame spans x +-5.3, y +-3.75 at z 0)
        world::Entity* f = w.SpawnGeom(geometry, world::Mat4{}, std::string(), skel);
        if (!f) return nullptr;
        f->hudPass = f->hudSpace = true;
        // (the rig comes from the clip, whose reference pose is not the prefab's layout: each bone's bind is the part of
        // its name, as the prefab places it)
        if (f->skeleton)
            for (const world::Part& pt : f->parts)
                if (pt.instance >= 0 && pt.bone >= 0 && size_t(pt.bone) < f->invBind.size() &&
                    ape::HashName(w.Render()->instances[size_t(pt.instance)].name) == ape::HashName(f->skeleton->bones[size_t(pt.bone)]))
                    f->invBind[size_t(pt.bone)] = pt.local.inverse();
        frame = f->id;
        frameIdle = false;
        app.Trace("binocucom: frame %s (%s, %zu parts, %zu bones)", geometry.c_str(), skel.empty() ? "no rig" : skel.c_str(),
                  f->parts.size(), f->model.size());
        return f;
    }
    // ---- the frame on a picture wider than 16:9. The original knows 16:9 and 4:3 only: its frame's bezels,
    // glare and scan lines run a little past the 16:9 picture's sides and end there in straight vertical edges; the lens
    // glow (a ring with its alpha at the rim) and the top cable end in a point past the sides. On a wider picture each
    // straight edge continues out to the picture's side (as Sly 2's / Sly 3's binocucom frames: hud.cpp
    // ExtendEdgeTriangle): a quad from the edge's two vertices to the same vertices moved out along the HUD camera's x
    // axis, with their own texture coordinates, colours and normals, so the edge's texels run on (the bezel art's
    // outermost column: its panel, bevel and lip bands). A mesh that ends in a point there instead continues from the 16:9
    // picture's side: it is cut there (the part past it left out) and the cut continues the same way, so the lens keeps
    // its glow and the cable runs on. So does a mesh whose straight edge is shorter than the mesh past the side (the
    // Bentley / Murray / Carmelita frames' left bezels; their right ones end in a point), so both sides continue the
    // band the 16:9 picture's side shows. A flat mesh that reaches past one side only is a decal stuck on the frame
    // (Bentley's picture card and its tape): it stays as it is. Only what lies outside the 16:9 picture (in the open frame's pose) changes; at 16:9
    // and narrower nothing is touched. The new triangles go into the parts' models (agl::AddModelPrim / SetPrimVertices,
    // from their vertices as loaded: LoadOptions::keepVerticesUnder), made again when the picture gets wider.
    // the continuation is the frame models' own (shared by every binocucom with the same frame: two players
    // who both are Sly), so its state is kept per level and frame geometry, not per binocucom
    struct Extension {
        const agl::Level* level = nullptr;
        std::map<std::string, std::pair<float, std::string>> done;   // geometry -> the aspect and open clip built for
        std::map<std::pair<int, size_t>, int> prims;   // (model, its kept sub-mesh) -> the continuation's prim
    };
    std::shared_ptr<Extension> ext = std::make_shared<Extension>();   // (ShareFrames: the other players' share player 1's)
    // the frame's parts placed as the open frame's clip (its first frame: <p>Bicom_Idle / _IdleIGC) poses them, as
    // World::applyEntity places a bone's part (its animated model transform x the bone's bind inverse x the part)
    std::vector<world::Mat4> openPlacement(world::World& w, const world::Entity& f, const std::string& clipName) const {
        std::vector<world::Mat4> out(f.parts.size(), f.world);
        const world::AnimClip* clip = w.Anims().Find(clipName);
        std::vector<world::Mat4> model;
        if (f.skeleton && clip) {
            const hp::hk::Skeleton& sk = *f.skeleton;
            std::vector<world::Qs> pose = sk.reference, tracks;
            clip->Sample(0.0f, tracks);
            const std::vector<int>& map = clip->BoneMap(sk);
            for (size_t k = 0; k < tracks.size() && k < map.size(); ++k)
                if (map[k] >= 0 && size_t(map[k]) < pose.size()) pose[size_t(map[k])] = tracks[k];
            model.resize(pose.size());
            for (size_t i = 0; i < pose.size(); ++i) {
                const int p = i < sk.parents.size() ? sk.parents[i] : -1;
                model[i] = p >= 0 && size_t(p) < i ? model[size_t(p)] * world::FromQs(pose[i]) : world::FromQs(pose[i]);
            }
        }
        for (size_t i = 0; i < f.parts.size(); ++i) {
            const world::Part& pt = f.parts[i];
            world::Mat4 m = f.world;
            if (pt.bone >= 0 && size_t(pt.bone) < model.size() && size_t(pt.bone) < f.invBind.size()) m = m * model[size_t(pt.bone)] * f.invBind[size_t(pt.bone)];
            out[i] = m * pt.local;
        }
        return out;
    }
    struct ViewVertex {
        hp::MeshVertex v;
        world::Vec3 q;   // (in the HUD camera's view space)
    };
    static ViewVertex lerpVertex(const ViewVertex& a, const ViewVertex& b, float u) {
        ViewVertex r = u < 0.5f ? a : b;   // (the bone indices of the nearer end; the frame's parts are rigid)
        auto mix = [u](float x, float y) { return x + (y - x) * u; };
        for (int k = 0; k < 3; ++k)
            r.v.pos[k] = mix(a.v.pos[k], b.v.pos[k]), r.v.nrm[k] = mix(a.v.nrm[k], b.v.nrm[k]), r.v.tan[k] = mix(a.v.tan[k], b.v.tan[k]),
            r.v.bin[k] = mix(a.v.bin[k], b.v.bin[k]), r.q[size_t(k)] = mix(a.q[size_t(k)], b.q[size_t(k)]);
        for (int k = 0; k < 2; ++k) r.v.uv0[k] = mix(a.v.uv0[k], b.v.uv0[k]), r.v.uv1[k] = mix(a.v.uv1[k], b.v.uv1[k]);
        for (int k = 0; k < 4; ++k) r.v.col[k] = uint8_t(std::lround(mix(a.v.col[k], b.v.col[k]))), r.v.bwgt[k] = mix(a.v.bwgt[k], b.v.bwgt[k]);
        return r;
    }
    // (x right, y up in view space: > 0 when a b c turn counter-clockwise on the screen)
    static float turn(const world::Vec3& a, const world::Vec3& b, const world::Vec3& c) {
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    }
    void extendFrame(world::World& w, const std::string& openClip, float viewAspect = -1) {
        world::Entity* f = frame >= 0 ? w.Get(frame) : nullptr;
        agl::Level* L = w.Render();
        if (!f || !L) return;
        Extension& ext = *this->ext;
        if (ext.level != L) ext.level = L, ext.done.clear(), ext.prims.clear();
        constexpr float kWide = 16.0f / 9.0f;
        // (the picture's, or a split view's)
        const float aspect = viewAspect > 0 ? viewAspect : world::Hud3D_Aspect();
        const std::string clipName = prefix + "Bicom_" + openClip;
        float& extAspect = ext.done[geometry].first;
        std::string& extClip = ext.done[geometry].second;
        auto& extPrims = ext.prims;
        if (aspect <= kWide + 1e-4f || (aspect <= extAspect + 1e-4f && clipName == extClip)) return;
        const agl::View cam = world::Hud3D_Camera(aspect);
        const std::vector<world::Mat4> placed = openPlacement(w, *f, clipName);
        const float t = std::tan(cam.fovY * kPi / 360.0f);
        // (a view-space point's distance past the 16:9 picture's side s, in units of x: <= 0 inside)
        auto past = [&](const world::Vec3& q, int s) { return float(s) * q[0] + q[2] * t * kWide; };
        // (a view-space point's height on the picture: -1 bottom, 1 top)
        auto screenY = [&](const world::Vec3& q) { return q[1] / (-q[2] * t); };
        constexpr float kSpanTol = 1e-3f;   // (of the picture's half height: float rounding, the bezels differ by 0.02+)
        // how many of the 16:9 picture's sides the mesh reaches past
        auto pastSides = [&](const std::vector<ViewVertex>& q) {
            bool any[2] = {false, false};
            for (const ViewVertex& e : q)
                for (int s = -1; s <= 1; s += 2) any[s > 0] = any[s > 0] || (e.q[2] < 0 && past(e.q, s) > 0);
            return int(any[0]) + int(any[1]);
        };
        // all its vertices in one plane (to float rounding of its size: the cards are flat to 1e-4, the bezels and cables
        // bulge by 0.16 of their size and more)
        auto flat = [](const std::vector<ViewVertex>& q) {
            if (q.size() < 3) return true;
            auto sub = [](const world::Vec3& a, const world::Vec3& b) { return world::Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
            float size = 0;
            for (const ViewVertex& e : q)
                for (size_t k = 0; k < 3; ++k) size = std::max(size, std::fabs(e.q[k] - q[0].q[k]));
            // the plane through q[0], its farthest vertex and the vertex farthest from that line
            size_t a = 0, b = 0;
            float best = 0;
            for (size_t i = 1; i < q.size(); ++i) {
                const world::Vec3 d = sub(q[i].q, q[0].q);
                if (const float l = d[0] * d[0] + d[1] * d[1] + d[2] * d[2]; l > best) best = l, a = i;
            }
            world::Vec3 n{0, 0, 0};
            best = 0;
            const world::Vec3 e1 = sub(q[a].q, q[0].q);
            for (size_t i = 1; i < q.size(); ++i) {
                const world::Vec3 e2 = sub(q[i].q, q[0].q);
                const world::Vec3 c{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                if (const float l = c[0] * c[0] + c[1] * c[1] + c[2] * c[2]; l > best) best = l, b = i, n = c;
            }
            if (best <= 0 || b == 0) return true;   // (all on a line)
            const float len = std::sqrt(best);
            for (const ViewVertex& e : q) {
                const world::Vec3 d = sub(e.q, q[0].q);
                if (std::fabs(d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) / len > 1e-3f * size) return false;
            }
            return true;
        };
        struct Built {
            std::vector<hp::MeshVertex> v;
            std::vector<uint32_t> idx;
            bool replace = false;   // (cut: the sub-mesh's own prim gets the cut mesh and its continuation)
        };
        std::map<std::pair<int, size_t>, Built> built;
        int quads = 0, cuts = 0;
        for (size_t pi = 0; pi < f->parts.size(); ++pi) {
            const world::Part& pt = f->parts[pi];
            if (pt.instance < 0 || size_t(pt.instance) >= L->instances.size()) continue;
            const int mi = L->instances[size_t(pt.instance)].model;
            if (mi < 0 || size_t(mi) >= L->models.size()) continue;
            const agl::Model& M = L->models[size_t(mi)];
            const world::Mat4 toView = cam.view * placed[pi], fromView = toView.inverse();
            for (size_t ci = 0; ci < M.cpu.size(); ++ci) {
                const agl::Model::CpuPrim& c = M.cpu[ci];
                if (built.count({mi, ci})) continue;   // (one placement per model: the frame's parts each have their own)
                std::vector<ViewVertex> q(c.v.size());
                float lo = std::numeric_limits<float>::max(), hi = -lo;
                for (size_t i = 0; i < c.v.size(); ++i) {
                    q[i] = {c.v[i], toView.point({c.v[i].pos[0], c.v[i].pos[1], c.v[i].pos[2]})};
                    lo = std::min(lo, q[i].q[0]), hi = std::max(hi, q[i].q[0]);
                }
                const float tol = 1e-5f * std::max(hi - lo, 1.0f);   // (float rounding of the transform)
                Built& out = built[{mi, ci}];
                // the quad from a b (an edge on the side s) out to the picture's side, turned as `facing`
                auto quad = [&](const ViewVertex& a, const ViewVertex& b, int s, float facing) {
                    if (std::fabs(a.q[1] - b.q[1]) <= tol) return;
                    ViewVertex m[2] = {a, b};
                    for (ViewVertex& e : m) {
                        e.q = {float(s) * -e.q[2] * t * aspect, e.q[1], e.q[2]};
                        const world::Vec3 p = fromView.point(e.q);
                        for (int k = 0; k < 3; ++k) e.v.pos[k] = p[size_t(k)];
                    }
                    const uint32_t base = uint32_t(out.v.size());
                    out.v.insert(out.v.end(), {a.v, b.v, m[0].v, m[1].v});
                    const bool flip = (turn(a.q, b.q, m[0].q) > 0) != (facing > 0);
                    static const uint32_t kTris[2][3] = {{0, 1, 2}, {2, 1, 3}};
                    for (const uint32_t* tri : kTris) {
                        out.idx.push_back(base + tri[0]);
                        out.idx.push_back(base + tri[flip ? 2 : 1]);
                        out.idx.push_back(base + tri[flip ? 1 : 2]);
                    }
                    ++quads;
                };
                // a flat mesh past one side only is a decal on the frame (Bentley's picture card and its tape): it keeps its
                // 16:9 size and place; the flat layers over the whole picture (glare, glow, scan lines) reach past both
                if (pastSides(q) == 1 && flat(q)) continue;
                bool cut[2] = {false, false};
                for (int s = -1; s <= 1; s += 2) {
                    const float edge = s > 0 ? hi : lo;
                    std::vector<char> on(q.size(), 0);
                    bool beyond = true;
                    for (size_t i = 0; i < q.size(); ++i)
                        if (std::fabs(q[i].q[0] - edge) <= tol) on[i] = 1, beyond = beyond && q[i].q[2] < 0 && past(q[i].q, s) > 0;
                    if (!beyond) continue;   // (the mesh ends inside the 16:9 picture: nothing)
                    // its straight edge continues only when it spans all of the mesh past the side (as Sly's bezels); a
                    // bezel whose outer edge is shorter than its band there (Bentley's, Murray's, Carmelita's left side)
                    // is cut at the 16:9 side, as their right side, which ends in a point
                    float edgeLo = std::numeric_limits<float>::max(), edgeHi = -edgeLo, pastLo = edgeLo, pastHi = edgeHi;
                    for (size_t i = 0; i < q.size(); ++i) {
                        if (q[i].q[2] >= 0 || past(q[i].q, s) <= 0) continue;
                        const float y = screenY(q[i].q);
                        pastLo = std::min(pastLo, y), pastHi = std::max(pastHi, y);
                        if (on[i]) edgeLo = std::min(edgeLo, y), edgeHi = std::max(edgeHi, y);
                    }
                    if (edgeLo > pastLo + kSpanTol || edgeHi < pastHi - kSpanTol) {
                        cut[s > 0] = true;
                        continue;
                    }
                    // its own straight edge: the triangles with two vertices on it
                    const size_t before = out.idx.size();
                    for (size_t k = 0; k + 2 < c.idx.size(); k += 3) {
                        const uint32_t tri[3] = {c.idx[k], c.idx[k + 1], c.idx[k + 2]};
                        if (tri[0] >= q.size() || tri[1] >= q.size() || tri[2] >= q.size()) continue;
                        int ai[3], n = 0;
                        for (int j = 0; j < 3; ++j)
                            if (on[tri[j]]) ai[n++] = j;
                        if (n < 2) continue;
                        int i0 = ai[0], i1 = ai[1];
                        if (n == 3) {   // (all three on the edge: the pair that spans the most across)
                            float best = -1;
                            for (int u = 0; u < 3; ++u)
                                for (int v = u + 1; v < 3; ++v)
                                    if (const float d = std::fabs(q[tri[u]].q[1] - q[tri[v]].q[1]); d > best) best = d, i0 = u, i1 = v;
                        }
                        quad(q[tri[i0]], q[tri[i1]], s, turn(q[tri[0]].q, q[tri[1]].q, q[tri[2]].q));
                    }
                    if (out.idx.size() == before) cut[s > 0] = true;   // (it ends in a point: cut at the 16:9 side)
                }
                if (!cut[0] && !cut[1]) continue;
                // the cut: every triangle clipped to the 16:9 picture's cut sides (Sutherland-Hodgman, the attributes
                // interpolated along the edges), the cut's segments continued; the part past the side is left out
                ++cuts;
                std::vector<hp::MeshVertex> extra = std::move(out.v);
                std::vector<uint32_t> extraIdx = std::move(out.idx);
                out.v.clear(), out.idx.clear();
                for (size_t k = 0; k + 2 < c.idx.size(); k += 3) {
                    if (c.idx[k] >= q.size() || c.idx[k + 1] >= q.size() || c.idx[k + 2] >= q.size()) continue;
                    std::vector<ViewVertex> poly = {q[c.idx[k]], q[c.idx[k + 1]], q[c.idx[k + 2]]}, next;
                    const float facing = turn(poly[0].q, poly[1].q, poly[2].q);
                    std::vector<std::pair<ViewVertex, int>> segments;   // (the cut's ends, with their side)
                    for (int s = -1; s <= 1 && poly.size() >= 3; s += 2) {
                        if (!cut[s > 0]) continue;
                        next.clear();
                        for (size_t i = 0; i < poly.size(); ++i) {
                            const ViewVertex& a = poly[i];
                            const ViewVertex& b = poly[(i + 1) % poly.size()];
                            const float da = past(a.q, s), db = past(b.q, s);
                            if (da <= 0) next.push_back(a);
                            if ((da <= 0) != (db <= 0)) {
                                next.push_back(lerpVertex(a, b, da / (da - db)));
                                segments.emplace_back(next.back(), s);
                            }
                        }
                        poly.swap(next);
                    }
                    if (poly.size() < 3) continue;
                    const uint32_t base = uint32_t(out.v.size());
                    for (const ViewVertex& e : poly) out.v.push_back(e.v);
                    for (size_t i = 2; i < poly.size(); ++i) out.idx.insert(out.idx.end(), {base, base + uint32_t(i - 1), base + uint32_t(i)});
                    // (each side cuts a convex polygon once: its two points on that side are the segment)
                    for (int s = -1; s <= 1; s += 2) {
                        const ViewVertex* ends[2] = {nullptr, nullptr};
                        int n = 0;
                        for (const auto& [e, side] : segments)
                            if (side == s && n < 2) ends[n++] = &e;
                        if (n == 2) quad(*ends[0], *ends[1], s, facing);
                    }
                }
                for (uint32_t& i : extraIdx) i += uint32_t(out.v.size());
                out.v.insert(out.v.end(), extra.begin(), extra.end());
                out.idx.insert(out.idx.end(), extraIdx.begin(), extraIdx.end());
                out.replace = true;
            }
        }
        for (auto& [key, geo] : built) {
            if (geo.idx.empty()) continue;
            const agl::Model::CpuPrim& c = L->models[size_t(key.first)].cpu[key.second];
            if (geo.replace) {
                agl::SetPrimVertices(*L, c.prim, geo.v, geo.idx, true);   // (its place in the blended order kept)
                continue;
            }
            const std::vector<int>& own = L->models[size_t(key.first)].prims;
            auto it = extPrims.find(key);
            // (a level loaded at the old one's address: its models do not hold the old prims)
            if (it != extPrims.end() && std::find(own.begin(), own.end(), it->second) == own.end()) extPrims.erase(it), it = extPrims.end();
            if (it != extPrims.end()) agl::SetPrimVertices(*L, it->second, geo.v, geo.idx);
            else if (const int p = agl::AddModelPrim(*L, key.first, c.prim, geo.v, geo.idx); p >= 0) extPrims[key] = p;
        }
        extAspect = aspect, extClip = clipName;
        app.Trace("binocucom: frame continued to aspect %.3f (%d edge quads, %d meshes cut at the 16:9 side)", aspect, quads, cuts);
    }
    void runScript(const std::string& name) {
        if (!name.empty() && script && frame >= 0) script(name.c_str(), frame);
    }
    void playFrameClip(const std::string& suffix, bool loop) {
        world::Entity* f = world && frame >= 0 ? world->Get(frame) : nullptr;
        // FUN_003514ac(1, 0, 0, frame, clip, loop)
        if (f) world->PlayAnim(*f, prefix + "Bicom_" + suffix, 1.0f, 0.0f, loop ? world::EndState::Loop : world::EndState::Hold, false);
    }
    bool frameClipDone() const {
        const world::Entity* f = world && frame >= 0 ? world->Get(frame) : nullptr;
        return !f || f->player.done;
    }
    // a slot's speaker (FUN_002ab920 -> FUN_0036a5f0): the old actor gone, the speaker's Entity spawned (drawn only in its
    // screen: render flags 0xd000), its IdleAnim played once (then looped by the update)
    void setSlot(int i, uint32_t name) {
        Slot& sl = slots[i];
        if (sl.actor >= 0 && world && world->Get(sl.actor)) world->Remove(sl.actor);
        sl = {};
        if (!name || !world) return;
        for (const Speaker& sp : speakers)
            if (sp.name == name) sl.speaker = &sp;
        sl.name = name;
        if (!sl.speaker || sl.speaker->entity.empty()) return;
        world::Entity* e = world->Spawn(sl.speaker->entity, world::Mat4{});
        if (!e) {
            app.Trace("binocucom: speaker actor %s: no definition", sl.speaker->entity.c_str());
            return;
        }
        e->offscreenView = uint8_t(i + 1);
        sl.actor = e->id;
        if (!sl.speaker->idle.empty()) world->PlayAnim(*e, sl.speaker->idle, 1.0f, 0.25f, world::EndState::Hold, false);
    }
    // FUN_002a2998: leaving a state
    void talkExit(int st) {
        if (st == 0) {   // (opening: the owner hidden, the frame's ambient sound)
            if (world && owner >= 0 && talkType != 2)
                if (world::Entity* o = world->Get(owner)) world->SetVisible(*o, false, true);
            if (!ambientSfx.empty()) ambient = ape::audio::PlayByName(ambientSfx);
            return;
        }
        runScript(hideScript[talkType]);
        talkFrameVisible = false;
    }
    // FUN_002a1658: entering a state
    void talkEnter(int st) {
        if (st == 0) {   // (closed: the owner back, the ambient sound stopped, the slots emptied)
            if (world && owner >= 0)
                if (world::Entity* o = world->Get(owner)) world->SetVisible(*o, true, true);
            if (ambient) ape::audio::Stop(ambient), ambient = 0;
            pendingClose = false;
            for (int i = 0; i < 2; ++i) setSlot(i, 0);
            talkStatic = false;
            if (!active) frameClose();
            return;
        }
        switch (st) {
            case 1:
                playFrameClip("Intro", false);
                if (!showSfx.empty()) ape::audio::PlayByName(showSfx);
                break;
            case 2: playFrameClip("IntroIGC", false); break;
            case 3: playFrameClip(talkType == 0 ? "Idle" : "IdleIGC", true); break;
            case 4: playFrameClip("OutroIGC", false); break;
            case 5:
                playFrameClip("Outro", false);
                if (!hideSfx.empty()) ape::audio::PlayByName(hideSfx);
                break;
        }
        // the show script of the type, the screens' scripts of the slots with a speaker, the static one (states 1..3)
        runScript(showScript[talkType]);
        talkFrameVisible = true;
        if (slots[0].speaker) runScript(showLeft);
        if (slots[1].speaker) runScript(showRight);
        if (st <= 3 && talkStatic) runScript(showStatic);
    }
    void talkGo(int st) {
        if (talkState == st) return;
        app.Trace("binocucom talk: state %d -> %d", talkState, st);
        talkExit(talkState);
        talkEnter(st);
        talkState = st;
    }
    // FUN_002a8ae0: open / close
    void talkShow(bool visible, int type, bool animated) {
        if (!visible) {
            if (!animated) {
                talkGo(0);
            } else if (talkState >= 1 && talkState <= 2) {
                pendingClose = true;
            } else if (talkState == 3) {
                talkGo(type == 0 ? 5 : 4);
            }
            talkType = type;
            return;
        }
        talkType = type;
        talkGo(animated ? 1 : 3);
    }
    // the slots' actors: back to their idle clip (looped) when their clip is over (states 2..4)
    void idleSlots() {
        for (const Slot& sl : slots) {
            world::Entity* e = sl.actor >= 0 && world ? world->Get(sl.actor) : nullptr;
            if (e && sl.speaker && !sl.speaker->idle.empty() && e->player.done)
                world->PlayAnim(*e, sl.speaker->idle, 1.0f, 0.25f, world::EndState::Loop, false);
        }
    }
    // FUN_002aac48's photo target is half the picture size, with a minimum of 720 by 480.
    // FUN_002a1658 binds the centre square of that target to the polaroid's image widget.
    gui::GuiTexture picture;
    explicit Impl(GameApp& a) : app(a) { picture.name = picture.file = "binocucom_photo"; }
    ~Impl() { dropPicture(); }
    void dropPicture() {
        if (picture.id) gui::Renderer().DestroyTexture(picture.id);
        picture.id = 0;
    }
    void takePicture(int w, int h, const std::string& rgb) {
        if (w <= 0 || h <= 0 || rgb.size() < size_t(w) * size_t(h) * 3) return;
        const int targetWidth = std::max(w / 2, 720);
        const int targetHeight = std::max(h / 2, 480);
        const int n = std::min(targetWidth, targetHeight);
        // FUN_00537198 scales the full scene to the target, then the widget samples its centred square.
        // Compose both transforms in the readback so there is only one resampling step.
        const int cropWidth = std::max(1, int(int64_t(w) * n / targetWidth));
        const int cropHeight = std::max(1, int(int64_t(h) * n / targetHeight));
        const int x0 = (w - cropWidth) / 2, y0 = (h - cropHeight) / 2;
        dropPicture();
        picture.width = n, picture.height = n;
        picture.rgba.assign(size_t(n) * size_t(n) * 4, 255);
        // (a box filter over each output pixel's source square: no shimmer at 32:9 or 4K)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int sx0 = x0 + x * cropWidth / n, sx1 = std::max(sx0 + 1, x0 + (x + 1) * cropWidth / n);
                const int sy0 = y0 + y * cropHeight / n, sy1 = std::max(sy0 + 1, y0 + (y + 1) * cropHeight / n);
                uint32_t acc[3]{}, count = 0;
                for (int yy = sy0; yy < sy1; ++yy)
                    for (int xx = sx0; xx < sx1; ++xx) {
                        const uint8_t* p = reinterpret_cast<const uint8_t*>(rgb.data()) + (size_t(yy) * size_t(w) + size_t(xx)) * 3;
                        acc[0] += p[0], acc[1] += p[1], acc[2] += p[2], ++count;
                    }
                uint8_t* o = picture.rgba.data() + (size_t(y) * size_t(n) + size_t(x)) * 4;
                for (int k = 0; k < 3; ++k) o[k] = uint8_t(acc[k] / count);
            }
        if (gui::Widget* img = seatGui("InGame.BinocucomPhoto", "Polaroid.Image")) img->texture = &picture;
        app.Trace("binocucom: picture %dx%d from %dx%d", n, n, w, h);
    }

    float fov() const { return fovDeg; }
    void forward(float out[3]) const {
        out[0] = -std::sin(yaw) * std::cos(pitch);
        out[1] = std::sin(pitch);
        out[2] = -std::cos(yaw) * std::cos(pitch);
    }
    // ---- the local split screen: the seat whose binocucom this is (0 player 1). Player 1's uses the GUI's own
    // InGame.Binocucom01 / InGame.BinocucomPhoto; another seat's a copy of each (<name>_P<seat + 1>, made when first
    // needed: Gui_CloneChild, the scripts' targets are the widget's own children), so every player has its own reticle,
    // target list, error line and polaroid, drawn in its own view only (BeginView)
    int seat = 0;
    gui::Widget* seatGui(const char* root, const char* child = nullptr) const {
        gui::Widget* r = nullptr;
        if (seat <= 0) {
            r = gui::Gui_Find(root);
        } else {
            const std::string own = std::string(root) + "_P" + std::to_string(seat + 1);
            r = gui::Gui_Find(own);
            if (!r)
                if (const gui::Widget* tmpl = gui::Gui_Find(root); tmpl && tmpl->parent) {
                    r = gui::Gui_CloneChild(*tmpl, tmpl->parent, own.substr(own.rfind('.') + 1));
                    if (r) r->SetVisible(false);
                }
        }
        return r && child ? r->Find(child) : r;
    }
    void show(const char* root, const char* child, bool on) const {
        if (gui::Widget* w = seatGui(root, child)) w->SetVisible(on);
    }
    // the reticle's place as Update set it (the 16:9 picture's GUI pixels), and the views' saved state
    std::array<float, 2> reticleAt{};
    std::vector<std::pair<gui::Widget*, bool>> viewHidden;
    int viewFrameHidden = -1;
    std::string text(const char* key) const {
        if (!key || !*key) return {};
        const char* t = app.Strings().Find(ape::HashName(key[0] == '$' ? key + 1 : key));
        return t ? t : key;
    }
    bool evaluate(const ape::XmbNode& e, world::World& w, Target* t) const {
        const char* name = e.GetString("Name");
        if (!name) return false;
        t->name = name;
        world::Mat4 at;
        if (const world::Entity* ent = w.Find(name)) at = ent->world;
        else if (!w.PointWorld(name, &at)) return false;

        const Tuning& tuning = app.GameTuning();
        const float zero[3]{};
        float offset[3]{}, facing[3]{};
        e.GetVec3(ape::HashName("OFFSET"), offset, zero);
        e.GetVec3(kFacing, facing, zero);
        t->pos = at.point({offset[0], offset[1], offset[2]});
        const world::Vec3 d{t->pos[0] - eye[0], t->pos[1] - eye[1], t->pos[2] - eye[2]};
        const float distance = std::hypot(d[0], d[1], d[2]);
        float cull = 0.0f;
        e.GetFloat(kDistCull, &cull, tuning.Float("Goal.BinocucomPhoto.DefaultDistCull", 60.0f));
        e.GetFloat(kDisplayTime, &t->displayTime, tuning.Float("Goal.BinocucomPhoto.DefaultDisplayTime", 2.0f));
        t->label = text(e.GetString(kPictureName));

        // FUN_002a82b8 ranks forward-facing candidates inside DistCull.
        // The retail occlusion flag from FUN_0032bcd0 needs a renderer depth query.
        float cameraFrame[16], fovY;
        camera(cameraFrame, &fovY);
        const auto dot = [&](const float* axis) { return d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2]; };
        const float depth = -dot(cameraFrame + 8);
        if (depth <= 0 || distance > cull) return true;
        t->score = tuning.Float("UI.Binocucom.TargetAngleWeight", 1.0f) * depth / distance +
                   tuning.Float("UI.Binocucom.TargetDistanceWeight", -0.01f) * distance;

        // FUN_002a51f0 measures both the screen-space offset and the visible height of the frame at the target.
        const float fieldHeight = 2.0f * depth * std::tan(fovY * kPi / 360.0f);
        const auto centre = tuning.Vec3("UI.Binocucom.ScreenCenterOffset");
        t->screen = {dot(cameraFrame) / fieldHeight * kGuiHeight, -dot(cameraFrame + 4) / fieldHeight * kGuiHeight};
        t->focus = Focus::BadFraming;
        const float screenDistance = std::hypot(t->screen[0] - centre[0], t->screen[1] - centre[1], centre[2]) / kGuiHeight;
        if (screenDistance > tuning.Float("UI.Binocucom.Max2DReticleDistance", 0.075f)) return true;
        float angle;
        e.GetFloat(ape::HashName("Angle"), &angle, tuning.Float("Goal.BinocucomPhoto.DefaultAngle", 2.0f));
        // The authored angles form a Y-Z-X rotation local to the target's frame.
        world::Qs rotation;
        const float x = facing[0] * kPi / 360.0f, y = facing[1] * kPi / 360.0f, z = facing[2] * kPi / 360.0f;
        const float sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
        const float cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
        rotation.r = {cy * cz * sx + sy * sz * cx, sy * cz * cx + cy * sz * sx,
                      cy * sz * cx - sy * cz * sx, cy * cz * cx - sy * sz * sx};
        const auto facingAxis = (at * world::FromQs(rotation)).dir({0, 0, 1});
        const float facingLength = std::hypot(facingAxis[0], facingAxis[1], facingAxis[2]);
        if (facingLength <= 0.0f) return true;
        const float cosine = std::clamp(-dot(facingAxis.data()) / (distance * facingLength), -1.0f, 1.0f);
        if (std::acos(cosine) * 180.0f / kPi >= angle) return true;

        float far, near, farFocus;
        e.GetFloat(ape::HashName("DistMax"), &far, tuning.Float("Goal.BinocucomPhoto.DefaultDistMax", 15.0f));
        e.GetFloat(ape::HashName("DistMin"), &farFocus, tuning.Float("Goal.BinocucomPhoto.DefaultDistMin", 5.0f));
        e.GetFloat(kDistMaxClose, &near, tuning.Float("Goal.BinocucomPhoto.DefaultDistMaxClose", 0.0f));
        if (fieldHeight > far) return true;
        if (fieldHeight > farFocus) t->focus = Focus::ZoomIn;
        else if (fieldHeight <= near) t->focus = Focus::ZoomOut;
        else t->focus = Focus::Locked;
        return true;
    }
    void camera(float out[16], float* fovY) const;
    void frameOpen(world::World& w) {
        world = &w;
        const std::string intro = prefix + "Bicom_Intro";
        const world::AnimClip* c = w.Anims().Find(intro);
        const std::string skel = c && c->skeleton ? c->skeleton->name : std::string();
        // (authored in the HUD camera's space: UI.3D.CameraPos (0, 0, 7.7) looking at the origin, fov UI.3D.FOV 65; the
        // frame spans x +-5.3, y +-3.75 at z 0)
        world::Entity* f = w.SpawnGeom(geometry, world::Mat4{}, std::string(), skel);
        if (!f) return;
        f->hudPass = f->hudSpace = true;
        // (the rig comes from the clip, whose reference pose is not the prefab's layout: each bone's bind is the part of
        // its name, as the prefab places it)
        if (f->skeleton)
            for (const world::Part& pt : f->parts)
                if (pt.instance >= 0 && pt.bone >= 0 && size_t(pt.bone) < f->invBind.size() &&
                    ape::HashName(w.Render()->instances[size_t(pt.instance)].name) == ape::HashName(f->skeleton->bones[size_t(pt.bone)]))
                    f->invBind[size_t(pt.bone)] = pt.local.inverse();
        frame = f->id;
        frameIdle = false;
        w.PlayAnim(*f, intro, 1.0f, 0.0f, world::EndState::Hold, false);
        w.SetVisible(*f, true, true);
        if (script) script((prefix + "Bicom_Show").c_str(), frame);
        app.Trace("binocucom: frame %s (%s, %zu parts, %zu bones)", geometry.c_str(), skel.empty() ? "no rig" : skel.c_str(),
                  f->parts.size(), f->model.size());
    }
    void frameUpdate(world::World& w) {
        world::Entity* f = frame >= 0 ? w.Get(frame) : nullptr;
        if (!f) return;
        extendFrame(w, "Idle");
        if (!frameIdle && f->player.done) {
            frameIdle = true;
            app.Trace("binocucom: frame idle");
            w.PlayAnim(*f, prefix + "Bicom_Idle", 1.0f, 0.0f, world::EndState::Loop, false);
        }
    }
    void frameClose() {
        if (frame >= 0 && world && world->Get(frame)) world->Remove(frame);
        frame = -1;
    }
    void reticle(const Target& target) {
        gui::Widget* frameWidget = seatGui("InGame.Binocucom01");
        reticleAt = target.screen;
        if (!frameWidget) return;
        if (gui::Widget* ng = frameWidget->Child("Reticle_NG")) {
            ng->SetVisible(target.focus == Focus::BadFraming);
            ng->position[0] = target.screen[0];
            ng->position[1] = target.screen[1];
        }
        if (gui::Widget* partial = frameWidget->Child("Reticle_Partial")) {
            partial->SetVisible(target.focus == Focus::ZoomIn || target.focus == Focus::ZoomOut);
            partial->position[0] = target.screen[0];
            partial->position[1] = target.screen[1];
        }
        if (gui::Widget* full = frameWidget->Child("Reticle_Full")) {
            full->SetVisible(target.focus == Focus::Locked);
            full->position[0] = target.screen[0];
            full->position[1] = target.screen[1];
            if (gui::Widget* label = full->Child("Target_Name")) label->SetString(target.label);
        }
    }
};

Binocucom::Binocucom(GameApp& app) : m(std::make_unique<Impl>(app)) {}
Binocucom::~Binocucom() { Close(); }
bool Binocucom::Active() const { return m->active; }
void Binocucom::SetScriptRunner(std::function<void(const char*, int)> run) { m->script = std::move(run); }
void Binocucom::SetFrame(const std::string& geometry, const std::string& prefix) {
    if (!geometry.empty()) m->geometry = geometry;
    m->prefix = prefix;
}

// ---- the conversations
void Binocucom::SetComponent(const ape::XmbNode& b) {
    Impl& m_ = *m;
    m_.componentDefaults();
    m_.componentSet = true;
    if (!b) return;
    // (FUN_0029fe68: h_da8fc7df InGameShowScript ... h_39a6bc36 ShowStaticScript, ShowSFX / HideSFX / AmbientSFX)
    auto str = [&](uint32_t key, std::string& out) {
        if (const char* v = b.GetString(key); v && *v) out = v;
    };
    str(0xda8fc7dfu, m_.showScript[0]), str(0x8f5661a5u, m_.showScript[1]), str(0x0c81a3e6u, m_.showScript[2]);
    str(0xc0cf4264u, m_.hideScript[0]), str(0x7595dc2au, m_.hideScript[1]), str(0xf2c11e6bu, m_.hideScript[2]);
    str(0xf3117c45u, m_.showLeft), str(0x3c7caf7fu, m_.showRight), str(0x39a6bc36u, m_.showStatic);
    str(0xa6043048u, m_.showSfx), str(0x61314be3u, m_.hideSfx), str(0xf7208eedu, m_.ambientSfx);
}

void Binocucom::LoadSpeakers(const std::vector<const ape::XmblDocument*>& entityDocs) {
    Impl& b = *m;
    b.speakers.clear();
    static const uint32_t kSpeaker = 0xfa405f99u, kBg0 = 0xeab9b1d2u, kBg1 = 0xeab9b1d3u;
    for (const ape::XmblDocument* doc : entityDocs)
        for (auto root = doc->FindRoot("ENTITIES"); root; root = root.NextSibling())
            for (auto hud = root.FirstChild("hud"); hud; hud = hud.NextSibling("hud"))
                for (auto e = hud.FirstChild(kSpeaker); e; e = e.NextSibling(kSpeaker)) {
                    Impl::Speaker sp;
                    const char* name = e.GetString("Name");
                    if (!name) continue;
                    sp.name = ape::HashName(name);
                    if (const char* v = e.GetString("Entity")) sp.entity = v;
                    if (const char* v = e.GetString("Camera")) sp.camera = v;
                    if (const char* v = e.GetString("IdleAnim")) sp.idle = v;
                    const uint8_t white[4]{255, 255, 255, 255};
                    e.GetColour(kBg0, sp.bg[0], white);
                    e.GetColour(kBg1, sp.bg[1], white);
                    b.speakers.push_back(sp);
                }
}

void Binocucom::SetBoxes(const Boxes& x, int owner, world::World& w, int slotEntities[2]) {
    Impl& b = *m;
    if (!b.componentSet) b.componentDefaults(), b.componentSet = true;
    slotEntities[0] = slotEntities[1] = -1;
    b.world = &w;
    // (the photo view is this component's in-game type too -- states 1 / 3 / 5 with the first-person camera, R1's photo
    // states 6..10 -- which the port keeps in its own path above: a close asked of the component closes it,
    // RockAndRoll_CloseBinocucom's Type="ingame" and every job-complete director's non-animated close)
    if (!x.visible && b.active) {
        b.app.Trace("binocucom boxes: hide (the photo view)");
        Close();
    }
    if (owner != b.owner && b.talkState == 0) b.owner = owner;
    if (!b.frameEntity(w)) return;
    // (FUN_0043809c: the speakers set when shown, their actors into the sequence's scope)
    if (x.visible) {
        b.setSlot(0, x.left.empty() ? 0 : ape::HashName(x.left));
        b.setSlot(1, x.right.empty() ? 0 : ape::HashName(x.right));
        for (int i = 0; i < 2; ++i) slotEntities[i] = b.slots[i].actor;
    }
    // (unless forced: nothing when the frame's visibility is already the one asked for)
    if (!x.force && x.visible == b.talkFrameVisible) {
        b.app.Trace("binocucom boxes: %s (unchanged)", x.visible ? "visible" : "hidden");
        return;
    }
    b.app.Trace("binocucom boxes: %s type %d%s left %s right %s", x.visible ? "show" : "hide", int(x.type),
                x.animated ? "" : " (not animated)", x.left.c_str(), x.right.c_str());
    b.talkShow(x.visible, int(x.type), x.animated);
    b.talkStatic = x.staticScreen;
}

bool Binocucom::BoxesSettled(bool visible) const { return m->talkState == (visible ? 3 : 0); }
int Binocucom::TalkState() const { return m->talkState; }
bool Binocucom::TalkOpen() const { return m->talkState != 0; }

void Binocucom::TalkLine(const std::string& speaker, const std::string& leftClip, const std::string& rightClip) {
    Impl& b = *m;
    b.speaking = speaker.empty() ? 0 : ape::HashName(speaker);
    b.lineClip[0] = leftClip, b.lineClip[1] = rightClip;
    b.lineStart = true;
}

void Binocucom::TalkUpdate(float dt, world::World& w) {
    (void)dt;
    Impl& b = *m;
    b.world = &w;
    if (b.talkState != 0) b.extendFrame(w, b.talkType == 0 ? "Idle" : "IdleIGC");
    switch (b.talkState) {
        case 1:   // (the Intro over: the IGC intro for the cinematic / tutorial types, else open)
            if (b.frameClipDone()) b.talkGo(b.talkType == 1 || b.talkType == 2 ? 2 : 3);
            break;
        case 2:
            b.idleSlots();
            if (b.frameClipDone()) b.talkGo(3);
            break;
        case 3:
            b.idleSlots();
            if (b.pendingClose) {
                b.pendingClose = false;
                b.talkShow(false, b.talkType, true);
            }
            break;
        case 4:
            b.idleSlots();
            if (b.frameClipDone()) b.talkGo(5);
            break;
        case 5:
            if (b.frameClipDone()) b.talkGo(0);
            break;
        default: break;
    }
    // a line's clips on the two actors (the listener's looped, the speaker's once; FUN_002a9190 +0x198 bit 30)
    if (b.lineStart) {
        b.lineStart = false;
        for (int i = 0; i < 2; ++i) {
            const Impl::Slot& sl = b.slots[i];
            world::Entity* e = sl.actor >= 0 ? w.Get(sl.actor) : nullptr;
            if (!e || b.lineClip[i].empty()) continue;
            const bool listener = sl.name != b.speaking;
            float length = 0;
            if (!w.PlayAnim(*e, b.lineClip[i], 1.0f, 0.25f, listener ? world::EndState::Loop : world::EndState::Hold, false, &length))
                b.app.Trace("binocucom: clip %s on %s: not found", b.lineClip[i].c_str(), e->name.c_str());
            else
                b.app.Trace("binocucom: clip %s on %s (%.2f s%s)", b.lineClip[i].c_str(), e->name.c_str(), length, listener ? ", looped" : "");
        }
    }
}

void Binocucom::DrawTalkViews(world::World& w) {
    Impl& b = *m;
    // (FUN_0045a9d8: while the frame is shown and the type is not in-game, each slot's actor through its speaker's
    // camera -- the level's Camera_SlyBicomTarget* -- into its 256 x 256 view over the speaker's two colours)
    if (b.talkState == 0 || b.talkType == 0 || !b.talkFrameVisible) return;
    agl::Level* level = w.Render();
    if (!level) return;
    static const char* const side[2] = {"L", "R"};
    for (int i = 0; i < 2; ++i) {
        const Impl::Slot& sl = b.slots[i];
        if (!sl.speaker || sl.actor < 0) continue;
        const agl::CameraState* cam = level->camera(sl.speaker->camera);
        if (!cam) continue;
        agl::SetMaterialOffscreen(*level, ape::HashName("Mat_" + b.prefix + "BicomIGCActor" + side[i]), i + 1);
        agl::View v;
        v.view = cam->world.inverseAffine();
        v.fovY = cam->fovY;
        v.aspect = 1.0f;
        v.nearZ = 0.1f;   // (FUN_005203b8(0.1); retail leaves the far plane at the view's default, so does this)
        // FUN_00458418: the top corners BGColor0, the bottom ones BGColor1
        agl::DrawOffscreenView(*level, i + 1, v, 256, sl.speaker->bg[1], sl.speaker->bg[0]);
    }
}

void Binocucom::ClearTalk(world::World* w) {
    Impl& b = *m;
    if (b.ambient) ape::audio::Stop(b.ambient), b.ambient = 0;
    if (w && b.talkState != 0) {
        b.world = w;
        for (int i = 0; i < 2; ++i) b.setSlot(i, 0);
        if (b.owner >= 0)
            if (world::Entity* o = w->Get(b.owner)) w->SetVisible(*o, true, true);
    }
    for (auto& sl : b.slots) sl = {};
    if (w && b.talkState != 0 && !b.active && b.frame >= 0 && w->Get(b.frame)) w->Remove(b.frame);
    if (b.talkState != 0 && !b.active) b.frame = -1;
    b.talkState = 0, b.pendingClose = b.lineStart = b.talkFrameVisible = false;
    b.owner = -1;
    b.componentSet = false;
}

void Binocucom::SetSeat(int seat) { m->seat = seat; }
void Binocucom::ShareFrames(const Binocucom& with) { m->ext = with.m->ext; }

void Binocucom::BeginView(world::World& w, float aspect, bool own) {
    Impl& b = *m;
    EndView(w);
    world::Entity* f = b.frame >= 0 ? w.Get(b.frame) : nullptr;
    if (!own) {
        // (another player's view: neither this frame nor this player's GUI)
        if (f && f->visible) w.SetVisible(*f, false, true), b.viewFrameHidden = b.frame;
        for (const char* root : {"InGame.Binocucom01", "InGame.BinocucomPhoto"})
            if (gui::Widget* g = b.seatGui(root); g && g->visible) b.viewHidden.emplace_back(g, true), g->SetVisible(false);
        return;
    }
    if (!b.active) return;
    // its own view: the frame continued to the view's width (the original knows 16:9 and 4:3: a view wider than 16:9
    // as the wide picture), and the reticle where the target is in the view. Update places it in the 16:9 picture's
    // GUI pixels from the binocucom's own FOV; a view narrower than 16:9 shows the GUI canvas taller (HudGuiScale) and,
    // below 4:3, the scene with the 4:3 width of view kept (coop::ViewFov): the target sits clamp(16/9 / aspect, 1, 4/3)
    // times as far from the centre in GUI pixels
    if (f) b.extendFrame(w, "Idle", aspect);
    const float k = std::clamp(16.0f / 9.0f / std::max(aspect, 0.1f), 1.0f, 4.0f / 3.0f);
    if (gui::Widget* frameWidget = b.seatGui("InGame.Binocucom01"))
        for (const char* r : {"Reticle_NG", "Reticle_Partial", "Reticle_Full"})
            if (gui::Widget* ret = frameWidget->Child(r)) ret->position[0] = b.reticleAt[0] * k, ret->position[1] = b.reticleAt[1] * k;
}

void Binocucom::EndView(world::World& w) {
    Impl& b = *m;
    if (b.viewFrameHidden >= 0)
        if (world::Entity* f = w.Get(b.viewFrameHidden)) w.SetVisible(*f, true, true);
    b.viewFrameHidden = -1;
    for (auto& [g, was] : b.viewHidden) g->SetVisible(was);
    b.viewHidden.clear();
}

void Binocucom::Close() {
    if (!m->active) return;
    m->active = false;
    m->frameClose();
    m->show("InGame.Binocucom01", nullptr, false);
    m->show("InGame.BinocucomPhoto", nullptr, false);
    m->app.PlaySound(".Binocucom_Off");
    m->app.Trace("binocucom off");
}

void Binocucom::Update(float dt, uint32_t pressed, uint32_t held, float lookX, float lookY, float zoom, const float head[3], float facing,
                       bool allowed, world::World& w, world::Goals& goals) {
    Impl& b = *m;
    if (!b.active) {
        if (!allowed || !(pressed & ape::Pad_R3)) return;
        b.active = true;
        b.tune.load(b.app.GameTuning());
        b.yaw = facing, b.pitch = 0, b.fovDeg = b.tune.fovMax;   // (looking where the game camera looked; FUN_0010bd88)
        b.yawVel = b.pitchVel = b.fullTime = 0;
        b.equipTime = b.equipDuration;
        b.focused.clear(), b.photoTime = b.errorTime = -1;
        b.show("InGame.Binocucom01", nullptr, true);
        b.show("InGame.Binocucom01", "BinocucomPhotoError", false);
        b.app.PlaySound(".Binocucom_On");
        b.app.Trace("binocucom on (yaw %.3f)", b.yaw);
        std::copy_n(head, 3, b.eye);
        for (const ape::XmbNode& e : goals.PhotoTargets()) {   // (where the targets are: the routes aim with these)
            Target t;
            if (!b.evaluate(e, w, &t)) continue;
            const float dx = t.pos[0] - head[0], dy = t.pos[1] - head[1], dz = t.pos[2] - head[2];
            b.app.Trace("binocucom: target %s at %.2f %.2f %.2f (yaw %.3f pitch %.3f, %.1f m)", t.name.c_str(), t.pos[0], t.pos[1],
                        t.pos[2], std::atan2(-dx, -dz), std::atan2(dy, std::hypot(dx, dz)), std::sqrt(dx * dx + dy * dy + dz * dz));
        }
    } else if (!allowed || (pressed & (ape::Pad_R3 | ape::Pad_Circle))) {
        Close();
        return;
    }
    std::copy_n(head, 3, b.eye);
    if (b.equipTime > 0) {
        b.equipTime = std::max(0.0f, b.equipTime - dt);
        if (b.equipTime > 0) return;
        b.app.Trace("binocucom: camera handoff");
    }
    if (b.frame < 0) b.frameOpen(w);
    // the polaroid after a photo, then back to the view
    if (b.photoTime >= 0) {
        b.photoTime -= dt;
        if (b.photoTime <= 0) {
            b.photoTime = -1;
            if (gui::Widget* p = b.seatGui("InGame.BinocucomPhoto")) p->RunScript("Binocucom_PhotoDisplay_End");
            b.show("InGame.BinocucomPhoto", nullptr, false);
        }
        return;
    }
    if (b.errorTime >= 0 && (b.errorTime += dt) > 1.5f) {
        b.errorTime = -1;
        b.show("InGame.Binocucom01", "BinocucomPhotoError", false);
    }
    // aim (FUN_0010d258): the stick squared; the faster speeds after AngVelThresholdTime at full deflection; slower as
    // the view narrows (FOV.RotDamp at the narrowest); eased by AngularDamping; the pitch held within its limits
    {
        const BicomTuning& t = b.tune;
        const float sx = lookX * std::fabs(lookX), sy = lookY * std::fabs(lookY), mag = std::hypot(sx, sy);
        if (mag > 0.9f) b.fullTime += dt;
        else if (mag < 0.3f) b.fullTime = 0;
        const float* vel = b.fullTime >= t.threshold ? t.vel2 : t.vel1;
        const float k = (1.0f - (t.fovMax - b.fovDeg) / (t.fovMax - t.fovMin)) * (1.0f - t.rotDamp) + t.rotDamp;
        b.pitchVel = damped(b.pitchVel, sy * vel[0] * kPi / 180.0f * k, t.damping[0], dt);
        b.yawVel = damped(b.yawVel, -sx * vel[1] * kPi / 180.0f * k, t.damping[1], dt);
        const float pitchDeg = b.pitch * 180.0f / kPi;
        if (pitchDeg < t.minPitch) b.pitchVel = std::max(b.pitchVel, 0.0f);
        else if (pitchDeg > t.maxPitch) b.pitchVel = std::min(b.pitchVel, 0.0f);
        b.yaw += b.yawVel * dt;
        b.pitch += b.pitchVel * dt;
        // zoom: past the dead zone the FOV is scaled by (1 - z x FOV.Scale) each 1/60 s, within FOV.Min .. Max
        float fov = b.fovDeg;
        if ((zoom > t.deadZone && fov > t.fovMin) || (zoom < -t.deadZone && fov < t.fovMax))
            fov *= std::pow(1.0f - zoom * t.fovScale, dt * 60.0f);
        b.fovDeg = std::clamp(fov, t.fovMin, t.fovMax);
    }
    b.frameUpdate(w);
    // the targets: the list on the left (the first one left to photograph, its box), the one in the reticle
    Target best;
    std::string first;
    for (const ape::XmbNode& e : goals.PhotoTargets()) {
        Target t;
        if (!b.evaluate(e, w, &t)) continue;
        if (first.empty()) first = t.label;
        if (best.score < t.score) best = std::move(t);
    }
    if (gui::Widget* list = b.seatGui("InGame.Binocucom01", "TargetList")) {
        list->SetVisible(!first.empty());
        if (gui::Widget* tx = list->Child("Text")) tx->SetString(first);
        if (gui::Widget* mark = list->Child("CheckMark")) mark->SetVisible(false);
    }
    const bool locked = best.focus == Focus::Locked;
    if (locked && b.focused != best.name) {
        b.app.PlaySound(".Binocucom_Lock");
        b.app.Trace("binocucom: focused %s at %.2f %.2f %.2f (fov %.2f)", best.name.c_str(),
                    best.pos[0], best.pos[1], best.pos[2], b.fov());
    }
    if (locked) b.focused = best.name;
    else b.focused.clear();
    b.reticle(best);
    // a character that shoots through it fires with R1 (FUN_0013fe78's shoot state, R1 held: again after
    // each shot's interval) instead of taking photos
    float fwd[3];
    b.forward(fwd);
    if (b.shooter && b.shooter(b.eye, fwd, b.fov(), (held & ape::Pad_R1) != 0)) return;
    if (pressed & ape::Pad_R1) {
        if (locked) {
            goals.Event("photo", best.name, "");
            b.app.Trace("binocucom: photo of %s", best.name.c_str());
            b.app.PlaySound(".Binocucom_Photo");
            {
                Impl* self = &b;
                b.app.RequestScenePicture([self](int w, int h, const std::string& rgb) { self->takePicture(w, h, rgb); }, b.seat);
            }
            if (gui::Widget* p = b.seatGui("InGame.BinocucomPhoto")) {
                if (gui::Widget* l = p->Find("Polaroid.Label")) l->SetString(best.label);
                if (gui::Widget* d = p->Find("Polaroid.Date")) {
                    char s[32];
                    const std::time_t now = std::time(nullptr);
                    std::strftime(s, sizeof s, "%b %d %Y", std::localtime(&now));
                    d->SetString(s);
                }
                p->RunScript("Binocucom_PhotoDisplay_Start");
            }
            b.photoTime = best.displayTime;
            b.focused.clear();
            b.reticle({});   // (the polaroid alone)
        } else {
            b.app.Trace("binocucom: photo, no target (yaw %.3f pitch %.3f fov %.2f)", b.yaw, b.pitch, b.fov());
            b.app.PlaySound(".Binocucom_PhotoFail");
            if (gui::Widget* e = b.seatGui("InGame.Binocucom01", "BinocucomPhotoError")) {
                const char* error = best.focus == Focus::ZoomIn ? "UI.Binocucom.PhotoErrorZoomInStr" :
                                    best.focus == Focus::ZoomOut ? "UI.Binocucom.PhotoErrorZoomOutStr" :
                                    best.focus == Focus::NoTarget ? "UI.Binocucom.PhotoErrorNoItemsInViewStr" :
                                    "UI.Binocucom.PhotoErrorBadFramingStr";
                const char* fallback = best.focus == Focus::ZoomIn ? "$PhotoOpPicture_PhotoErrorZoomIn" :
                                       best.focus == Focus::ZoomOut ? "$PhotoOpPicture_PhotoErrorZoomOut" :
                                       best.focus == Focus::NoTarget ? "$PhotoOpPicture_PhotoErrorNoItemsInView" :
                                       "$PhotoOpPicture_PhotoErrorBadFraming";
                const std::string key = b.app.GameTuning().String(error, fallback);
                e->SetString(b.text(key.c_str()));
                e->SetVisible(true);
                b.errorTime = 0;
            }
        }
    }
}

void Binocucom::Impl::camera(float out[16], float* fovY) const {
    const Impl& b = *this;
    if (b.equipTime > 0) {
        std::copy_n(b.openCam, 16, out);
        *fovY = b.openFov;
        return;
    }
    float f[3];
    b.forward(f);
    // x right, y up, z back (the camera looks down -z)
    const float z[3] = {-f[0], -f[1], -f[2]};
    float x[3] = {z[2], 0, -z[0]};   // up x z
    const float xl = std::hypot(x[0], x[2]);
    x[0] /= xl, x[2] /= xl;
    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    const float m16[16] = {x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0, b.eye[0], b.eye[1], b.eye[2], 1};
    std::copy_n(m16, 16, out);
    *fovY = b.fov();
}

void Binocucom::SetShooter(std::function<bool(const float eye[3], const float fwd[3], float fovDeg, bool fire)> fire) {
    m->shooter = std::move(fire);
}

void Binocucom::SetOpeningCamera(const float m16[16], float fovY, float seconds) {
    std::copy_n(m16, 16, m->openCam);
    m->openFov = fovY;
    m->equipDuration = seconds;
}
bool Binocucom::Equipping() const { return m->active && m->equipTime > 0; }

void Binocucom::Camera(float out[16], float* fovY) const { m->camera(out, fovY); }

bool Binocucom::AutoPhoto(world::World& w, world::Goals& goals) {
    Impl& b = *m;
    for (const ape::XmbNode& e : goals.PhotoTargets()) {
        Target t;
        if (!b.evaluate(e, w, &t)) continue;
        goals.Event("photo", t.name, "");
        b.app.Trace("autoplay: photo of %s", t.name.c_str());
        return true;
    }
    return false;
}

}  // namespace cane::sly4
