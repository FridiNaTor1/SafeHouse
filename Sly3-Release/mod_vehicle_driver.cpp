#include "mod_vehicle_driver.h"
#include "mod_vehicle_ragdoll.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "actor.h"
#include "alo.h"
#include "animfind.h"
#include "asega.h"
#include "binoc.h"
#include "clock.h"
#include "game/sly3.h"
#include "ik.h"
#include "mod_vehicle_appearance.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_object.h"
#include "vehicle_ragdoll.h"
#include "game/scptgame3.h"
#include "game/ship3.h"
#include "skipcut.h"
#include "transition.h"
#include "dance.h"
#include "mod_test_world.h"
#include "runtime/crew.h"
#include "step.h"
#include "xfphys.h"
#endif
#include "vehicle_host.h"
#include "po.h"
#include "so.h"
#include "stepphys.h"
#include "sw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <unordered_set>
#include <glm/gtc/quaternion.hpp>

namespace sly3
{
namespace
{
// The safe-house script state machine owns these separately authored clips on each actor.
constexpr int kSeatMachine = 452;
constexpr int kSitDown = 6484;
constexpr int kSeated = 6486;
constexpr int kStandUp = 6482;

struct SeatContact
{
    std::string_view mount;
    int transformTag;
    glm::vec4 footOffset;
};

// The foot targets identify the ankle. The grips identify the palm's IK contact point.
constexpr std::array<SeatContact, 4> kSeatContacts{{
    {"driver_left_foot", 0x2b, {82, -11, -10, 1}},
    {"driver_right_foot", 0x2a, {71, 10, -10, 1}},
    {"driver_left_grip", 0x25, {}},
    {"driver_right_grip", 0x24, {}},
}};

struct DriverPose
{
    const SW* world = nullptr;
    uint32_t serial = 0;
    ModVehicleSpawnSource source;
    LO* car = nullptr;
    ALO* player = nullptr;
    ASEG* enter = nullptr;
    ASEG* sit = nullptr;
    ASEG* exit = nullptr;
    ASEGA* playing = nullptr;
    float time = 0.0f;
    glm::mat4 approach{1.0f};
    glm::vec3 outside{};
    glm::vec3 exitHeading{};
    float exitPace = 1.f;
    bool placed = false;
    bool entering = false;
    bool exitPending = false;
    bool withdrawing = false;
    glm::vec3 localLanding{};
    bool loggedContacts = false;
    bool loggedSettled = false;
    glm::vec3 lastPosition{};
    float brace = 0.f;
    bool traced = false;
    std::array<glm::vec3, 5> previousContacts{};
    std::array<ALOPAIR*, kSeatContacts.size()> limbs{};
    XF* chest = nullptr;
    XF* head = nullptr;
    glm::mat3 headRest{1.0f};
    std::vector<std::pair<XF*, glm::mat4>> original;
    std::vector<ALO*> objects;
    std::unordered_set<const ALO*> drawn;
    std::unordered_set<const ALO*> hidden;
};

DriverPose s_driver;

struct DoorReach
{
    const SW* world = nullptr;
    uint32_t serial = 0;
    ALO* player = nullptr;
    ASEGA* playing = nullptr;
    LO* car = nullptr;
    ModVehicleSpawnSource source;
    ALOPAIR* rightArm = nullptr;
    XF* handPosition = nullptr;
    float time = 0.0f;
    bool loggedContact = false;
    bool staged = false;
    glm::mat4 facing{1.f};
    std::unordered_set<const ALO*> hidden;
};

DoorReach s_reach;

struct MuteClipEvents
{
    bool previous = g_fAsegaEventsMuted;
    MuteClipEvents() { g_fAsegaEventsMuted = true; }
    ~MuteClipEvents() { g_fAsegaEventsMuted = previous; }
};

ASEG* FindSeatClip(ALO* player, SM* machine, int oid)
{
    for (LO* child : machine->aploChild)
        if (child->oid == oid && FLoInParentChain(child, player))
            return dynamic_cast<ASEG*>(child);
    return nullptr;
}

bool FCompatiblePose(ALO* player, ASEG* clip, int minimumChannels = 8)
{
    if (!clip) return false;
    const ASEGD& data = *PasegdOf(clip);
    if (!std::isfinite(data.tMax) || data.tMax <= 0.0f || data.tMax > 10.0f || !data.achg.empty()) return false;
    int bound = 0;
    for (const ASEGCHN& channel : data.achn)
    {
        if (channel.fDisabled) continue;
        ALO* object = nullptr;
        XF* joint = nullptr;
        GetAsegChannelTarget(clip, player, channel, &object, &joint);
        if (object && !FLoInParentChain(object, player)) return false;
        if (joint) ++bound;
    }
    return bound >= minimumChannels;
}

bool IsSlyCanePart(const ALO* part, const SLY* sly)
{
    return sly && (FLoInParentChain(part, sly->plo19A0) || FLoInParentChain(part, sly->plo19A4) ||
                   FLoInParentChain(part, sly->plo19A8));
}

glm::mat4 RigidBasis(const glm::mat4& matrix)
{
    const glm::vec3 x = glm::normalize(glm::vec3(matrix[0]));
    const glm::vec3 z = glm::normalize(glm::cross(x, glm::vec3(matrix[1])));
    return {glm::vec4(x, 0), glm::vec4(glm::cross(z, x), 0), glm::vec4(z, 0), matrix[3]};
}

const glm::mat4& ChassisFrame(LO* vehicle)
{
    return PxfObj(static_cast<ALO*>(vehicle))->matWorld;
}

float ClipSpeed(const ASEG& clip)
{
    return std::clamp(clip.svt, .1f, 4.0f);
}

float TransitionSpeed(const ASEG& clip)
{
    return ClipSpeed(clip) * .8f * (&clip == s_driver.exit ? s_driver.exitPace : 1.f);
}

float Ease(float u)
{
    u = std::clamp(u, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

glm::vec3 PathThroughDoor(glm::vec3 start, glm::vec3 doorway, glm::vec3 end, float u)
{
    const float top = std::max(start.z, end.z) + std::clamp(glm::distance(start, end) * .15f, 8.0f, 25.0f);
    auto outside = glm::mix(start, doorway, .82f);
    auto inside = glm::mix(doorway, end, .62f);
    outside.z = inside.z = top;
    const float v = 1.0f - u;
    return v * v * v * start + 3.0f * v * v * u * outside + 3.0f * v * u * u * inside + u * u * u * end;
}

glm::mat4 BlendOrientation(const glm::mat4& from, const glm::mat4& to, float blend)
{
    const auto a = glm::quat_cast(glm::mat3(from));
    const auto b = glm::quat_cast(glm::mat3(to));
    return glm::mat4_cast(glm::normalize(glm::slerp(a, b, blend)));
}

// Blend local axes on the short arc and keep the authored scale. Never
// interpolate a transform through zero scale (some clips hide attachments).
glm::mat4 BlendJoint(const glm::mat4& a, const glm::mat4& b, float weight)
{
    if (weight >= 1.f) return b;
    if (weight <= 0.f) return a;
    if (!(glm::determinant(glm::mat3(a)) > .00001f && glm::determinant(glm::mat3(b)) > .00001f)) return b;
    auto result = BlendOrientation(RigidBasis(a), RigidBasis(b), weight);
    for (int i = 0; i < 3; ++i)
        result[i] *= glm::mix(glm::length(glm::vec3(a[i])), glm::length(glm::vec3(b[i])), weight);
    result[3] = glm::mix(a[3], b[3], weight);
    return result;
}

// Clip controllers snap to their first key. Keep the last sampled local pose
// across reach, sit, stand and locomotion, even if a transition is interrupted.
// Neither physics transforms nor the moving car are delayed by this blend.
bool TracePose()
{
    static const bool enabled = std::getenv("SLY3_VEHICLE_POSE_TRACE") != nullptr;
    return enabled;
}

#ifdef SLY_RUNTIME_BEHAVIOR
struct HelmDraw
{
    const SW* world = nullptr;
    uint32_t serial = 0;
    const ALO* player = nullptr;
    const SLY* sly = nullptr;
};
HelmDraw s_helm;

void RotateHelmJoint(XF* joint, float angle, const glm::vec3& axis)
{
    const auto parent = glm::mat3(joint->pxfRef->matWorld);
    const auto rotate = glm::mat3_cast(glm::angleAxis(angle, axis));
    const auto offset = joint->mat[3];
    joint->mat = glm::mat4(glm::inverse(parent) * rotate * parent) * joint->mat;
    joint->mat[3] = offset;
}

// Only the displayed bones and equipment need the offset. Leave the STEP
// root on its native floor or ship attachment, including on pitched ground.
void PlaceAttachedBones(ALO* part, ALO* actor, const glm::mat4& delta)
{
    for (const auto& xf : part->axf)
    {
        if (part == actor && (!xf->pxfRef || xf.get() == PxfPos(actor) ||
            xf.get() == PxfRot(actor) || xf.get() == PxfObj(actor))) continue;
        xf->matWorld = delta * xf->matWorld;
    }
    for (LO* child : part->aploChild)
        if (auto* object = dynamic_cast<ALO*>(child)) PlaceAttachedBones(object, actor, delta);
}

// The ship owns input at the helm. Run after STEP and the animation update,
// before the draw snapshots, so wave roll and collision cannot displace the
// rider from the moving wheel. The trial releases this attachment on deck.
void UpdateTrialHelmsman(SW* world)
{
    s_helm = {};
    if (!world || !FModTestWorld(world)) return;
    auto* ship = PloPoCurrent(world);
    float pos[3]{}, forward[3]{};
    if (!FShip3(ship) || !GetShipHelm3(ship, pos, forward)) return;
    ACTOR* skipper = PactorFromLo(PloShipOwner3(ship));
    ALO* actor = skipper ? skipper->palo : nullptr;
    ALO* wheel = actor ? actor->paloParent : nullptr;
    if (!wheel || wheel->oid != 44234 || !PxfObj(wheel) || !FLoInParentChain(wheel, ship) ||
        !actor->fInWorld || actor->fRemoved || !PxfObj(actor)) return;
    s_helm = {world, world->serial, actor, PslyFromLo(actor)};
    const auto frame = RigidBasis(PxfObj(wheel)->matWorld);
    SetStepPos(skipper, glm::vec3(pos[0], pos[1], pos[2]));
    SetAloRotation(actor, glm::mat3(frame));
    SetAloVelocityTo(actor, VelAloPos(static_cast<ALO*>(ship)));
    UpdateAloHierarchyWorlds(actor);
    const auto base = RigidBasis(PxfObj(actor)->matWorld);
    // Murray's authored 6428 already grips both handles. Bentley's root is
    // at his seat. Sly needs room for the forward lean from clip 217.
    auto offset = s_helm.sly ? glm::vec3(-35, 0, 24) :
        actor->oid == slyforge::crew::bentley ? glm::vec3(52, 0, 39) : glm::vec3(3, 0, 68);
    XF* pelvis = nullptr;
    glm::mat4 pelvisRest(1);
    if (s_helm.sly)
        for (auto& xf : actor->axf)
            if (xf->kind == 6 && xf->tag == 0x159 && xf->pxfRef)
            {
                pelvis = xf.get();
                pelvisRest = pelvis->mat;
                RotateHelmJoint(pelvis, glm::radians(-35.f), glm::vec3(base[1]));
                UpdateXfWorlds(actor);
                break;
            }

    // During the clip's approach the shoulders sit further aft. Shift
    // the hips forward just enough to reach, keeping both boots planted.
    if (s_helm.sly)
        for (const auto& pair : actor->apair)
        {
            if (!pair.apxf[0] || !pair.apxf[1]) continue;
            const int tag = pair.apxf[0]->tag;
            if (tag != 0x24 && tag != 0x25) continue;
            const auto shoulder = glm::transpose(glm::mat3(base)) * glm::vec3(pair.apxf[1]->matWorld[3] - base[3]);
            const float across = (tag == 0x25 ? 36.f : -36.f) - shoulder.y;
            const float height = 101.f - offset.z - shoulder.z;
            const float reach = pair.sUpper + pair.sLower - .5f;
            const float along = std::sqrt(std::max(0.f, reach * reach - across * across - height * height));
            offset.x = std::max(offset.x, std::min(-7.f, 63.f - shoulder.x - along));
        }

    struct LimbPose
    {
        XF* position;
        ALOPAIR* limb;
        glm::mat4 target, upper, lower;
        float weight;
    };
    std::array<LimbPose, 4> saved{};
    size_t count = 0;
    for (auto& pair : actor->apair)
    {
        auto* target = pair.apxf[0];
        auto* upper = pair.apxf[1];
        auto* lower = pair.apxf[2];
        if (!target || !target->pxfRef || !upper || !lower || !pair.apxf[3] ||
            !(pair.sUpper > .2f && pair.sLower > .2f) || count == saved.size()) continue;
        const int tag = target->tag;
        const bool foot = tag == 0x2a || tag == 0x2b;
        if (!(tag == 0x24 || tag == 0x25 || (foot && s_helm.sly))) continue;
        const float side = (tag == 0x25 || tag == 0x2b) ? 1.f : -1.f;
        // Mesh 7667 in marker 44234 space. Rim radius 45 cm, hub height
        // 74 cm, near face at x=63 cm. Feet use the ankle, arms the palm.
        const auto contact = foot ? glm::vec3(-11 + side * 7, side * 18, 1) :
            s_helm.sly ? glm::vec3(63, side * 36, 101) : glm::vec3(61, side * 33, 104);
        const auto desired = glm::vec3(base * glm::vec4(contact - offset, 1));
        const auto current = glm::vec3(target->matWorld * glm::vec4(foot ? glm::vec3(0) : pair.vecA0, 1));
        auto* position = target;
        while (position->pxfRef && position->kind != 1) position = position->pxfRef;
        if (!position->pxfRef || position->tag != target->tag) position = target;
        saved[count++] = {position, &pair, position->mat, upper->mat, lower->mat, pair.gWeight};
        position->mat[3] += glm::vec4(glm::inverse(glm::mat3(position->pxfRef->matWorld)) * (desired - current), 0);
        UpdateXfWorlds(actor);
        SolveAloPair(actor, &pair);
        UpdateXfWorlds(actor);
        const auto tip = glm::vec3(pair.apxf[3]->matWorld * glm::vec4(pair.vecB0, 1));
        if (TracePose() && !foot)
            std::printf("helm grip actor=%d hand=%d gap=%.2f cm\n", actor->oid, tag, glm::distance(tip, desired));
        if (!upper->pxfRef || !s_helm.sly) continue;
        // Turn about the solved chain so knees point forward and elbows
        // bend outward and down, preserving the palm or ankle contact.
        const auto axis = glm::normalize(tip - glm::vec3(upper->matWorld[3]));
        const auto pole = glm::mat3(base) * (foot ? glm::vec3(1, .17f * side, 0) : glm::vec3(0, .45f * side, -1));
        const auto bend = glm::vec3(lower->matWorld[3] - upper->matWorld[3]);
        const float angle = std::atan2(glm::dot(axis, glm::cross(bend, pole)),
            glm::dot(bend, pole) - glm::dot(bend, axis) * glm::dot(pole, axis));
        if (std::isfinite(angle)) RotateHelmJoint(upper, angle, axis);
    }
    UpdateAloHierarchyWorlds(actor);
    for (size_t i = 0; i < count; ++i)
    {
        const auto& item = saved[i];
        item.position->mat = item.target;
        item.limb->apxf[1]->mat = item.upper;
        item.limb->apxf[2]->mat = item.lower;
        item.limb->gWeight = item.weight;
    }
    if (pelvis) pelvis->mat = pelvisRest;
    PlaceAttachedBones(actor, actor, glm::translate(frame, offset) * glm::inverse(base));
}
#endif


struct PoseTransition
{
    const SW* world = nullptr;
    uint32_t serial = 0;
    ALO* player = nullptr;
    float elapsed = 0;
    float duration = 0;
    bool returning = false;
    struct Joint
    {
        glm::mat4 last, saved;
    };
    std::vector<Joint> joints;

    bool Matches(const SW* sw, const LO* actor) const
    {
        return sw && sw == world && sw->serial == serial && player && player == actor
            && player->axf.size() == joints.size();
    }

    void Start(const SW* sw, ALO* actor, float seconds, bool resume = false)
    {
        if (!Matches(sw, actor))
        {
            joints.clear();
            for (const auto& xf : actor->axf) joints.push_back({xf->mat, xf->mat});
            world = sw;
            serial = sw->serial;
            player = actor;
        }
        elapsed = 0;
        duration = seconds;
        returning = resume;
    }

    void Sample(ALO* actor, bool planting = false)
    {
        if (actor != player || actor->axf.size() != joints.size()) return;
        // The destination is a live clip. Following the remaining fraction
        // from the last displayed pose avoids flipping arcs when a running
        // joint crosses 180 degrees relative to the original seated pose.
        const float previous = Ease(elapsed / duration);
        elapsed = std::min(duration, elapsed + std::max(0.f, g_clock.dt));
        const float u = Ease(elapsed / duration);
        const float advance = u >= 1.f ? 1.f : std::clamp((u - previous) / (1.f - previous), 0.f, 1.f);
        // A planted driver can start the handle clip on either running foot.
        // The live joint target can flip at the end of the crossfade as
        // the leg straightens. Continue along the short arc across frames
        // instead of spending the remaining rotation in that last frame.
        const float maxArc = glm::radians(std::min(45.f, 960.f * std::max(0.f, g_clock.dt)));
        float step = 0.f;
        size_t peak = 0;
        size_t count = 0;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            auto* xf = actor->axf[i].get();
            auto& j = joints[i];
            j.saved = xf->mat;
            if (xf->pxfRef && xf != PxfPos(actor) && xf != PxfRot(actor) && xf != PxfObj(actor))
            {
                xf->mat = BlendJoint(j.last, xf->mat, advance);
                if (planting && glm::determinant(glm::mat3(j.last)) > .00001f
                    && glm::determinant(glm::mat3(xf->mat)) > .00001f)
                {
                    const auto a = glm::quat_cast(glm::mat3(RigidBasis(j.last)));
                    const auto b = glm::quat_cast(glm::mat3(RigidBasis(xf->mat)));
                    const float cosine = glm::clamp(std::abs(glm::dot(a, b)), 0.f, 1.f);
                    if (cosine < std::cos(maxArc * .5f))
                    {
                        const auto target = xf->mat;
                        xf->mat = BlendJoint(j.last, target, maxArc / (2.f * std::acos(cosine)));
                        xf->mat[3] = target[3];
                    }
                }
                if (TracePose() && glm::determinant(glm::mat3(j.last)) > .00001f
                    && glm::determinant(glm::mat3(xf->mat)) > .00001f)
                {
                    const auto a = glm::quat_cast(glm::mat3(RigidBasis(j.last)));
                    const auto b = glm::quat_cast(glm::mat3(RigidBasis(xf->mat)));
                    const float degrees = glm::degrees(2.f * std::acos(std::min(std::abs(glm::dot(a, b)), 1.f)));
                    if (degrees > step) step = degrees, peak = i;
                    ++count;
                }
            }
            j.last = xf->mat;
        }
        if (TracePose()) std::printf("vehicle pose: actor=%d returning=%d joints=%zu weight=%.5f step=%.3f peak=%zu\n",
            actor->oid, int(returning), count, u, step, peak);
        UpdateAloHierarchyWorlds(actor);
    }

    void Restore(ALO* actor) const
    {
        if (actor == player && actor->axf.size() == joints.size())
            for (size_t i = 0; i < joints.size(); ++i) actor->axf[i]->mat = joints[i].saved;
    }
};
PoseTransition s_pose;

#ifdef SLY_RUNTIME_BEHAVIOR
// Share the reach between the torso and the arm. Turn about the support
// above the ankles only as far as necessary for the palm to meet the handle.
// The ordinary actor controller still owns the collision hull and floor.
glm::mat4 DoorLean(const glm::vec3& handle, float phase)
{
    auto* player = s_reach.player;
    const auto* arm = s_reach.rightArm;
    if (!player || !arm || !arm->apxf[1] || !PxfObj(player)) return glm::mat4(1.f);
    const auto* step = PstepFromLo(player);
    if (!step) return glm::mat4(1.f);
    const float weight = Ease(phase / .20f) * Ease((.74f - phase) / .16f);
    if (weight <= 0.f) return glm::mat4(1.f);
    const auto base = glm::vec3(PxfObj(player)->matWorld[3]);
    const auto pivot = base + glm::vec3(0, 0, step->vecBase.z * .65f);
    const auto a = glm::vec3(arm->apxf[1]->matWorld[3]) - pivot;
    const auto b = handle - pivot;
    const auto axis = glm::cross(a, b);
    const float radius = arm->sUpper + arm->sLower - 3.f;
    const float ab = glm::length(a) * glm::length(b);
    if (!(ab > 1.f && radius > 1.f && glm::length(axis) > .01f)) return glm::mat4(1.f);
    const float limit = (glm::dot(a, a) + glm::dot(b, b) - radius * radius) / (2.f * ab);
    const float angle = std::acos(glm::clamp(glm::dot(a, b) / ab, -1.f, 1.f))
        - std::acos(glm::clamp(limit, -1.f, 1.f));
    if (!(angle > 0.f)) return glm::mat4(1.f);
    const auto tilt = glm::mat4_cast(glm::angleAxis(weight * std::min(angle, glm::radians(27.f)), glm::normalize(axis)));
    const auto lean = glm::translate(glm::translate(glm::mat4(1.f), pivot) * tilt, -pivot);
    const auto inverse = glm::inverse(lean);
    // Keep the original ankle targets planted as weight moves onto the
    // forward leg. PoseTransition restores the animated locals after drawing.
    for (auto& pair : player->apair)
    {
        XF* anchor = pair.apxf[0];
        if (!anchor || !anchor->pxfRef || (anchor->tag != 0x2a && anchor->tag != 0x2b) ||
            !pair.apxf[1] || !pair.apxf[2] || !pair.apxf[3] || !(pair.sUpper > .2f && pair.sLower > .2f)) continue;
        auto* position = anchor;
        while (position->pxfRef && position->kind != 1) position = position->pxfRef;
        if (!position->pxfRef || position->tag != anchor->tag) position = anchor;
        if (position == PxfObj(player) || position == PxfPos(player) || position == PxfRot(player)) continue;
        const auto contact = anchor->matWorld * glm::vec4(pair.vecA0, 1.f);
        const auto delta = glm::vec3(inverse * contact - contact);
        const auto upper = pair.apxf[1]->mat;
        const auto lower = pair.apxf[2]->mat;
        const float twist = pair.gWeight;
        position->mat[3] += glm::vec4(glm::inverse(glm::mat3(position->pxfRef->matWorld)) * delta, 0);
        UpdateXfWorlds(player);
        SolveAloPair(player, &pair);
        // Fade in the ankle solve over the first few degrees of lean so
        // the authored knee pose survives a grazing reach.
        const float plant = Ease(weight * angle / glm::radians(4.f));
        pair.apxf[1]->mat = BlendJoint(upper, pair.apxf[1]->mat, plant);
        pair.apxf[2]->mat = BlendJoint(lower, pair.apxf[2]->mat, plant);
        pair.gWeight = twist;
    }
    UpdateAloHierarchyWorlds(player);
    return lean;
}
#endif

void ApplyDoorHandleReach(const glm::vec3& handle, float phase)
{
    auto& reach = s_reach;
    if (!reach.rightArm) return;
    auto& pair = *reach.rightArm;
    XF* target = pair.apxf[0];
    XF* handPosition = reach.handPosition;
    XF* upper = pair.apxf[1];
    XF* lower = pair.apxf[2];
    XF* end = pair.apxf[3];
    const float weight = reach.staged ? Ease(phase / .20f) * Ease((.74f - phase) / .16f)
                                     : Ease(phase / .35f) * Ease((1.0f - phase) / .23f);
    if (weight <= 0.0f) return;
    const glm::vec3 hand = glm::vec3(end->matWorld * glm::vec4(pair.vecB0, 1));
    const glm::vec3 shoulder = glm::vec3(upper->matWorld[3]);
    const glm::vec3 delta = glm::mix(hand, handle, weight) - shoulder;
    const float length = glm::length(delta);
    if (!std::isfinite(length) || length < .01f) return;
    const float maxLength = pair.sUpper + pair.sLower - .1f;
    const float minLength = std::abs(pair.sUpper - pair.sLower) + .1f;
    const glm::vec3 contact = shoulder + delta * (std::clamp(length, minLength, maxLength) / length);
    const glm::mat4 handLocal = handPosition->mat;
    const glm::mat4 upperLocal = upper->mat;
    const glm::mat4 lowerLocal = lower->mat;
    const float twist = pair.gWeight;
    const glm::vec3 offset = contact - glm::vec3(target->matWorld * glm::vec4(pair.vecA0, 1));
    const glm::vec3 parentOffset = handPosition->pxfRef
        ? glm::vec3(glm::inverse(handPosition->pxfRef->matWorld) * glm::vec4(offset, 0)) : offset;
    handPosition->mat[3] += glm::vec4(parentOffset, 0);
    UpdateAloHierarchyWorlds(reach.player);
    SolveAloPair(reach.player, &pair);
    upper->mat = BlendJoint(upperLocal, upper->mat, weight);
    lower->mat = BlendJoint(lowerLocal, lower->mat, weight);
    UpdateAloHierarchyWorlds(reach.player);
    if (reach.staged && TracePose() && weight > .99f)
    {
        const auto tip = glm::vec3(end->matWorld * glm::vec4(pair.vecB0, 1));
        std::printf("vehicle grip: phase %.3f distance %.2f cm\n", phase, glm::distance(tip, handle));
    }
    if (!reach.loggedContact && phase >= .45f)
    {
        const auto tip = glm::vec3(end->matWorld * glm::vec4(pair.vecB0, 1));
        std::printf("vehicle driver: handle reach gap %.1f cm (arm limit %.1f cm)\n", glm::distance(tip, handle), maxLength);
        reach.loggedContact = true;
    }
    // Keep only the rendered pose, letting the regular player update retain its original controllers and locals.
    handPosition->mat = handLocal;
    upper->mat = upperLocal;
    lower->mat = lowerLocal;
    pair.gWeight = twist;
}

void ApplyVisualClip(ASEG* clip, ALO* actor, ASEGA** playing)
{
    const MuteClipEvents muted;
    ApplyAsegCur(clip, actor, 0.0f, 0.0f, 0x24, playing);
    SetAsegaPriority(*playing, 1000);
    SnapAsegaXfs(*playing, true);
}

void ApplySeatContacts(const glm::mat4& seat, const glm::mat4& place, float footWeight, float gripWeight,
                       float brace)
{
    struct SavedLimb
    {
        std::array<glm::mat4, 3> local;
        float twist;
        bool applied = false;
    };
    std::array<SavedLimb, kSeatContacts.size()> original{};
    const glm::mat4 inverse = glm::inverse(place);
    std::array<glm::vec4, kSeatContacts.size()> destinations{};
    for (size_t i = 0; i < kSeatContacts.size(); ++i)
    {
        const auto& contact = kSeatContacts[i];
        if (brace > 0 && s_driver.limbs[i])
        {
            // Stagger the legs and lead with open arms. The stand-up clip
            // leaves the separate IK effectors in their seated locations.
            // Bring them into reach before transferring the actual joints.
            constexpr std::array<glm::vec3, 4> stance{{
                {15, 17, -70}, {-14, -17, -65}, {52, 33, 39}, {45, -35, 29}
            }};
            destinations[i] = PxfObj(s_driver.player)->matWorld * glm::vec4(stance[i], 1);
            continue;
        }
        const bool foot = contact.footOffset.w != 0.0f;
        const float weight = foot ? footWeight : gripWeight;
        if (!s_driver.limbs[i] || weight <= 0.0f) continue;
        glm::mat4 mount(1.0f);
        if (FModVehicleMountTransform(s_driver.source, s_driver.car, contact.mount, mount))
            destinations[i] = inverse * mount[3];
        else if (foot)
            destinations[i] = inverse * seat * contact.footOffset;
    }

    // Clip 6486 twists the torso toward the seat's neighbour. Square the shoulders with the wheel.
    const bool steeringPose = gripWeight > 0 && destinations[2].w != 0.0f && destinations[3].w != 0.0f;
    auto* chest = steeringPose ? s_driver.chest : nullptr;
    auto* head = steeringPose ? s_driver.head : nullptr;
    glm::mat4 chestLocal(1.0f), headLocal(1.0f);
    bool applied = false;
    if (chest && chest->pxfRef)
    {
        chestLocal = chest->mat;
        const auto across = glm::normalize(glm::vec3((inverse * seat)[1]));
        const auto* left = s_driver.limbs[2]->apxf[1];
        const auto* right = s_driver.limbs[3]->apxf[1];
        const auto shoulders = glm::vec3(left->matWorld[3] - right->matWorld[3]);
        const auto axis = glm::cross(shoulders, across);
        const float span = glm::length(axis);
        const auto upright = span > .001f
            ? glm::angleAxis(gripWeight * std::atan2(span, glm::dot(shoulders, across)), axis / span)
            : glm::quat(1, 0, 0, 0);
        const auto lean = glm::angleAxis(gripWeight * glm::radians(8.0f), across);
        const auto parent = glm::mat3(chest->pxfRef->matWorld);
        const glm::mat3 rotation = glm::inverse(parent) * glm::mat3_cast(lean * upright) * parent;
        chest->mat = glm::mat4(rotation) * chestLocal;
        chest->mat[3] = chestLocal[3];
        applied = true;
    }
    if (head && head->pxfRef)
    {
        // Resolve the new torso before expressing the road look in neck space.
        if (applied) UpdateAloHierarchyWorlds(s_driver.player);
        headLocal = head->mat;
        const auto roadLook = glm::mat3_cast(glm::angleAxis(glm::radians(-8.0f), glm::vec3(0, 1, 0)));
        const auto neutral = glm::inverse(glm::mat3(RigidBasis(head->pxfRef->matWorld)))
            * glm::mat3(RigidBasis(PxfObj(s_driver.player)->matWorld)) * roadLook * s_driver.headRest;
        auto road = glm::mat4(neutral);
        for (int i = 0; i < 3; ++i) road[i] *= glm::length(glm::vec3(headLocal[i]));
        head->mat = BlendJoint(headLocal, road, gripWeight);
        head->mat[3] = headLocal[3];
        applied = true;
    }
    if (applied) UpdateAloHierarchyWorlds(s_driver.player);

    for (size_t i = 0; i < kSeatContacts.size(); ++i)
    {
        if (destinations[i].w == 0.0f) continue;
        const auto& contact = kSeatContacts[i];
        const bool foot = contact.footOffset.w != 0.0f;
        const float weight = brace > 0 ? brace : (foot ? footWeight : gripWeight);
        auto* limb = s_driver.limbs[i];
        XF* target = limb->apxf[0];
        XF* upper = limb->apxf[1];
        XF* lower = limb->apxf[2];
        const auto origin = glm::vec3(target->matWorld[3]);
        const auto tipOffset = glm::vec3(target->matWorld * glm::vec4(limb->vecA0, 0));
        const auto current = foot || brace > 0 ? origin + tipOffset : glm::vec3(limb->apxf[3]->matWorld * glm::vec4(limb->vecB0, 1));
        const auto desired = glm::vec3(destinations[i]);
        const auto requested = glm::mix(current, foot ? desired + tipOffset : desired, weight);
        const auto joint = glm::vec3(upper->matWorld[3]);
        const auto delta = requested - joint;
        const float distance = glm::length(delta);
        if (!std::isfinite(distance) || distance < .01f) continue;
        const float limit = limb->sUpper + limb->sLower - .1f;
        const float minimum = std::abs(limb->sUpper - limb->sLower) + .1f;
        const auto position = joint + (std::clamp(distance, minimum, limit) / distance) * delta;
        const auto localMove = glm::inverse(glm::mat3(target->pxfRef->matWorld)) * (position - origin - tipOffset);
        original[i] = {{target->mat, upper->mat, lower->mat}, limb->gWeight, true};
        applied = true;
        target->mat[3] += glm::vec4(localMove, 0);
        UpdateAloHierarchyWorlds(s_driver.player);
        SolveAloPair(s_driver.player, limb);
        // Solving even a tiny displacement resets the chain to its rest
        // twist. Fade that twist too as a hand or foot makes/breaks contact.
        upper->mat = BlendJoint(original[i].local[1], upper->mat, weight);
        lower->mat = BlendJoint(original[i].local[2], lower->mat, weight);
    }
    if (!applied) return;
    UpdateAloHierarchyWorlds(s_driver.player);
    for (size_t i = 0; i < kSeatContacts.size(); ++i)
    {
        auto* limb = s_driver.limbs[i];
        if (!original[i].applied) continue;
        const bool settled = s_pose.elapsed >= s_pose.duration;
        if ((!s_driver.loggedContacts || (settled && !s_driver.loggedSettled)) && footWeight >= 1.f && gripWeight >= 1.f)
        {
            const auto& contact = kSeatContacts[i];
            const auto reached = contact.footOffset.w != 0.0f ? limb->apxf[0]->matWorld[3]
                : limb->apxf[3]->matWorld * glm::vec4(limb->vecB0, 1);
            std::printf("vehicle driver: %s%s contact gap %.1f cm\n", settled ? "" : "transition ", contact.mount.data(),
                glm::distance(glm::vec3(reached), glm::vec3(destinations[i])));
        }
        for (size_t joint = 0; joint < original[i].local.size(); ++joint)
            limb->apxf[joint]->mat = original[i].local[joint];
        limb->gWeight = original[i].twist;
    }
    if (chest && chest->pxfRef) chest->mat = chestLocal;
    if (head && head->pxfRef) head->mat = headLocal;
    if (footWeight >= 1.0f && gripWeight >= 1.0f)
    {
        s_driver.loggedContacts = true;
        if (s_pose.elapsed >= s_pose.duration) s_driver.loggedSettled = true;
    }
}

void PlaySeatClip(ASEG* clip)
{
    s_pose.Start(s_driver.world, s_driver.player, clip == s_driver.sit ? .16f : .19f);
    ApplyVisualClip(clip, s_driver.player, &s_driver.playing);
    s_driver.time = 0.0f;
    std::printf("vehicle driver: actor=%d clip=%d duration=%.3f\n", s_driver.player->oid, clip->oid, PasegdOf(clip)->tMax);
}
}

float BeginModVehicleDoorReach(SW* world, const ModVehicleSpawnSource& source, LO* vehicle, LO* player)
{
    if (!world || !vehicle || !player || !player->fInWorld) return 0.0f;
    ACTOR* actor = PactorFromLo(player);
    if (!actor) return 0.0f;
    StopModVehicleDoorReach(world);
    if (actor->nF04 >= 0) SetBinocState(actor, -1);
    auto* clip = actor->inter.paseg320;
    const auto* sly = dynamic_cast<const SLY*>(actor);
    if (!FCompatiblePose(actor->palo, clip, 1))
    {
        clip = sly ? sly->reach.apaseg[0] : nullptr;
        if (!FCompatiblePose(actor->palo, clip, 1)) return 0.0f;
    }
    glm::mat4 handle(1.0f);
    const glm::vec3 target = FModVehicleMountTransform(source, vehicle, "driver_handle", handle)
        ? glm::vec3(handle[3]) : PosAloCenter(static_cast<ALO*>(vehicle));
    const glm::vec3 facing = target - PosAloCenter(actor->palo);
    if (glm::length(glm::vec2(facing)) > 1.0f)
    {
#ifdef SLY_RUNTIME_BEHAVIOR
        // A full-size door can be right beside the actor. Snapping the
        // entire collision hull round here pushes the feet off the road.
        glm::mat4 approach(1.f);
        s_reach.staged = sly && FModVehicleMountTransform(source, vehicle, "driver_approach", approach);
        if (s_reach.staged)
            s_reach.facing = glm::mat4_cast(glm::angleAxis(std::atan2(facing.y,facing.x), glm::vec3(0,0,1)));
        else
#endif
        {
            SetStepPhysHeadingToward(actor->palo, facing);
            SetStepRotation(actor, StepPhysOf(actor->palo).matHeading);
        }
    }
    s_reach.world = world;
    s_reach.serial = world->serial;
    s_reach.player = actor->palo;
    s_reach.car = vehicle;
    s_reach.source = source;
    if (sly)
    {
        for (auto& pair : actor->palo->apair)
            if (sly->pxfHandPos && pair.apxf[1] == sly->pxfArm && pair.apxf[0] && pair.apxf[2] && pair.apxf[3] &&
                pair.sUpper > .2f && pair.sLower > .2f && std::isfinite(pair.sUpper + pair.sLower))
            {
                s_reach.rightArm = &pair;
                s_reach.handPosition = sly->pxfHandPos;
                break;
            }
        for (const auto& owner : world->aploAll)
            if (const auto* part = dynamic_cast<const ALO*>(owner.get()); part && IsSlyCanePart(part, sly))
                s_reach.hidden.insert(part);
    }
    s_pose.Start(world, actor->palo, .15f);
    ApplyVisualClip(clip, actor->palo, &s_reach.playing);
    const float duration = PasegdOf(clip)->tMax / ClipSpeed(*clip);
    std::printf("vehicle driver: actor=%d door-use clip=%d duration=%.3f\n", player->oid, clip->oid, duration);
    return duration;
}

void StopModVehicleDoorReach(SW* world)
{
    if (s_reach.playing && world && world == s_reach.world && world->serial == s_reach.serial)
    {
        const MuteClipEvents muted;
        s_pose.Start(world, s_reach.player, .16f, true);
        RetractAsegaPp(&s_reach.playing);
    }
    s_reach = {};
}

bool BeginModVehicleDriver(SW* world, const ModVehicleSpawnSource& source, LO* vehicle, LO* player)
{
    if (!world || !vehicle || !player || (player->Cid() != CID_JT && player->Cid() != CID_MURRAY && player->Cid() != CID_BENTLEY))
        return false;
#ifdef SLY_RUNTIME_BEHAVIOR
    occupant::Clear();
#endif
    StopModVehicleDriver(world);
    auto* actor = static_cast<ALO*>(player);
    glm::mat4 seat(1.0f);
    if (!PxfObj(actor) || !FModVehicleMountTransform(source, vehicle, "driver_seat", seat)) return false;
    auto* machine = dynamic_cast<SM*>(PloFindSwChild(actor, kSeatMachine));
    if (!machine || !FLoInParentChain(machine, actor)) return false;
    ASEG* entry = FindSeatClip(actor, machine, kSitDown);
    ASEG* seated = FindSeatClip(actor, machine, kSeated);
    ASEG* exit = FindSeatClip(actor, machine, kStandUp);
    if (!FCompatiblePose(actor, seated)) return false;
    s_driver.world = world;
    s_driver.serial = world->serial;
    s_driver.source = source;
    s_driver.car = vehicle;
    s_driver.player = actor;
    s_driver.enter = FCompatiblePose(actor, entry) ? entry : nullptr;
    s_driver.entering = s_driver.enter != nullptr;
    s_driver.sit = seated;
    s_driver.exit = FCompatiblePose(actor, exit) ? exit : nullptr;
    s_driver.approach = glm::inverse(RigidBasis(ChassisFrame(vehicle))) * RigidBasis(PxfObj(actor)->matWorld);
    const auto* sly = dynamic_cast<const SLY*>(PactorFromLo(player));
    if (sly)
    {
        for (const auto& joint : actor->axf)
        {
            if (joint->kind != 6) continue;
            if (joint->tag == 0x1e95) s_driver.chest = joint.get();
            if (joint->tag == 0x2f && sly->pctrlLook) s_driver.head = joint.get();
        }
        s_driver.headRest = sly->mat1150;
        for (auto& pair : actor->apair)
        {
            auto* target = pair.apxf[0];
            if (!target || target->kind != 12 || !target->pxfRef || !pair.apxf[1] || !pair.apxf[2] || !pair.apxf[3] ||
                pair.sUpper <= .2f || pair.sLower <= .2f || !std::isfinite(pair.sUpper + pair.sLower)) continue;
            for (size_t i = 0; i < kSeatContacts.size(); ++i)
                if (target->tag == kSeatContacts[i].transformTag) s_driver.limbs[i] = &pair;
        }
    }
    // A linked preview has no authored seat. Keep the driver's normal
    // movement and exit timing, and hide its hierarchy only while mounted.
    // StopModVehicleDriver clears these overrides when control returns.
#ifdef SLY_RUNTIME_BEHAVIOR
    const bool hideDriver = slyforge::requestedGroundPreview && source.addon;
#else
    constexpr bool hideDriver = false;
#endif
    for (const auto& owner : world->aploAll)
    {
        auto* part = dynamic_cast<ALO*>(owner.get());
        if (!part || !FLoInParentChain(part, actor)) continue;
        s_driver.objects.push_back(part);
        if (hideDriver || IsSlyCanePart(part, sly))
            s_driver.hidden.insert(part);
        else if (part->pglobset && (part == actor || part->fInWorld))
            s_driver.drawn.insert(part);
        for (const auto& joint : part->axf)
            s_driver.original.emplace_back(joint.get(), joint->mat);
    }
    std::printf("vehicle driver: matched actor=%d class=0x%x enter=%d seated=%d exit=%d render parts=%zu\n",
        actor->oid, int(actor->Cid()), s_driver.enter ? s_driver.enter->oid : -1,
        seated->oid, s_driver.exit ? s_driver.exit->oid : -1, s_driver.drawn.size());
    return true;
}

float ModVehicleDoorLeadIn(const SW* world, float openingSeconds)
{
    if (!world || world != s_driver.world || world->serial != s_driver.serial || !s_driver.exit || !s_driver.placed)
        return openingSeconds;
    // Let the driver release the controls as the door opens. By the time
    // the body crosses the sill the door has reached its authored swing.
    // Sample pace once so coasting never moves the end of the animation.
    const float speed = glm::length(glm::vec2(VelAloPos(static_cast<ALO*>(s_driver.car))));
    s_driver.exitPace = std::isfinite(speed) ? 1.f + .5f * Ease(speed / 900.f) : 1.f;
    const float standSeconds = PasegdOf(s_driver.exit)->tMax / TransitionSpeed(*s_driver.exit);
    return openingSeconds - .5f * std::min(openingSeconds, standSeconds);
}

float BeginModVehicleDriverExit(SW* world, const glm::vec3& outsideActorCenter)
{
    if (!world || world != s_driver.world || world->serial != s_driver.serial || !s_driver.exit || !s_driver.placed)
        return 0.0f;
    s_driver.outside = outsideActorCenter;
    // Applying a clip rebuilds the actor at its off-world origin. Do this
    // together with the post-physics placement so no intermediate observer
    // ever sees the driver snap back to the original boarding position.
    s_driver.exitPending = true;
    return PasegdOf(s_driver.exit)->tMax / TransitionSpeed(*s_driver.exit);
}

void CancelModVehicleDriverExit(SW* world)
{
    if (!world || world != s_driver.world || world->serial != s_driver.serial) return;
    s_driver.exitPending = false;
    if (!s_driver.playing || s_driver.playing->paseg != s_driver.exit) return;
    s_driver.exitHeading = {};
    if (s_driver.source.drive.ragdollExitKmh.value_or(0.f) <= 0.f)
    {
        PlaySeatClip(s_driver.sit);
        return;
    }
    // Applying a clip here exposes the actor's detached boarding origin for
    // one tick. Unwind in the moving car frame at the regular pose update.
    s_driver.withdrawing = true;
    s_driver.entering = true;
}

bool FModVehicleEntering(const SW* world, const LO* vehicle)
{
    return world && world == s_driver.world && world->serial == s_driver.serial
        && vehicle == s_driver.car && s_driver.entering;
}

#ifdef SLY_RUNTIME_BEHAVIOR
void ReleaseModVehicleDriver(SW* world, glm::vec3 landing, glm::vec2 travel, glm::vec2 carry)
{
    if (!world || world != s_driver.world || world->serial != s_driver.serial || !s_driver.placed ||
        !s_driver.exit || !s_driver.playing || s_driver.playing->paseg != s_driver.exit ||
        !occupant::ShouldFall(s_driver.source.drive.ragdollExitKmh.value_or(0.f), travel)) return;
    const glm::vec2 outward(landing - PosAloCenter(static_cast<ALO*>(s_driver.car)));
    occupant::Release(world, s_driver.player, s_driver.limbs, landing - s_driver.lastPosition,
                      travel, outward, carry);
}
#endif

void UpdateModVehicleDriver(SW* world)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    UpdateTrialHelmsman(world);
    // A native script can take over the same actor without changing worlds.
    // Drop both pose layers together. Opening the pause menu is not a takeover.
    if (occupant::Player(world) && (FCutsceneActive() || FDanceActive() ||
        g_transition.fPending || FPlayerSeatPaused3(0)))
    {
        occupant::Clear();
        if (s_pose.returning) s_pose = {};
    }
#endif
    if (s_pose.returning)
    {
        if (world && s_pose.Matches(world, PloPoCurrent(world)) && s_pose.player->fInWorld)
        {
            s_pose.Sample(s_pose.player);
            s_pose.Restore(s_pose.player);
        }
        else s_pose = {};
        if (s_pose.elapsed >= s_pose.duration) s_pose = {};
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    // Let the original return clip settle underneath the physical pose.
    // A cutscene or an early interruption can then resume it without a jump.
    if (occupant::Draw(world)) return;
#endif
    if (s_reach.playing && world && world == s_reach.world && world->serial == s_reach.serial)
    {
        if (PloPoCurrent(world) != s_reach.player || !s_reach.player->fInWorld || FAsegaRetracted(s_reach.playing))
            StopModVehicleDoorReach(world);
        else
        {
            const auto* clip = s_reach.playing->paseg;
            const float length = PasegdOf(s_reach.playing->paseg)->tMax;
            s_reach.time = std::min(length, s_reach.time + std::max(g_clock.dt, 0.0f) * ClipSpeed(*clip));
            SetAsegaTime(s_reach.playing, 0, s_reach.time, 0.0f);
            s_pose.Sample(s_reach.player, s_reach.staged);
            glm::mat4 handle(1.0f);
            if (s_reach.car->fInWorld && FModVehicleDoorMountTransform(s_reach.source, s_reach.car,
                "driver_handle", "left_door_hinge", handle))
            {
                const float phase = s_reach.time / length;
#ifdef SLY_RUNTIME_BEHAVIOR
                if (s_reach.staged)
                {
                    // Solve in the actor frame. The visual pivot follows the
                    // plant, then unwinds into the ordinary entry clip.
                    const auto root = RigidBasis(PxfObj(s_reach.player)->matWorld);
                    const float turn = Ease(phase / .22f) * Ease((1.f - phase) / .52f);
                    auto facing = BlendOrientation(root, s_reach.facing, turn);
                    facing[3] = root[3];
                    const auto turnFrame = facing * glm::inverse(root);
                    const auto delta = turnFrame * DoorLean(glm::vec3(glm::inverse(turnFrame) * handle[3]), phase);
                    ApplyDoorHandleReach(glm::vec3(glm::inverse(delta) * handle[3]), phase);
                    PlaceAttachedBones(s_reach.player, s_reach.player, delta);
                }
                else
#endif
                    ApplyDoorHandleReach(glm::vec3(handle[3]), phase);
            }
            s_pose.Restore(s_reach.player);
        }
    }
    if (!s_driver.player || !world || world != s_driver.world || world->serial != s_driver.serial) return;
    s_driver.placed = false;
    s_driver.entering = false;
    if (!s_driver.car->fInWorld || PloPoCurrent(world) != s_driver.car || s_driver.player->fInWorld) return;
    glm::mat4 seat(1.0f);
    if (!FModVehicleMountTransform(s_driver.source, s_driver.car, "driver_seat", seat)) return;
    auto* actor = s_driver.player;
    if (s_driver.exitPending)
    {
        s_driver.exitPending = false;
        PlaySeatClip(s_driver.exit);
    }
    else if (!s_driver.playing)
    {
        PlaySeatClip(s_driver.enter ? s_driver.enter : s_driver.sit);
        if (!s_driver.enter) PlayVehicleDoor(world, s_driver.car, "left_door_hinge", false);
    }
    else if (FAsegaRetracted(s_driver.playing)) PlaySeatClip(s_driver.sit);
    auto* clip = s_driver.playing->paseg;
    float duration = PasegdOf(clip)->tMax;
    if (s_driver.withdrawing)
        s_driver.time = std::max(0.f, s_driver.time - std::max(g_clock.dt, 0.f) * duration / .54f);
    else
        s_driver.time += std::max(g_clock.dt, 0.0f) * (clip == s_driver.sit ? ClipSpeed(*clip) : TransitionSpeed(*clip));
    if ((clip == s_driver.enter && s_driver.time >= duration) ||
        (s_driver.withdrawing && (s_driver.time <= 0.f || clip != s_driver.exit)))
    {
        s_driver.withdrawing = false;
        s_driver.brace = 0;
        s_driver.exitHeading = {};
        PlaySeatClip(s_driver.sit);
        PlayVehicleDoor(world, s_driver.car, "left_door_hinge", false);
        clip = s_driver.sit;
        duration = PasegdOf(clip)->tMax;
    }
    if (clip == s_driver.sit && s_driver.time >= duration) s_pose.Start(world, actor, .10f);
    s_driver.time = clip == s_driver.sit ? std::fmod(s_driver.time, duration) : std::min(s_driver.time, duration);
    SetAsegaTime(s_driver.playing, 0, s_driver.time, 0.0f);
    s_pose.Sample(actor);
    glm::mat4 target = RigidBasis(seat);
    if (clip != s_driver.sit)
    {
        const float blend = Ease(s_driver.time / duration);
        glm::mat4 doorway(1.0f);
        const bool hasDoorway = FModVehicleMountTransform(s_driver.source, s_driver.car, "driver_entry", doorway);
        const glm::vec3 seatPosition(seat[3]);
        if (clip == s_driver.enter)
        {
            const auto approach = RigidBasis(ChassisFrame(s_driver.car)) * s_driver.approach;
            const glm::vec3 start(approach[3]);
            target = BlendOrientation(approach, target, blend);
            target[3] = glm::vec4(hasDoorway ? PathThroughDoor(start, doorway[3], seatPosition, blend)
                : glm::mix(start, seatPosition, blend), 1);
        }
        else
        {
            // Physics has advanced since the button press. Follow the actual
            // door and terrain through turns, braking and suspension travel.
            glm::vec3 landing;
            if (s_driver.withdrawing)
                s_driver.outside = glm::vec3(target * glm::vec4(s_driver.localLanding, 1));
            else
            {
                if (FModVehicleExitPosition(world, s_driver.car, landing)) s_driver.outside = landing;
                s_driver.localLanding = glm::vec3(glm::inverse(target) * glm::vec4(s_driver.outside, 1));
            }
            const glm::vec3 direction = s_driver.outside - seatPosition;
            glm::vec3 heading(direction.x, direction.y, 0);
            if (glm::length(heading) > 1.0f)
            {
                heading = glm::normalize(heading);
                // Turn into the run as the feet land. In reverse this also
                // follows the car's actual direction instead of its nose.
                const glm::vec2 travel(VelAloPos(static_cast<ALO*>(s_driver.car)));
                const float speed = glm::length(travel);
                if (std::isfinite(speed) && speed > 1.f)
                {
                    const float follow = Ease(speed / 450.f) * Ease((blend - .35f) / .65f);
                    const glm::vec3 run = heading * .35f + glm::vec3(travel / speed, 0);
                    const glm::vec3 next = glm::mix(heading, run, follow);
                    if (glm::length(next) > .01f) heading = glm::normalize(next);
                }
                const glm::vec3 up(0, 0, 1);
                const glm::mat4 facing(glm::vec4(heading, 0), glm::vec4(glm::cross(up, heading), 0),
                    glm::vec4(up, 0), glm::vec4(s_driver.outside, 1));
                target = BlendOrientation(target, facing, blend);
                s_driver.exitHeading = heading;
            }
            target[3] = glm::vec4(hasDoorway ? PathThroughDoor(s_driver.outside, doorway[3], seatPosition, 1.0f - blend)
                : glm::mix(seatPosition, s_driver.outside, blend), 1);
        }
    }
    // Apply placement to the draw matrices only, retaining the native character's size and off-world physics state.
    const glm::mat4 place = target * glm::inverse(RigidBasis(PxfObj(actor)->matWorld));
    const float phase = s_driver.time / duration;
    const float footContact = clip == s_driver.sit ? 1.0f : clip == s_driver.enter ? Ease((phase - .45f) / .55f)
        : Ease(1.0f - phase / .52f);
    // Let the hands leave the wheel before bracing. Preserve legacy clip timing
    // for cars that have not opted into a physical dismount.
    const bool articulated = s_driver.source.drive.ragdollExitKmh.value_or(0.f) > 0.f;
    const float gripTime = articulated ? .33f : .25f;
    const float gripContact = clip == s_driver.sit ? 1.0f : clip == s_driver.enter ? Ease((phase - (1.f - gripTime)) / gripTime)
        : Ease(1.0f - phase / (articulated ? .40f : .24f));
#ifdef SLY_RUNTIME_BEHAVIOR
    // Cross the sill with the stock animation. Only a fast exit calls for
    // bracing. Fade it out if the car slows down before the feet touch.
    if (articulated && clip == s_driver.exit && (phase > .52f || s_driver.brace > 0.f))
    {
        const float speed = glm::length(glm::vec2(VelAloPos(static_cast<ALO*>(s_driver.car)))) * .036f;
        const float want = Ease((phase - .52f) / .40f) * Ease((speed - *s_driver.source.drive.ragdollExitKmh + 3.f) / 3.f);
        const float step = std::max(0.f, g_clock.dt) * 7.f;
        s_driver.brace += std::clamp(want - s_driver.brace, -step, step);
    }
#endif
    ApplySeatContacts(seat, place, footContact, gripContact, s_driver.brace);
    if (TracePose() && s_driver.head && s_driver.limbs[2] && s_driver.limbs[3])
    {
        const glm::mat4 body = glm::inverse(RigidBasis(PxfObj(actor)->matWorld));
        const auto palm = [&](const ALOPAIR& arm) {
            return glm::vec3(body * (arm.apxf[3]->matWorld * glm::vec4(arm.vecB0, 1)));
        };
        const std::array<glm::vec3, 5> points{
            glm::vec3(body * s_driver.head->matWorld[3]),
            glm::vec3(body * s_driver.limbs[2]->apxf[3]->matWorld[3]),
            glm::vec3(body * s_driver.limbs[3]->apxf[3]->matWorld[3]),
            palm(*s_driver.limbs[2]), palm(*s_driver.limbs[3])};
        if (s_driver.traced)
        {
            std::printf("vehicle pose contacts: head=%.3f left=%.3f right=%.3f\n",
                glm::distance(points[0], s_driver.previousContacts[0]),
                glm::distance(points[1], s_driver.previousContacts[1]),
                glm::distance(points[2], s_driver.previousContacts[2]));
            std::printf("vehicle pose palms: phase=%.3f weight=%.3f left=%.3f right=%.3f\n",
                phase, gripContact, glm::distance(points[3], s_driver.previousContacts[3]),
                glm::distance(points[4], s_driver.previousContacts[4]));
        }
        s_driver.previousContacts = points;
        s_driver.traced = true;
    }
    s_pose.Restore(actor);
    for (const ALO* part : s_driver.objects)
        for (const auto& joint : part->axf) joint->matWorld = place * joint->matWorld;
    s_driver.lastPosition = glm::vec3(target[3]);
    s_driver.entering = clip == s_driver.enter || s_driver.withdrawing;
    s_driver.placed = true;
}

void StopModVehicleDriver(SW* world)
{
    StopModVehicleDoorReach(world);
    if (!s_driver.player) return;
    if (world && world == s_driver.world && world->serial == s_driver.serial)
    {
        const MuteClipEvents muted;
        RetractAsegaPp(&s_driver.playing);
        ALO* actor = s_driver.player;
        if (actor->fInWorld && glm::length(s_driver.exitHeading) > .5f)
            s_pose.Start(world, actor, .20f, true);
        else s_pose = {};
        for (const auto& [joint, original] : s_driver.original)
            if (!actor->fInWorld || (joint != PxfPos(actor) && joint != PxfRot(actor) && joint != PxfObj(actor)))
                joint->mat = original;
        if (actor->fInWorld && glm::length(s_driver.exitHeading) > .5f)
            if (auto* step = PstepFromLo(actor))
            {
                SetStepPhysHeadingToward(actor, s_driver.exitHeading);
                SetStepRotation(step, StepPhysOf(actor).matHeading);
            }
        UpdateAloHierarchyWorlds(actor);
    }
    s_driver = {};
}

int NModVehicleDriverDrawOverride(const ALO* actor)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (auto* rider = occupant::Player(g_psw))
        if (IsSlyCanePart(actor, dynamic_cast<const SLY*>(PstepFromLo(rider)))) return 0;
    if (s_helm.player && s_helm.world == g_psw && s_helm.serial == g_psw->serial)
    {
        if (actor == s_helm.player) return 1;
        if (IsSlyCanePart(actor, s_helm.sly)) return 0;
    }
#endif
    if (s_reach.playing && s_reach.hidden.contains(actor)) return 0;
    if (!s_driver.placed) return -1;
    if (s_driver.hidden.contains(actor)) return 0;
    return s_driver.drawn.contains(actor) ? 1 : -1;
}
}
#else
namespace sly3
{
float BeginModVehicleDoorReach(SW*, const ModVehicleSpawnSource&, LO*, LO*) { return 0.0f; }
void StopModVehicleDoorReach(SW*) {}
bool BeginModVehicleDriver(SW*, const ModVehicleSpawnSource&, LO*, LO*) { return false; }
float ModVehicleDoorLeadIn(const SW*, float openingSeconds) { return openingSeconds; }
float BeginModVehicleDriverExit(SW*, const glm::vec3&) { return 0.0f; }
void CancelModVehicleDriverExit(SW*) {}
bool FModVehicleEntering(const SW*, const LO*) { return false; }
void UpdateModVehicleDriver(SW*) {}
void StopModVehicleDriver(SW*) {}
int NModVehicleDriverDrawOverride(const ALO*) { return -1; }
}
#endif
