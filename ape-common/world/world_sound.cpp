// The world's sounds on the shared ape::audio SoundMgr: the entities' sounds (FUN_00098b90 by AttachType), the
// animation events' RPlaySndSFX / RStopSndSFX, and the ambient / sound zone trigger volumes (world_sound.h). The
// Hackpack's BentleyWorld keeps its own overrides on its SoundMgr wrapper (the same behaviour: notes/AUDIO.md).
#include "world_sound.h"

#include <algorithm>
#include <cmath>

#include "audio/soundmgr.h"
#include "world.h"

namespace audio = ape::audio;

namespace world {
namespace {
std::string bareName(const std::string& s) { return !s.empty() && (s[0] == '.' || s[0] == '~' || s[0] == '!') ? s.substr(1) : s; }
std::string attrOf(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(name);
    return v ? v : "";
}
using Q4 = std::array<float, 4>;
std::array<float, 3> qrot(const Q4& q, const std::array<float, 3>& v, bool inverse) {
    const float x = inverse ? -q[0] : q[0], y = inverse ? -q[1] : q[1], z = inverse ? -q[2] : q[2], w = q[3];
    const float cx = y * v[2] - z * v[1], cy = z * v[0] - x * v[2], cz = x * v[1] - y * v[0];
    const float ccx = y * cz - z * cy, ccy = z * cx - x * cz, ccz = x * cy - y * cx;
    return {v[0] + 2 * (w * cx + ccx), v[1] + 2 * (w * cy + ccy), v[2] + 2 * (w * cz + ccz)};
}
}  // namespace

// ---------------------------------------------------------------- the entities' sounds
// FUN_00098b90 (RPlaySndSFX, PlaySound RefObject=):
//   AttachToEntity 0x7641a763: at the entity (or its Part), in one of 4 slots taken in turn; the position follows it
//   AttachToAnim   0x411d6991: at the entity, on its anim component (at most 8), stopped with the entity
//   Ambient        0xf59e7e78: no position (2D); Is3DSnd="0" as well
//   anything else: once at the entity's position
uint32_t World::PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D, float volume, const std::string& part,
                                uint32_t exclusivityGroup, int exclusivityPriority, int surfaceType) {
    constexpr uint32_t kAttachEntity = 0x7641a763u, kAttachAnim = 0x411d6991u, kAmbient = 0xf59e7e78u;
    if (sound.empty()) return 0;
    std::array<float, 3> p{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    if (!part.empty() && e.skeleton && e.model.size() == e.skeleton->bones.size()) {
        const uint32_t h = ape::HashName(part);
        for (size_t i = 0; i < e.skeleton->bones.size(); ++i)
            if (ape::HashName(e.skeleton->bones[i]) == h) {
                const Mat4 m = e.world * e.model[i];
                p = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
                break;
            }
    }
    const bool flat = attach == kAmbient || !is3D;
    if (attach == kAttachAnim) {
        size_t live = 0;
        for (const Entity::Sound& s : e.sounds) live += !s.follow;
        if (live >= 8) return 0;
    }
    const audio::SoundDef* def = audio::FindSoundForPlayback(sound);
    if (!def) return 0;
    audio::PlayRequest r;
    if (!flat) r.flags |= audio::PlayRequest::k3D, r.pos = {p[0], p[1], p[2]};
    if (volume != 1.0f) r.flags |= audio::PlayRequest::kVolume, r.volume = volume;
    r.exclusivityGroup = exclusivityGroup;
    r.exclusivityPriority = exclusivityPriority;
    // (FUN_000db348 p7 -> request +0x2c, FUN_00444630: local register 1 with mask 0x10000 << 1)
    if (surfaceType >= 0) r.regs[0] = int8_t(surfaceType), r.regMask |= 1u;
    const uint32_t h = audio::Play(def, r);
    if (!h) return 0;
    if (attach == kAttachEntity || attach == kAttachAnim) {
        Entity::Sound s;
        s.handle = h, s.nameHash = ape::HashName(bareName(sound)), s.follow = attach == kAttachEntity && !flat;
        if (attach == kAttachEntity) {
            // the 4 slots: the slot's previous sound is forgotten (not stopped), as the original overwrites it
            int n = 0;
            for (const Entity::Sound& o : e.sounds) n += o.follow || flat;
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

void World::StopEntitySounds(Entity& e, uint32_t nameHash) {
    for (size_t i = 0; i < e.sounds.size();) {
        if (nameHash && e.sounds[i].nameHash != nameHash) {
            ++i;
            continue;
        }
        audio::Stop(e.sounds[i].handle, true);
        e.sounds.erase(e.sounds.begin() + ptrdiff_t(i));
    }
}

// RPlaySndSFX (reflection: SndName, UseDefaultSndLib, Is3DSnd = 1, AttachType, AttachTypePlayer, UseSurfaceData = 1,
// Layer, ExclusivityGroup / ExclusivityGroupPriority) -> FUN_00098b90; RStopSndSFX: the entity's sounds of that name
// RPlayFootstep (h_0021046e the foot, AttachType / AttachTypePlayer; Sly 4 anim-event handler FUN_00396068 ->
// FUN_0012bd94): the definition's FootstepSound, or its stealth footstep (h_c1bc1681) while the character sneaks,
// through the same entity sound path (FUN_000db94c -> FUN_000db348) with "use surface data" set (its p7 = 1); an
// RPlaySndSFX passes its UseSurfaceData (default 1, FUN_003941f4). The surface type goes to the sound as register 1:
// the footstep / landing / climb programs pick their surface's child by it (.Sly_FtStep: 3 Grass, 5 Metal, 7 Stone ...;
// .Sly_ClimbUp with 16: Sly_Climb_Rope)
bool World::AnimEventSound(int id, const ape::XmbNode& a) {
    static const uint32_t kSnd = ape::HashName("RPlaySndSFX"), kStopSnd = ape::HashName("RStopSndSFX"),
                          kFootstep = ape::HashName("RPlayFootstep");
    const uint32_t k = a.NameHash();
    if (k != kSnd && k != kStopSnd && k != kFootstep) return false;
    Entity* e = Get(id);
    if (!e) return true;
    std::string name = attrOf(a, "SndName");
    if (k == kFootstep) {
        name.clear();
        if (e->def) {
            const char* stealth = sneaking && sneaking(id) ? e->def->node.GetString(0xc1bc1681u) : nullptr;
            const char* step = stealth && *stealth ? stealth : e->def->node.GetString("FootstepSound");
            if (step) name = step;
        }
    }
    if (k == kStopSnd) {
        StopEntitySounds(*e, name.empty() ? 0u : ape::HashName(bareName(name)));
        return true;
    }
    if (name.empty()) return true;
    bool is3D = true;
    a.GetBool(ape::HashName("Is3DSnd"), &is3D, true);
    std::string at = attrOf(a, "AttachType");
    if (id == soundPlayer)
        if (std::string p = attrOf(a, "AttachTypePlayer"); !p.empty()) at = p;
    const std::string group = attrOf(a, "ExclusivityGroup");
    int32_t priority = 0;
    a.GetInt(ape::HashName("ExclusivityGroupPriority"), &priority, 0);
    bool useSurface = true;
    if (k == kSnd) a.GetBool(ape::HashName("UseSurfaceData"), &useSurface, true);
    const int surface = useSurface && surfaceType ? surfaceType(id) : -1;
    PlayEntitySound(*e, name, at.empty() ? 0u : ape::HashName(at), is3D, 1.0f, {}, group.empty() ? 0u : ape::HashName(group), priority, surface);
    return true;
}

void World::UpdateEntitySounds() {
    for (auto& ep : Entities()) {
        Entity& e = *ep;
        for (size_t k = 0; k < e.sounds.size();) {
            if (!audio::IsPlaying(e.sounds[k].handle)) {
                e.sounds.erase(e.sounds.begin() + ptrdiff_t(k));
                continue;
            }
            if (e.sounds[k].follow) audio::SetPosition(e.sounds[k].handle, {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)});
            ++k;
        }
    }
}

// ---------------------------------------------------------------- the ambient / sound zone volumes
bool SoundVolumes::AddBox(const Box& b) {
    for (size_t i = 0; i < m_defs.size(); ++i)
        if (!m_defs[i].prefix.empty() && b.name.rfind(m_defs[i].prefix, 0) == 0) {
            Live l;
            l.box = b, l.defIndex = i;
            m_boxes.push_back(std::move(l));
            return true;
        }
    return false;
}

void SoundVolumes::Update(const std::array<float, 3>& L) {
    bool zonesChanged = false;
    for (size_t i = 0; i < m_boxes.size(); ++i) {
        Live& t = m_boxes[i];
        const Def& d = m_defs[t.defIndex];
        const bool zone = !d.zone.empty() || !d.mixState.empty();
        const Box& b = t.box;
        const std::array<float, 3> local = qrot(b.rot, {L[0] - b.pos[0], L[1] - b.pos[1], L[2] - b.pos[2]}, true);
        if (!zone && !t.settings) {
            // the sound's SPMD fade distances (+x +y +z, -x -y -z) and volume curve
            t.settings = true;
            const audio::SoundDef* s = audio::FindSound(d.sound);
            if (!s) s = audio::FindSound(bareName(d.sound));
            if (s) std::copy(s->extents, s->extents + 6, t.ext), t.curve = s->volCurve;
        }
        float fade = 0;
        std::array<float, 3> near = local;
        for (int k = 0; k < 3; ++k) {
            const float v = local[size_t(k)], lo = b.lo[size_t(k)], hi = b.hi[size_t(k)];
            const float up = zone ? 0 : t.ext[k], dn = zone ? 0 : t.ext[k + 3];
            if (v > hi) fade = std::max(fade, up > 0 ? (v - hi) / up : 2.0f);
            if (v < lo) fade = std::max(fade, dn > 0 ? (lo - v) / dn : 2.0f);
            near[size_t(k)] = std::clamp(v, lo, hi);
        }
        const bool inside = fade < 1;
        if (zone) {
            if (inside != t.active) {
                t.active = inside;
                m_zoneStack.erase(std::remove(m_zoneStack.begin(), m_zoneStack.end(), i), m_zoneStack.end());
                if (inside) m_zoneStack.push_back(i);
                if (!d.mixState.empty()) audio::ActivateMixState(d.mixState, inside, d.mixFade);
                zonesChanged = true;
            }
            continue;
        }
        const float vol = 1 - std::pow(std::clamp(fade, 0.0f, 1.0f), t.curve);
        const std::array<float, 3> r = qrot(b.rot, near, false);
        const audio::Vec3 at{r[0] + b.pos[0], r[1] + b.pos[1], r[2] + b.pos[2]};
        if (inside && !t.active) {
            t.active = true;
            if (const audio::SoundDef* s = audio::FindSoundForPlayback(d.sound)) {
                audio::PlayRequest req;
                req.flags = audio::PlayRequest::k3D | audio::PlayRequest::kVolume;
                req.pos = at, req.volume = vol;
                t.handle = audio::Play(s, req);
            }
        } else if (inside && t.handle) {
            audio::SetPosition(t.handle, at);
            audio::SetVolume(t.handle, vol);
        } else if (!inside && t.active) {
            if (t.handle) audio::Stop(t.handle, true);
            t.handle = 0, t.active = false;
        }
    }
    if (zonesChanged) {
        if (m_zoneStack.empty()) audio::SetSoundZone(std::string());
        else {
            // with its trigger volume: the sounds outside it are occluded (FUN_00442c30)
            const Box& b = m_boxes[m_zoneStack.back()].box;
            audio::ZoneVolume v;
            std::copy(b.rot.begin(), b.rot.end(), v.rot);
            v.pos = {b.pos[0], b.pos[1], b.pos[2]}, v.lo = {b.lo[0], b.lo[1], b.lo[2]}, v.hi = {b.hi[0], b.hi[1], b.hi[2]};
            audio::SetSoundZone(m_defs[m_boxes[m_zoneStack.back()].defIndex].zone, &v);
        }
    }
}

void SoundVolumes::Stop() {
    for (Live& t : m_boxes) {
        if (t.handle) audio::Stop(t.handle, true);
        const Def& d = m_defs[t.defIndex];
        if (t.active && !d.mixState.empty()) audio::ActivateMixState(d.mixState, false, 0);
        t.handle = 0, t.active = false;
    }
    if (!m_zoneStack.empty()) audio::SetSoundZone(std::string());
    m_zoneStack.clear();
}

}  // namespace world
