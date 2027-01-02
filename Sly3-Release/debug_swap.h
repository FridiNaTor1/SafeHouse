#pragma once

#include "debug_cast.h"

// Appearance only. The session belongs to one player in one world. The menu
// uses the cast's existing names and preview type, but no controller handoff.
namespace debugswap
{
std::vector<debugcast::Entry> list(SW* world);
void requestPreview(SW* world, int key);
std::string select(SW* world, int key);
std::string step(SW* world, bool enabled);
}

#ifdef SLY3_DEBUG_SWAP_IMPLEMENTATION
#include "binoc3.h"
#include "combo3.h"
#include "gang.h"
#include "game/guru3.h"
#include "jt.h"
#include <glm/gtc/quaternion.hpp>
#include "pcinput.h"
#include "pcrc.h"
#include "po.h"
#include "sly.h"
#include "so.h"
#include "transition.h"
#include <array>

namespace debugswap
{
namespace
{
using debugcast::detail::roles;
constexpr int first = 3, last = 5;
static_assert(roles[first].cid == sly3::CID_GURU && roles[4].cid == sly3::CID_PANDA_KING &&
              roles[last].cid == sly3::CID_PENELOPE);
enum Motion { Idle, Walk, Run, Jump, Fall, Hit, Attack, MotionCount };

// Store only detached drawing records. No clone is added to the world, no
// donor script, animation event, physics, character init or input handler runs.
struct Model
{
    struct Piece {
        std::unique_ptr<ALO> node;
        std::vector<std::vector<GLOBBONEBIND>> binds;
    };
    struct Clip {
        float duration = 0.f;
        std::vector<std::pair<XF*, const TRKP*>> tracks;
    };
    std::vector<Piece> tree;
    std::vector<ALO*> draw;
    std::array<Clip, MotionCount> clips;

