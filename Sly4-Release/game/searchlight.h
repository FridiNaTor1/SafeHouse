#pragma once
// The entities' light projectors: the Projector components of an entity definition (Paris' police
// helicopters, CompProjector_PoliceHelicopterA / B: Part STATIC_PoliceHelicopterGun, PerspectiveParams fov / nearz /
// farz, NormColor / AlertColor, CheckAlert, the light pool child h_328b6165 towards TargetPart).
//
// The original (BCUS98247): the runtime component C(vtable 0xb1c7a0), update FUN_0028ac68; a projector with CheckAlert
// that has not alerted yet (+0x271 / +0x272) tests the player (FUN_0028a300: two spheres of the player's capsule, the
// top one first) against its light cone (FUN_0028a0e8 / FUN_00289ec0: apex and axis from the projector's view matrix,
// half angle atan((width / 2) / near) of the perspective, a sphere-cone test, cut at farz). Inside: the light takes
// AlertColor, and an "alert" score event for the entity's definition type goes to the game (FUN_00464fa8 ->
// FUN_00482d34): Paris' "Job Failed! You were spotted by a helicopter." NOR sets (scoreType alert, Type
// PoliceHelicopterB). Once per projector until the job resets it (a checkpoint).
//
// Drawn here: the light pool (a cone of RingDiv sides from the gun towards its pool part, fading out over fadeDist +
// fadeRange, the h_328b6165 colours) and the projected spot (TextureName on the ground where the axis meets it); the
// original projects the texture onto the scene (an SPU job, FUN_0028e320), which the renderer does not have yet.
#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "agl/agl.h"
#include "xmbl.h"

namespace world { class World; struct Entity; }

namespace cane::sly4 {

class Searchlights {
public:
    struct Host {
        // the alert score (entity name, its definition's name)
        std::function<void(const std::string&, const std::string&)> alert;
        // the ground's height under (x, z) below y (false: none)
        std::function<bool(float x, float z, float top, float* y)> ground;
        std::function<void(const std::string&)> trace;
        // the game's generator, [0, 1) (the flicker's draws, FUN_0028aae0)
        std::function<float()> unit;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    // the component definitions of the level's entity documents (<ENTITIES><components><Projector Name ...>)
    void Load(const std::vector<const ape::XmblDocument*>& entityDocs);
    void Clear();
    // every entity with a projector: placed from its part; the player's capsule (feet position, radius, height)
    // tested when `test` (the player in control)
    void Update(world::World& w, const float playerFeet[3], float radius, float height, bool test);
    // the light pools and spots (queued for the next DrawLevel)
    void Draw(world::World& w);
    // a job reset (checkpoint): the projectors may alert again, their lights back to NormColor
    void Reset();
    // an entity's projector as the light record the heavy guards' perception reads (DAT_011950ac + index x
    // 0x80: +0x10 the projector's place, +0x58 its width); false: the entity has no placed projector
    bool Projector(int entity, float at[3], float* width) const;
    // the projector's vf 0x30 (FUN_0028bb84): on / off (+0x270 and the light record's bit 0); an entity
    // without a light yet keeps the request for when it gets one
    void Enable(int entity, bool on);
    // once a frame: the flicker of every enabled projector (FUN_0028aae0)
    void Tick(float dt);
    // the SentryLights' own projector settings: SentryLightHalfAngle (FUN_0028bc28: the perspective's width
    // 2 x nearz x tan(angle / 2), so the cone's full angle) and SentryLightLength (FUN_0028a590: the light record's far
    // = nearz + length, the pool's fade distances x length / (farz - nearz)); <= 0 keeps the component's own
    void SetShape(int entity, float fovDeg, float length);
    // FUN_0028a300 on an entity's placed projector: the capsule (feet, radius, height) in its light cone
    bool Sees(int entity, const float feet[3], float radius, float height) const;
    // FUN_00289dc4: the projector's colours (light, pool) to AlertColor / NormColor, nothing else (no score)
    void SetAlert(int entity, bool on);

private:
    struct Def {
        std::string part, texture, poolPart;
        float offset[3]{0, 0, 0}, angles[3]{0, 0, 0};
        float fov = 20, nearZ = 0.5f, farZ = 13.5f, aspect = 1, scale = 1;
        bool ortho = false;            // (h_f5a8c1b6: an orthographic projector, width x height: the heavy guards' lamps)
        float width = 0, height = 0;
        float nearFadeRange = 0, farFadeRange = 0;   // (h_3ed04cf9 / h_9a95f70a: ProjTxr_Deferred's fade, metres)
        float cullDist = 70, cullRange = 30;         // (the camera fade, FUN_00288e7c's defaults)
        bool checkAlert = false, pool = false;
        uint8_t norm[4]{255, 255, 255, 255}, alertColour[4]{255, 0, 0, 255};
        uint8_t poolNorm[4]{255, 204, 0, 16}, poolAlert[4]{255, 0, 0, 16};
        float poolScale = 1, fadeDist = 11.5f, fadeRange = 1.5f;
        int ringDiv = 32;
        // the flicker (FlickerEnable, h_ce0ba767 its low and h_cd9f7715 its high intensity, FlickerPeriod:
        // the def's +0x108 .. +0x114 -> the runtime's +0x273 .. +0x27c)
        bool flicker = false;
        float flickerLow = 0.5f, flickerHigh = 1.0f, flickerPeriod = 0.1f;
        // the light pool's kind (+0xc8: 1 h_328b6165, 2 0x580a9337 (both from the projector towards
        // TargetPart), 0 h_671ed2ba: FUN_00288c3c, a cone from its own Part + OffsetPos towards TargetPart, its end
        // `radius` wide: the heavy guards' lamps)
        int poolKind = 1;
        std::string lightPart;
        float lightOffset[3]{0, 0, 0}, radius = 0;
    };
    struct Light {
        std::vector<agl::Mat4> boneWorld;   // (a bone Part's world matrix this frame)
        int entity = -1;
        const Def* def = nullptr;
        bool alerted = false, placed = false;
        std::array<float, 3> apex{}, axis{0, -1, 0}, pool{};
        bool hasPool = false;
        bool enabled = true;                         // (+0x270)
        float flicker = 1, flickerTarget = 1, flickerRate = 0, flickerTime = 0;   // (+0x284 / +0x288 / +0x28c / +0x280)
        std::array<float, 3> lightAt{};              // (the type 0 pool's start: its Part + OffsetPos)
        bool hasLight = false;
        float fov = 0, length = 0;                   // (SetShape; 0 the component's own)
    };
    struct Shape { float fov = 0, length = 0; };
    // the light cone of a placed light: apex / axis are the light's, the half angle's sin / cos, the far plane
    struct Cone { float sinA, cosA, far; };
    Cone cone(const Light& l) const;
    static bool inside(const Light& l, const Cone& c, const std::array<float, 3>& centre, float r);
    const Def* defFor(const world::Entity& e);
    Host m_host;
    std::map<uint32_t, Def> m_defs;                  // component name hash ->
    std::map<uint32_t, const Def*> m_byEntityDef;    // entity definition name hash -> its projector (nullptr: none)
    std::map<int, Light> m_lights;                   // entity id ->
    std::map<int, bool> m_enable;                    // (an Enable before the entity's light was placed)
    std::map<int, Shape> m_shape;                    // (SetShape before the light was placed)
    std::map<int, bool> m_alert;                     // (SetAlert before the light was placed)
};

}  // namespace cane::sly4
