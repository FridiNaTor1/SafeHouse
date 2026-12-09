// Hackpack's installed level loader and world bindings for directors, sound and HUD.
#include "world.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "agl/agl_internal.h"
#include "agl/bentley_agl.h"
#include "hud3d.h"
#include "../ape/rng.h"
#include "../ape/tune.h"
#include "../game/alterego.h"
#include "../game/game.h"
#include "../middleware/sound.h"
#if BENTLEY_PHYSICS
#include "bphys.h"
#include "bphys_native.h"
#endif

namespace world {
namespace {

std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}

// the level's LevelParams: the cooked level's own LVLF resource (what the original's level load reads), else the loose
// Scripts/Levels/<path>/LevelParams.xml (Sly 4's installs have only the cooked one: without it the additive mask,
// h_b6bfa0be, stayed off in every Sly 4 minigame: no glow on the thrusters, lasers and muzzle flashes)
agl::LevelSettings readLevelSettings(const ape::ApeLevelDef& def, const std::vector<game::LevelXmb>& xmbs) {
    ape::XmbDoc doc("Scripts/Levels/" + def.path + "/Levels.xml");
    if (!doc.Load()) return {};
    const ape::XmblDocument* params = nullptr;
    for (const game::LevelXmb& x : xmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0 && x.doc && x.doc->Root(0) && x.doc->Root(0).NameHash() == ape::HashName("LevelParams")) params = x.doc.get();
    ape::XmbDoc loose("Scripts/Levels/" + def.path + "/LevelParams.xml");
    if (!params) loose.Load(), params = &loose;
    // Only the hub enables the shadow map's cascades.
    return ReadLevelSettings(doc, *params, def.name, ape::HashName(def.name) == ape::HashName("FrontEnd"));
}

} // namespace

BentleyWorld::BentleyWorld() : World(ape::GameRng()) {}

BentleyWorld& Current() {
    static BentleyWorld world;
    return world;
}

void SetViewHook(World::ViewHook hook) { Current().SetViewHook(hook); }

bool BentleyWorld::Load(const ape::ApeLevel& level, const std::vector<game::LevelXmb>& xmbs, std::string* error) {
    std::vector<const ape::XmblDocument*> entities, anims;
    for (const game::LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) == 0) entities.push_back(x.doc.get());
        else if (std::memcmp(x.kind, "ACLF", 4) == 0) anims.push_back(x.doc.get());
    }
    LevelInput input;
    input.load = [&](const agl::LoadOptions& options, std::string* loadError) {
        auto loaded = agl::LoadLevel(level, options, loadError);
        // The materials' animation delays draw from the game's generator.
        agl::SetMaterialRandom([] { return ape::GameRng().Unit(); });
        return loaded;
    };
    if (level.def) {
        input.name = level.def->name;
        input.settings = [&] { return readLevelSettings(*level.def, xmbs); };
    }
    input.entityDocs = entities;
    input.animDocs = anims;
    if (!World::Load(input, error)) return false;
    loadAmbient(level);
    return true;
}

bool BentleyWorld::LoadHudSource(const ape::ApeLevel& level) {
    return World::LoadHudSource([&](const agl::LoadOptions& options, std::string* error) {
        return agl::LoadLevel(level, options, error);
    });
}

void BentleyWorld::beforeUnload() {
    stopAmbient();
    m_ambient.clear();
    for (const HudMarker& marker : m_hudMarkers) game::Hud_RemoveClone(marker.name);
    m_hudMarkers.clear();
}

game::Director* BentleyWorld::startLifetime(Entity& entity) {
    std::map<uint32_t, int> params{{ape::HashName("This"), entity.id}};
    return game::Director_Start(entity.def->lifetime, {}, nullptr, &params, nullptr, game::Director_OwnEffectsFlag);
}

void BentleyWorld::applyPendingLifetimeState(Entity& entity) {
    if (entity.lifetime->ended) return;
    const std::string state = std::move(entity.pendingLifetimeState);
    entity.lifetime->ChangeState(state);
}

void BentleyWorld::stopLifetime(Entity& entity) {
    if (entity.lifetime) game::Director_Stop(entity.lifetime);
}

int BentleyWorld::frameNumber() const { return ape::Frame(); }
ape::MouseState BentleyWorld::mouseState() const { return ape::Mouse(); }

void BentleyWorld::entitySpawned(const Entity& entity) {
    for (const HudMarkerDef& def : entity.def->hudMarkers) {
        if (def.hud.empty()) continue;
        std::string name = "OffscreenMarker_" + std::to_string(entity.id) + "_" + std::to_string(def.name);
        m_hudMarkers.push_back({entity.id, &def, std::move(name), def.startEnabled});
    }
}