    bool load(ALO* source)
    {
        std::unordered_map<const XF*, XF*> records;
        std::unordered_map<int, ALO*> byId;
        auto copy = [&](auto& recurse, ALO* src, ALO* parent, bool visible) -> bool {
            if (tree.size() >= 512) return false;
            auto& piece = tree.emplace_back();
            ALO* a = (piece.node = std::make_unique<ALO>()).get();
            a->pcls = src->pcls;
            a->oid = src->oid;
            a->fInWorld = false;
            a->paloParent = parent;
            byId.emplace(src->oid, a);
            if (src->oidInstance >= 0) byId.emplace(src->oidInstance, a);
            for (const auto& r : src->axf) {
                auto& v = *a->axf.emplace_back(std::make_unique<XF>());
                v.palo = a;
                v.kind = r->kind;
                v.tag = r->tag;
                v.matLoad = v.mat = r->mat;
                v.pxfRef = r->pxfRef;
                v.pxfOrigin = r->pxfOrigin;
                records.emplace(r.get(), &v);
            }
            for (int i = 0; i != 3; ++i) a->apxfRef[i] = src->apxfRef[i];
            // Same solid-body selection as the character preview. Omit
            // projectiles, map markers and particles owned by the actor.
            if (visible && src->pglobset) {
                const auto& groups = src->pglobset->aglob;
                if (std::any_of(groups.begin(), groups.end(), [&](const GLOB& g) {
                    return g.rp == 4 && FAloGlobShown(src,g.n0,!(g.grfGroup & 0x800));
                })) {
                    a->pglobset = src->pglobset;
                    a->aglobShown = src->aglobShown;
                    if (const auto* b = PaabindKept(src)) piece.binds = *b;
                    for (size_t j = 0; j < groups.size(); ++j)
                        if (!groups[j].abone.empty() && (j >= piece.binds.size() ||
                            piece.binds[j].size() != groups[j].abone.size())) return false;
                    draw.push_back(a);
                }
            }
            // A hidden child can own a bone of a visible group. Keep its
            // transform even when its equipment should not be displayed.
            for (LO* child : src->aploChild)
                if (auto* part = dynamic_cast<ALO*>(child); part && part->paloParent == src &&
                    !recurse(recurse,part,a,visible && !part->fRemoved && !part->fRemoveAtStart)) return false;
            return true;
        };
        if (!copy(copy,source,nullptr,true) || draw.empty() || source->axf.empty()) return false;
        auto map = [&](const XF* r) -> XF* {
            auto it = records.find(r);
            return it == records.end() ? nullptr : it->second;
        };
        bool skinned = false;
        for (auto& piece : tree) {
            auto* a = piece.node.get();
            for (auto& r : a->axf) {
                if (r->pxfRef && !map(r->pxfRef)) return false;
                r->pxfRef = map(r->pxfRef);
                r->pxfOrigin = map(r->pxfOrigin);
            }
            for (auto& p : a->apxfRef) p = map(p);
            for (auto& group : piece.binds) for (auto& b : group) {
                b.pxfBone = map(b.pxfBone);
                if (!b.pxfBone) return false;
                skinned = true;
            }
        }
        if (!skinned) return false;

        // The three actors use PostLoadGuru/PostLoadPandaKing's part slots.
        // Resolve tracks only within this model, never by live-world OID.
        auto part = [&](uint32_t slot) -> LO* {
            for (const auto& [id,p] : source->apart) if (id == slot) return p;
            return nullptr;
        };
        auto bind = [&](Motion motion, ASEG* segment) {
            if (!segment) return false;
            auto* data = PasegdOf(segment);
            if (!data || !(data->tMax > 0.f && std::isfinite(data->tMax))) return false;
            Clip clip;
            clip.duration = data->tMax;
            ALO* root = tree.front().node.get();
            for (const auto& ch : data->achn) {
                if (ch.fDisabled || ch.fScalar || !ch.ptrkp) continue;
                auto it = byId.find(ch.oid);
                if (it == byId.end()) continue;
                XF* r = PxfFindAlo(it->second, ch.isub);
                // Root motion belongs to the real player.
                if (r && r != root->axf[0].get() && r != PxfPos(root) && r != PxfRot(root))
                    clip.tracks.emplace_back(r,ch.ptrkp.get());
            }
            if (clip.tracks.empty()) return false;
            clips[motion] = std::move(clip);
            return true;
        };
        // SM 451's first real idle loop is 35005 for each supported model
        // in c_ext and c_intro. Some transitions have no animation at all.
        if (auto* sm = dynamic_cast<SM*>(part(0x1028)))
            for (const auto& edge : sm->asmt)
                if (edge.isFrom >= 0 && edge.isFrom == edge.isTo && bind(Idle, edge.paseg)) break;
        auto slot = [&](Motion m, uint32_t id) { return bind(m,dynamic_cast<ASEG*>(part(id))); };
        if (!slot(Walk,FN3_TAG | 0x1494)) slot(Walk,FN3_TAG | 0x14D4);
        if (!slot(Run,FN3_TAG | 0x1584)) slot(Run,FN3_TAG | 0x1544);
        slot(Jump,0x3E0);
        slot(Fall,0x3F4);
        slot(Hit,FN3_TAG | 0xF4C);

        // Read a donor's own standing strike (combo3.cpp). Prefer Square,
        // then an unkeyed strike for the Guru. Never start a second combo.
        for (int button : {0x80, 0}) {
            for (LO* def : source->aploOwned) {
                if (!def || def->Cid() != 0x94 || def->paloParent != source) continue;
                int press = 0, oid = -1;
                for (const auto& opt : def->aopt) {
                    if (opt.aval.empty()) continue;
                    if (opt.eopid == 1659) press = opt.aval.front().n;
                    if (opt.eopid == 1673) oid = opt.aval.front().n;
                }
                if (press == button && oid >= 0 &&
                    bind(Attack,dynamic_cast<ASEG*>(sly3::PloFindOwned3(source,oid)))) break;
            }
            if (!clips[Attack].tracks.empty()) break;
        }
        return !clips[Idle].tracks.empty() && !clips[Walk].tracks.empty() && !clips[Run].tracks.empty();
    }
};

// The kept library lives until exit. Keep the three small render trees equally
// stable, including while the previous frame is still using their addresses.
std::array<Model,last-first+1> models;
struct Session {
    SW* world = nullptr;
    uint32_t serial = 0;
    ALO* host = nullptr;
    int key = -1;
    Model* model = nullptr;
    bool inScene = false, drawing = false;
    Motion motion = MotionCount;
    float began = 0;
} session;

bool sameWorld(const SW* w) { return w && session.world == w && session.serial == w->serial; }
void clear() {
    if (session.inScene) RequestPcSceneRebuild();
    session = {};
}

ALO* player(SW* world) {
    if (!world || !g_pcinput.fDebugKeys || !FCanDebugHandoff3() || split3::FActive() ||
        FPcRcActive() || IdefPcCharPuppet() >= 0 || sly3::FModTestWorld(world) ||
        g_transition.wipes != WIPES_Idle || FSkipCutFastForward() || sly3::debugprops::sceneRunning()) return nullptr;
    auto* p = dynamic_cast<ALO*>(PloPoCurrent(world));
    if (!p || p->fSpareNs || p->Cid() < sly3::CID_JT || p->Cid() > sly3::CID_PENELOPE ||
        !p->fInWorld || p->fRemoved || !PxfPos(p) || NPoEnabled(p) != 1 ||
        sly3::NModVehicleDriverDrawOverride(p) >= 0) return nullptr;
    return p;
}

ALO* source(int record, int key) {
    auto* a = dynamic_cast<ALO*>(PloKeptFind(record,roles[key].oid,roles[key].cid));
    return a && !a->paloParent ? a : nullptr;
}
int library(int key) {
    const int firstRecord = sly3::debugprops::landWorld;
    auto state = PckwsKeptWorld(firstRecord);
    if (state == PCKWS_Failed || (state == PCKWS_Ready && !source(firstRecord,key)))
        return sly3::debugprops::alternateLand;
    return firstRecord;
}
} // namespace

std::vector<debugcast::Entry> list(SW* world)
{
    std::vector<debugcast::Entry> rows;
    auto* host = player(world);
    if (sameWorld(world))
        rows.push_back({-1,"Original", "Back", "Restore the player model", session.host, true});
    for (int k = first; k <= last; ++k) {
        const auto record = library(k);
        auto* donor = source(record,k);
        const auto state = PckwsKeptWorld(record);
        const bool active = sameWorld(world) && session.key == k;
        const bool available = host && host->Cid() != roles[k].cid &&
            (donor || state == PCKWS_None || state == PCKWS_Loading);
        rows.push_back({k, roles[k].name, active ? (session.model ? "Current" : "Loading") :
            !available ? "Unavailable" : donor ? "Ready" : state == PCKWS_Loading ? "Loading" : "Load",
            "Keep your current abilities", donor, available && !active});
    }
    return rows;
}
void requestPreview(SW* world, int key)
{
    if (key < first || key > last || !player(world)) return;
    const int record = library(key);
    if (PckwsKeptWorld(record) == PCKWS_None && !FPcKeptWorldsLoading()) RequestPcCastWorld(record);
    if (FPcKeptWorldsLoading()) PumpPcKeptWorlds(world);
}
std::string select(SW* world, int key)
{
    if (key == -1) { clear(); return "Original"; }
    ALO* host = player(world);
    if (!host || key < first || key > last || host->Cid() == roles[key].cid) return "Unavailable";
    clear();
    session = {world,world->serial,host,key};
    return step(world,true);
}
std::string step(SW* world, bool enabled)
{
    if (session.key < 0) return {};
    if (!enabled || !sameWorld(world) || player(world) != session.host) { clear(); return {}; }
    if (session.model) return {};
    const int key = session.key;
    const int record = library(key);
    const auto state = PckwsKeptWorld(record);
    if (state == PCKWS_None || state == PCKWS_Loading) {
        if (state == PCKWS_None && !FPcKeptWorldsLoading()) RequestPcCastWorld(record);
        return {};
    }
    auto* donor = source(record,key);
    Model& m = models[key-first];
    if (!donor || (m.tree.empty() && !m.load(donor))) {
        m = {};
        clear();
        return "Character unavailable";
    }
    session.model = &m;
    RequestPcSceneRebuild();
    return roles[key].name;
}

namespace
{
Motion movement(ACTOR& actor, float phase)
{
    if (actor.nSubDF4 >= 0 || actor.dmg.fDeathSent) return Hit;
    if (phase >= 0.f) return Attack;
    if (actor.jump.state >= 0)
        return actor.jump.state <= 1 ? Jump : Fall;
    if (auto* s = dynamic_cast<SLY*>(&actor)) {
        if (s->jts == jts::Stand) return Idle;
        if (s->jts == jts::Walk || s->jts == jts::Sneak) return Walk;
        if (s->jts == jts::Run) return Run;
    }
    if (auto* b = dynamic_cast<BENTLEY*>(&actor)) {
        if (b->state == BS3_Idle) return Idle;
        if (b->state == BS3_Walk) return Walk;
        if (b->state == BS3_Run) return Run;
    }
    if (auto* m = dynamic_cast<MURRAY*>(&actor); m && m->state >= 0 && m->state <= 2)
        return Motion(m->state);
    if (auto* g = dynamic_cast<sly3::GURU*>(&actor); g && g->state >= 0 && g->state <= 2 &&
        !g->ploRide && g->stateFw < 0) return Motion(g->state);
    return Idle;
}

void append(SW* world, std::vector<ALO*>& out)
{
    if (!session.model || !sameWorld(world)) return;
    for (const auto& piece : session.model->tree)
        if (!piece.binds.empty()) SetAloBoneBindings(piece.node.get(), piece.binds);
    const auto& draw = session.model->draw;
    out.insert(out.end(), draw.begin(), draw.end());
    session.inScene = true;
}

// The donors have no pipe clips. Transfer the player's grip to the detached
// rig, rotating only linked arm bones. Wrist tags differ between characters.
XF* joint(ALO* root, int tag)
{
    for (const auto& r : root->axf)
        if (r->kind == 6 && r->tag == tag) return r.get();
    return nullptr;
}

bool linked(const XF* child, const XF* parent)
{
    for (int i = 0; child && i < 6; ++i, child = child->pxfRef)
        if (child == parent) return true;
    return false;
}

void turnJoint(XF* bone, XF* end, glm::vec3 target)
{
    // Work in the parent frame so joint offsets and bone lengths are preserved.
    const glm::mat3 parent(bone->pxfRef->matWorld);
    if (!(std::abs(glm::determinant(parent)) > 1e-6f)) return;
    const auto inv = glm::inverse(parent);
    const glm::vec3 origin(bone->matWorld[3]);
    auto from = inv * (glm::vec3(end->matWorld[3]) - origin);
    auto to = inv * (target - origin);
    if (!(glm::length(from) > .01f && glm::length(to) > .01f)) return;
    const auto rot = glm::mat4_cast(glm::quat(glm::normalize(from),glm::normalize(to)));
    const auto offset = bone->mat[3];
    bone->mat = rot * bone->mat;
    bone->mat[3] = offset;
}

void gripPipe(ACTOR& host, ALO* root)
{
    struct Arm { XF *shoulder, *elbow, *wrist, *hand; glm::vec3 target; };
    Arm arms[2]{};
    UpdateXfWorlds(root);
    const glm::vec3 grip = PosJtConvert(host.palo,nullptr,host.climb.posHand);
    const glm::vec3 up(0,0,1);
    auto pos = [](const XF* r) { return glm::vec3(r->matWorld[3]); };
    for (int i=0; i<2; ++i) {
        auto& arm = arms[i];
        arm.shoulder = joint(root,52+i);
        arm.elbow = joint(root,54+i);
        arm.wrist = joint(root,root->Cid() == sly3::CID_PENELOPE ? 37-i : 6962-i);
        arm.hand = joint(host.palo,37-i);
        if (!arm.shoulder || !arm.elbow || !arm.wrist || !arm.hand) return;
    }
    // Align broad shoulders behind the pipe. Follow the real hand heights
    // as the climbing animation alternates, even when climbing downwards.
    auto& frame = root->axf.front()->mat;
    const auto mid = .5f * (pos(arms[0].shoulder)+pos(arms[1].shoulder));
    const float span = glm::distance(pos(arms[0].shoulder),pos(arms[1].shoulder));
    if (!(span > 1.f && span < 300.f)) return;
    // Keep the King's face clear of his much wider hands.
    const bool king = root->Cid() == sly3::CID_PANDA_KING;
    const float setback = std::max(32.f,(king ? .58f : .51f)*span);
    frame[3] += glm::vec4(grip - mid - glm::vec3(frame[0])*setback + up*(king ? 22.f : -8.f),0.f);
    UpdateXfWorlds(root);
    for (int i=0; i<2; ++i) {
        auto& arm = arms[i];
        // Some rigs animate a hand independently of its elbow.
        if (!linked(arm.elbow,arm.shoulder) || !linked(arm.wrist,arm.elbow)) continue;
        const auto side = glm::vec3(frame[1]) * (i ? -1.f : 1.f);
        const float reach = std::clamp(pos(arm.hand).z-grip.z,-38.f,38.f);
        arm.target = grip + side * (.14f*span) + up*reach;
        const auto start = pos(arm.shoulder);
        const float a = glm::distance(start,pos(arm.elbow));
        const float b = glm::distance(pos(arm.wrist),pos(arm.elbow));
        const float d = glm::distance(start,arm.target);
        if (!(d > .01f)) continue;
        const auto axis = (arm.target-start)/d;
        const auto out = side - up;
        const auto bend = out - axis*glm::dot(out,axis);
        if (!(glm::length(bend) > .01f)) continue;
        const float x = std::clamp((a*a-b*b+d*d)/(2*d),-a,a);
        const auto elbow = start + x*axis + std::sqrt(std::max(0.f,a*a-x*x))*glm::normalize(bend);
        turnJoint(arm.shoulder,arm.elbow,elbow);
        UpdateXfWorlds(root);
        turnJoint(arm.elbow,arm.wrist,arm.target);
    }
}

// Game thread only, before any pass helper reads the pose. Use the same
// foot pivot and heading as the native player. A missing clip can change
// the pose, never the identity of the visible player.
void pose(const SW* world)
{
    session.drawing = false;
    if (!session.inScene || !sameWorld(world) || player(session.world) != session.host ||
        !FAloDrawn(world,session.host) || SDebugCharScale() != 1.f) return;
    auto* a = dynamic_cast<ACTOR*>(PstepFromLo(session.host));
    if (!a || a->palo != session.host) return;
    auto& model = *session.model;
    const float phase = sly3::Combo3ClipPhase(a);
    Motion next = movement(*a, phase);
    if (next == Fall && model.clips[Fall].tracks.empty()) next = Jump;
    if (model.clips[next].tracks.empty()) next = Idle;
    if (next != session.motion) {
        session.motion = next;
        session.began = g_clock.t;
    }
    const auto& clip = model.clips[next];
    const float elapsed = std::max(0.f,g_clock.t-session.began);
    // Sample the active attack clock so chaining, cancellation and time
    // scaling remain synchronized with the original hit detection.
    const float time = next == Attack ? phase * clip.duration :
        next == Jump || next == Fall || next == Hit ? std::min(elapsed,clip.duration)
                                                    : std::fmod(elapsed,clip.duration);
    for (const auto& piece : model.tree)
        for (auto& r : piece.node->axf) r->mat = r->matLoad;
    for (const auto& [r,track] : clip.tracks) {
        glm::vec4 value(0.f);
        track->Eval(&value,nullptr,time,1.f);
        r->mat = MatXfWithValue(r,value);
    }
    const glm::vec4 feet = PxfPos(a->palo)->matWorld * glm::vec4(glm::vec3(a->vecBase),1.f);
    const float angle = RadStepHeading(a), c = std::cos(angle), s = std::sin(angle);
    glm::mat4 frame(1.f);
    frame[0] = glm::vec4(c,s,0.f,0.f);
    frame[1] = glm::vec4(-s,c,0.f,0.f);
    frame[3] = feet;
    model.tree.front().node->axf.front()->mat = frame;
    if (a->nSubF54 >= 0 && a->pcrvF50 && a->ploF5C && dynamic_cast<SLY*>(a))
        gripPipe(*a,model.tree.front().node.get());
    for (const auto& piece : model.tree) {
        ALO* p = piece.node.get();
        p->gFade = a->palo->gFade * a->g10D4;
        UpdateXfWorlds(p);
        for (const auto& r : p->axf)
            for (int i = 0; i < 4; ++i)
                if (!glm::all(glm::lessThan(glm::abs(r->matWorld[i]),glm::vec4(1e7f)))) return;
    }
    session.drawing = true;
}

int visibility(const ALO* actor)
{
    if (!session.inScene) return -1;
    if (!actor->fInWorld && FLoInParentChain(actor,session.model->tree.front().node.get()))
        return session.drawing ? 1 : 0;
    if (session.drawing && FLoInParentChain(actor,session.host)) return 0;
    return -1;
}
} // namespace
} // namespace debugswap
#endif