bool BentleyWorld::EnableHudMarker(int entity, uint32_t component, bool enabled) {
    for (HudMarker& marker : m_hudMarkers) {
        if (marker.entity != entity || marker.def->name != component) continue;
        marker.enabled = enabled;
        // The component's disable callback hides the marker geometry and its text immediately.
        if (!enabled) {
            game::Hud_Hide(marker.name);
            Hud3D_HideNow(marker.name);
        }
        ape::TraceCall("World_HudMarker", "%s %s %d @%d", marker.name.c_str(), marker.def->hud.c_str(), int(enabled), ape::Frame());
        return true;
    }
    return false;
}

void BentleyWorld::updateHudMarkers() {
    if (m_hudMarkers.empty() || game::PauseMenu_IsOpen()) return;
    const Mat4 sceneView = Camera().world.inverseAffine();
    const Mat4 hudEye = Hud3D_Camera(Hud3D_Aspect()).view.inverseAffine();
    const Vec3 eye = hudEye.point({0, 0, 0});
    for (const HudMarker& marker : m_hudMarkers) {
        const game::Hud* hud = game::Hud_Find(marker.name);
        if (!marker.enabled) {
            // A marker hidden by Pause can be restored by the menu after a script disables it.
            if (hud && hud->shown) {
                game::Hud_Hide(marker.name);
                Hud3D_HideNow(marker.name);
            }
            continue;
        }
        const Entity* owner = Get(marker.entity);
        if (!owner) continue;
        const Vec3 point = sceneView.point({owner->world.at(0, 3), owner->world.at(1, 3), owner->world.at(2, 3)});
        const Vec3 ray = hudEye.dir(point);
        if (std::abs(ray[2]) < 1e-6f) continue;
        // FUN_0022c070 intersects the camera-space ray with z = 0 in the HUD.
        // A point behind the scene camera keeps its original screen direction.
        const float scale = -eye[2] / ray[2];
        const float sign = point[2] > 0 ? -1.0f : 1.0f;
        const Vec3 position{sign * (eye[0] + scale * ray[0]), sign * (eye[1] + scale * ray[1]), 0};
        if (!hud) {
            if (!game::Hud_ShowClone(marker.def->hud, marker.name, {})) continue;
        } else if (!hud->shown) {
            game::Hud_Show(marker.name);
        }
        Hud3D_SetPosition(marker.name, position);
    }
}

void BentleyWorld::removeHudMarkers(int id) {
    m_hudMarkers.erase(std::remove_if(m_hudMarkers.begin(), m_hudMarkers.end(), [id](const HudMarker& marker) {
        if (marker.entity != id) return false;
        game::Hud_RemoveClone(marker.name);
        return true;
    }), m_hudMarkers.end());
}

// ---------------------------------------------------------------- ambient sound / sound zone triggers
// C8dd910 (the ambient trigger, def h_e65ddb0f: Bank, sound, objPrefix): vf10 each frame: while the listener is in the
// trigger's volume (vf13c: a box shape in the body's space) the loop plays (vf11c: 0x31a63c), at the volume's point
// nearest to the listener (FUN_001c84b0: the listener itself inside); it is killed when the listener leaves (vf120).
// FUN_001ca4d0 (the sound zone trigger, h_184a4683: SoundZone): the zone while the listener is inside.
namespace {
using Q4 = std::array<float, 4>;
std::array<float, 3> qrot(const Q4& q, const std::array<float, 3>& v, bool inverse) {
    const float x = inverse ? -q[0] : q[0], y = inverse ? -q[1] : q[1], z = inverse ? -q[2] : q[2], w = q[3];
    // v + 2w (u x v) + 2 u x (u x v)
    const float cx = y * v[2] - z * v[1], cy = z * v[0] - x * v[2], cz = x * v[1] - y * v[0];
    const float ccx = y * cz - z * cy, ccy = z * cx - x * cz, ccz = x * cy - y * cx;
    return {v[0] + 2 * (w * cx + ccx), v[1] + 2 * (w * cy + ccy), v[2] + 2 * (w * cz + ccz)};
}
}  // namespace

void BentleyWorld::loadAmbient(const ape::ApeLevel& level) {
    m_ambient.clear();
#if BENTLEY_PHYSICS
    struct Prefix {
        std::string prefix, sound, zone;
    };
    std::vector<Prefix> prefixes;
    for (const auto& [h, d] : Definitions()) {
        (void)h;
        if (d.cls != "h_e65ddb0f" && d.cls != "h_184a4683") continue;
        Prefix p;
        p.prefix = attr(d.node, "objPrefix");
        if (d.cls == "h_e65ddb0f") p.sound = attr(d.node, "sound");
        else p.zone = attr(d.node, "SoundZone");
        if (!p.prefix.empty() && (!p.sound.empty() || !p.zone.empty())) prefixes.push_back(std::move(p));
    }
    if (prefixes.empty()) return;
    for (game::LevelResource& r : game::Level_Resources(level, "HVK")) {
        bphys::HkxPhysics hk;
        std::string err;
        if (!bphys::loadNativePhysics(r.data.data(), r.data.size(), hk, &err)) continue;
        for (const bphys::BodyCinfo& b : hk.bodies) {
            for (const Prefix& p : prefixes) {
                if (b.name.rfind(p.prefix, 0) != 0 || !b.shape) continue;
                AmbTrigger t;
                t.name = b.name, t.sound = p.sound, t.zone = p.zone;
                t.rot = {b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w};
                t.pos = {b.position.x, b.position.y, b.position.z};
                const bphys::Aabb box = b.shape->aabb(bphys::Transform{}, 0);
                t.lo = {box.lo.x, box.lo.y, box.lo.z}, t.hi = {box.hi.x, box.hi.y, box.hi.z};
                ape::Log("world: ambient trigger %s (%s%s) box (%.1f %.1f %.1f)-(%.1f %.1f %.1f) at (%.1f %.1f %.1f)", t.name.c_str(),
                         t.sound.c_str(), t.zone.c_str(), t.lo[0], t.lo[1], t.lo[2], t.hi[0], t.hi[1], t.hi[2], t.pos[0], t.pos[1], t.pos[2]);
                m_ambient.push_back(std::move(t));
                break;
            }
        }
    }
#else
    (void)level;
#endif
}

void BentleyWorld::updateAmbient() {
    if (m_ambient.empty()) return;
    const Mat4& c = Camera().world;
    const std::array<float, 3> L{c.at(0, 3), c.at(1, 3), c.at(2, 3)};
    for (AmbTrigger& t : m_ambient) {
        const std::array<float, 3> local = qrot(t.rot, {L[0] - t.pos[0], L[1] - t.pos[1], L[2] - t.pos[2]}, true);
        // the trigger is live in its box grown by the sound's fade distances (SPMD; ~AMB_Arcade_Ext 30 m, ~AMB_Arcade
        // 1 m); outside the box the fade goes 0 -> 1 over them, the volume 1 - fade^curve (FUN_001c84b0 / vf140)
        float ext[6]{}, curve = 1;
        if (t.zone.empty() && !t.settings) t.settings = true, snd::SoundMgr_AmbientSettings(t.sound.c_str(), t.ext.data(), &t.curve);
        for (int k = 0; k < 6; ++k) ext[k] = t.zone.empty() ? t.ext[size_t(k)] : 0.0f;
        curve = t.curve;
        bool inside = true;
        float fade = 0;
        std::array<float, 3> near = local;
        for (int k = 0; k < 3; ++k) {
            const float v = local[size_t(k)], lo = t.lo[size_t(k)], hi = t.hi[size_t(k)];
            const float up = ext[k], dn = ext[k + 3];
            if (v > hi) fade = std::max(fade, up > 0 ? (v - hi) / up : 2.0f);
            if (v < lo) fade = std::max(fade, dn > 0 ? (lo - v) / dn : 2.0f);
            near[size_t(k)] = std::clamp(v, lo, hi);
        }
        if (fade >= 1) inside = false;
        const float vol = 1 - std::pow(std::clamp(fade, 0.0f, 1.0f), curve);
        const std::array<float, 3> r = qrot(t.rot, near, false);
        const float at[3] = {r[0] + t.pos[0], r[1] + t.pos[1], r[2] + t.pos[2]};
        if (!t.zone.empty()) {
            if (inside != t.active) {
                if (inside) m_zoneBefore = snd::SoundMgr_SoundZone(), snd::SoundMgr_SetSoundZone(t.zone.c_str());
                else snd::SoundMgr_SetSoundZone(m_zoneBefore.c_str());
                t.active = inside;
            }
            continue;
        }
        if (inside && !t.active) {
            t.handle = snd::SoundMgr_Play(t.sound.c_str(), at, vol);
            t.active = true;
            ape::TraceCall("World_Ambient", "%s %s on", t.name.c_str(), t.sound.c_str());
        } else if (inside && t.handle) {
            snd::SoundMgr_SetPosition(t.handle, at);
            snd::SoundMgr_SetVolume(t.handle, vol);
        } else if (!inside && t.active) {
            snd::SoundMgr_Stop(t.handle, true);
            t.handle = 0, t.active = false;
            ape::TraceCall("World_Ambient", "%s %s off", t.name.c_str(), t.sound.c_str());
        }
    }
}

void BentleyWorld::stopAmbient() {
    for (AmbTrigger& t : m_ambient) {
        if (t.handle) snd::SoundMgr_Stop(t.handle, true);
        if (t.active && !t.zone.empty()) snd::SoundMgr_SetSoundZone(m_zoneBefore.c_str());
        t.handle = 0, t.active = false;
    }
}

// ---------------------------------------------------------------- the entities' sounds
// FUN_00098b90 (the entity's sound: RPlaySndSFX, PlaySound RefObject=): by AttachType
//   AttachToEntity 0x7641a763: at the entity (or its Part), in one of 4 slots taken in turn; the entity moves it
//   AttachToAnim   0x411d6991: at the entity, on its anim component (at most 8: "Too many sounds attached"), stopped
//                  with the entity (C8dfb48::vf10)
//   Ambient        0xf59e7e78: no position (2D)
//   (none / other)  once at the entity's position
// Is3DSnd="0": 2D as well.
uint32_t BentleyWorld::PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D, float volume, const std::string& part,
                                uint32_t exclusivityGroup, int exclusivityPriority, int /*surfaceType: Sly 4's, none here*/) {
    constexpr uint32_t kAttachEntity = 0x7641a763u, kAttachAnim = 0x411d6991u, kAmbient = 0xf59e7e78u;
    Vec3 p{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    if (!part.empty() && e.skeleton && e.model.size() == e.skeleton->bones.size()) {
        const uint32_t h = ape::HashName(part);
        for (size_t i = 0; i < e.skeleton->bones.size(); ++i)
            if (ape::HashName(e.skeleton->bones[i]) == h) {
                const Mat4 m = e.world * e.model[i];
                p = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
                break;
            }
    }
    const float pos[3] = {p[0], p[1], p[2]};
    const bool flat = attach == kAmbient || !is3D;
    if (attach == kAttachAnim) {
        size_t live = 0;
        for (const Entity::Sound& s : e.sounds) live += !s.follow;
        if (live >= 8) return 0;
    }
    const uint32_t h = snd::SoundMgr_Play(sound.c_str(), flat ? nullptr : pos, volume, exclusivityGroup, exclusivityPriority);
    if (!h) return 0;
    if (attach == kAttachEntity || attach == kAttachAnim) {
        // (the bank-local / looping markers are not part of the name the sound is found by)
        const std::string bare = sound.empty() || (sound[0] != '.' && sound[0] != '~') ? sound : sound.substr(1);
        Entity::Sound s;
        s.handle = h, s.nameHash = ape::HashName(bare), s.follow = attach == kAttachEntity && !flat;
        if (attach == kAttachEntity) {
            // the 4 slots: the slot's previous sound is forgotten (not stopped), as the original overwrites it
            int n = 0;
            for (size_t i = 0; i < e.sounds.size(); ++i)
                if (e.sounds[i].follow || (attach == kAttachEntity && flat)) ++n;
            if (n >= 4)
                for (size_t i = 0; i < e.sounds.size(); ++i)
                    if (e.sounds[i].follow) {
                        e.sounds.erase(e.sounds.begin() + ptrdiff_t(i));
                        break;
                    }
            e.soundSlot = (e.soundSlot + 1) & 3;
        }
        e.sounds.push_back(s);
    }
    return h;
}

void BentleyWorld::StopEntitySounds(Entity& e, uint32_t nameHash) {
    for (size_t i = 0; i < e.sounds.size();) {
        if (nameHash && e.sounds[i].nameHash != nameHash) {
            ++i;
            continue;
        }
        snd::SoundMgr_Stop(e.sounds[i].handle, true);
        e.sounds.erase(e.sounds.begin() + ptrdiff_t(i));
    }
}

// an AnimEvent's actions (FUN_00381640's clip data; the R* actions on the entity): RChangeDirectorState -> its
// lifetime script's state (Bentley's Band loop: Basement_SoundBrdOn / Off, Basement_KeytarOn / Off: the keytar he
// plays in the basement), RPlayDirScript -> a one-shot script with This = the entity (Sly_HideCrook, MechWolf_ShowSword
// ...), RStopDirScript -> the last one stopped, RPlaySndSFX / RStopSndSFX -> the entity's sounds (PlayEntitySound).
// REnableComponent, RSetMaxRotationRate, RMotionExTuning, RPlayAnimDirect are not run.
void BentleyWorld::animEvent(int id, const ape::XmbNode& ev) {
    static const uint32_t kState = ape::HashName("RChangeDirectorState"), kPlay = ape::HashName("RPlayDirScript"),
                          kStop = ape::HashName("RStopDirScript"), kSnd = ape::HashName("RPlaySndSFX"),
                          kStopSnd = ape::HashName("RStopSndSFX"), kFire = ape::HashName("RFireWeapon");
    for (ape::XmbNode a = ev.FirstChild(); a; a = a.NextSibling()) {
        Entity* e = Get(id);
        if (!e) return;
        const uint32_t k = a.NameHash();
        if (k == kSnd) {
            // RPlaySndSFX (its reflection 0x573fc4: SndName, UseDefaultSndLib, Is3DSnd = 1, AttachType,
            // AttachTypePlayer, UseSurfaceData = 1, Layer, ExclusivityGroup / Priority) -> FUN_00098b90
            const std::string name = attr(a, "SndName");
            if (name.empty()) continue;
            bool is3D = true;
            a.GetBool(ape::HashName("Is3DSnd"), &is3D, true);
            const std::string at = attr(a, "AttachType");
            PlayEntitySound(*e, name, at.empty() ? 0u : ape::HashName(at), is3D);
            continue;
        }
        if (k == kStopSnd) {
            const std::string name = attr(a, "SndName");
            StopEntitySounds(*e, name.empty() ? 0u : ape::HashName(name[0] == '.' || name[0] == '~' ? name.substr(1) : name));
            continue;
        }
        if (k == kFire) {
            game::ae::AnimFireWeapon(id);
        } else if (k == kState) {
            if (e->lifetime) e->lifetime->ChangeState(attr(a, "state"));
        } else if (k == kPlay) {
            const std::string script = attr(a, "DirScriptName");
            if (script.empty() || !game::Director_Def(script)) continue;
            std::map<uint32_t, int> params{{ape::HashName("This"), id}};
            ape::TraceCall("World_AnimEvent", "%s %s", e->name.c_str(), script.c_str());
            e->animScript = game::Director_OneShot(game::Director_Start(script, std::string(), nullptr, &params, nullptr, game::Director_OneShotFlag));
        } else if (k == kStop) {
            if (e->animScript) {
                bool alive = false;
                for (game::Director* d : game::Director_All()) alive = alive || d == e->animScript;
                if (alive) game::Director_Stop(e->animScript);
                e->animScript = nullptr;
            }
        }
    }
}

void BentleyWorld::afterAdvance(const Vec3* listenerTarget) {
    // the entities' sounds: AttachToEntity's follow the entity; finished ones are dropped (FUN_0021e328)
    for (auto& ep : Entities()) {
        Entity& e = *ep;
        for (size_t k = 0; k < e.sounds.size();) {
            if (!snd::SoundMgr_IsPlaying(e.sounds[k].handle)) {
                e.sounds.erase(e.sounds.begin() + ptrdiff_t(k));
                continue;
            }
            if (e.sounds[k].follow) {
                const float p[3] = {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
                snd::SoundMgr_SetPosition(e.sounds[k].handle, p);
            }
            ++k;
        }
    }
    updateAmbient();
    // GameApp::vf10 keeps the view's orientation and blends the listener from the player toward the camera.
    {
        const Mat4& c = Camera().world;
        auto n3 = [](float x, float y, float z, float* o) {
            const float l = std::sqrt(x * x + y * y + z * z);
            o[0] = l > 0 ? x / l : 0, o[1] = l > 0 ? y / l : 0, o[2] = l > 0 ? z / l : 0;
        };
        float pos[3] = {c.at(0, 3), c.at(1, 3), c.at(2, 3)}, fwd[3], up[3];
        if (listenerTarget) {
            static const ape::TuneRef cameraWeight("Audio.DefaultListenerPosCameraWeight");
            for (int i = 0; i < 3; ++i)
                pos[i] = std::lerp((*listenerTarget)[i], pos[i], cameraWeight->f);
        }
        n3(-c.at(0, 2), -c.at(1, 2), -c.at(2, 2), fwd);
        n3(c.at(0, 1), c.at(1, 1), c.at(2, 1), up);
        snd::SoundMgr_SetListener(pos, fwd, up);
    }
}

} // namespace world
