// The directors' actions on the world (the action objects FUN_00329b38 registers by name hash; each parses its
// attributes in vf18 and runs in vf0c). Objects: a director's <object Name> bound to an entity id (0 = the app's
// camera, bound by the mechanic: the FrontEnd mechanic's "Camera"); Entity="NAME" finds a world entity by name.
//   GamePlayAnim   C8d4580 (parse 0x54bb8, run 0x55110): Object / entity, Clip / animation, speed, Blend, EndState
//                  ("loop"), ExtractMotion; h_375509ac: the TimeEvent lasts until the animation ends (its director's
//                  end time grows by duration / |speed|: a Call's OnCallScriptEnd waits for it)
//   SpawnEntity    C8d50c0 (run 0x64dcc): EntityDefName at the point SpawnPt, bound to `object`, named entityName
//   SetVisible     (0x385e94 registers it): visible, object / Entity
//   StopAnim       h_f5c11b05, C8d5188 (parse 0x67c20: Object, entity, CHILD, Layer; run 0x67d34): the layer stops
//   PushCamera     C8d46e8 (0x57708): CameraType, TargetObj, OFFSET, Horiz/VertRange, Horiz/VertSpeed
//   PopCamera      C8d4710 (0x57d3c): CameraType, EaseTime
//   SetPos         object, PTName: the entity placed at a point; Kill: the entity removed
//   PlaySound / SeqPlaySound  SoundName, h_3404783c (the SoundEvent slot), RefObject + AttachType (the entity's sound),
//                  volume, Part; StopSound h_3404783c (the slot's sound killed); SetMusic (Music, ForcePlay), StopMusic,
//                  SetSoundRegister (RegisterNum, regValueInt, Global): the SoundMgr (middleware/sound.h)
//   SpawnObject    Def (a geometry or prefab) bound to object; MoveObject: object to Matrix (an object's transform)
//                  and / or PosX / PosY / PosZ (local="1": in its own frame)
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../middleware/sound.h"
#include "world.h"

namespace world {

namespace {
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}
// the entity an action names: Object="X" (the director's binding), else Entity="NAME" / entity="NAME"
int target(game::Director& d, const ape::XmbNode& a) {
    const std::string obj = attr(a, "object");
    if (!obj.empty()) return d.Object(obj);
    std::string ent = attr(a, "Entity");
    if (ent.empty()) ent = attr(a, "entity");
    if (!ent.empty())
        if (Entity* e = Current().Find(ent)) return e->id;
    return -1;
}
// a spawned entity's object binding goes to every running script that declares the object and has none yet (the
// FrontEnd mechanic shares IndoorEntities' and FrontEndManager's objects: FUN_002e6374)
void share(uint32_t object, int id) {
    for (game::Director* o : game::Director_All())
        if (auto it = o->objects.find(object); it != o->objects.end() && it->second < 0) it->second = id;
}

} // namespace

bool Actions_Run(game::Director& d, const ape::XmbNode& a) {
    static const uint32_t kPlaySound = ape::HashName("PlaySound"), kSeqPlaySound = ape::HashName("SeqPlaySound"),
                          kStopSound = ape::HashName("StopSound"), kSetMusic = ape::HashName("SetMusic"), kStopMusic = ape::HashName("StopMusic"),
                          kSoundReg = ape::HashName("SetSoundRegister"), kMixState = ape::HashName("ActivateMixState"), kSpawnObject = ape::HashName("SpawnObject"),
                          kMoveObject = ape::HashName("MoveObject"), kAttachObject = ape::HashName("AttachObject"),
                          kEmitRate = 0x2eae8975u,   // (its name not recovered: rate="N" object=: the emitters' rate)
                          kSoundEvent = 0x3404783cu; // (the <SoundEvent> a PlaySound / StopSound names; name not recovered)
    World& w = Current();
    if (a.NameHash() == ape::HashName("EnableComponent")) {
        // FUN_00045684 tries the director variable before the named world entity.
        int entity = d.Object(attr(a, "var"));
        if (!w.Get(entity)) entity = target(d, a);
        bool enable = true;
        a.GetBool(ape::HashName("Enable"), &enable, true);
        uint32_t component = 0;
        a.GetU32(ape::HashName("component"), &component, 0);
        return w.EnableHudMarker(entity, component, enable);
    }
    {
        // the sound actions (they also run without a world: the front end's screens)
        const uint32_t k = a.NameHash();
        if (k == kPlaySound || k == kSeqPlaySound) {
            // PlaySound (C8d4670: parse 0x56490, run 0x56960): SoundName (+ Bank), h_3404783c the director's
            // <SoundEvent Name> that keeps the handle (its previous sound is stopped first: StopSound names it),
            // RefObject the object it plays on (an entity: FUN_00098b90 by AttachType, see World::PlayEntitySound;
            // a point / camera object: 3D at it), volume, Part (a bone of the entity)
            const std::string name = attr(a, "SoundName");
            const std::string ref = attr(a, "RefObject");
            const char* ev = a.GetString(kSoundEvent);
            float volume = 1;
            a.GetFloat(ape::HashName("volume"), &volume, 1);
            const uint32_t group = ape::HashName(attr(a, "ExclusivityGroup"));
            int32_t priority = 0;
            a.GetInt(ape::HashName("ExclusivityGroupPriority"), &priority, 0);
            const uint32_t evKey = ev && *ev ? ape::HashName(std::string("__sndev_") + ev) : 0;
            if (evKey)
                if (auto it = d.vars.ints.find(evKey); it != d.vars.ints.end() && it->second)
                    snd::SoundMgr_Stop(snd::Handle(it->second), true), it->second = 0;
            snd::Handle h = 0;
            Entity* e = !ref.empty() && w.Loaded() ? w.Get(d.Object(ref)) : nullptr;
            if (e) {
                const std::string at = attr(a, "AttachType");
                h = w.PlayEntitySound(*e, name, at.empty() ? 0u : ape::HashName(at), true, volume, attr(a, "Part"), group, priority);
            } else {
                h = snd::SoundMgr_Play(name.c_str(), nullptr, volume, group, priority);
            }
            d.vars.ints[ape::HashName("__sound_" + name)] = int32_t(h);
            if (evKey) d.vars.ints[evKey] = int32_t(h);
            if (k == kSeqPlaySound) return true;
            return true;
        }
        if (k == kStopSound) {
            // StopSound (C8d5200::vf0c 0x682bc): the <SoundEvent>'s sound, killed (mode 1)
            const char* ev = a.GetString(kSoundEvent);
            const std::string key = ev && *ev ? std::string("__sndev_") + ev : "__sound_" + attr(a, "SoundName");
            const auto it = d.vars.ints.find(ape::HashName(key));
            if (it != d.vars.ints.end() && it->second) snd::SoundMgr_Stop(snd::Handle(it->second), true), it->second = 0;
            return true;
        }
        if (k == kSetMusic) {
            bool force = false;
            a.GetBool(ape::HashName("ForcePlay"), &force, false);
            snd::SoundMgr_SetMusic(attr(a, "Music").c_str(), force);
            return true;
        }
        if (k == kStopMusic) {
            snd::SoundMgr_StopMusic();
            return true;
        }
        if (k == kMixState) {
            // ActivateMixState (MixState, activate, CrossfadeDuration): the FrontEnd's views (GeneralView,
            // ArcadeCabZoom, PrizeView, TurnOffExt: the exterior ambience off indoors ...)
            bool on = true;
            float fade = 0;
            a.GetBool(ape::HashName("activate"), &on, true);
            a.GetFloat(ape::HashName("CrossfadeDuration"), &fade, 0);
            snd::SoundMgr_ActivateMixState(attr(a, "MixState").c_str(), on, fade);
            return true;
        }
        if (k == kSoundReg) {
            int32_t reg = 0, v = 0;
            bool global = false;
            a.GetInt(ape::HashName("RegisterNum"), &reg, 0);
            a.GetInt(ape::HashName("regValueInt"), &v, 0);
            a.GetBool(ape::HashName("Global"), &global, false);
            if (global) snd::SoundMgr_SetGlobalRegister(reg, v);
            return true;
        }
    }
    if (!w.Loaded()) return false;
    if (a.NameHash() == kSpawnObject) {
        const std::string def = attr(a, "Def"), object = attr(a, "object");
        Mat4 where;
        if (const Entity* target = w.Get(d.Object(attr(a, "target")))) {
            // C8e3188::vf0c copies the target's current transform when spawning the object.
            bool translationOnly = false;
            a.GetBool(ape::HashName("TranslationOnly"), &translationOnly, false);
            where = translationOnly ? Translate({target->world.at(0, 3), target->world.at(1, 3), target->world.at(2, 3)}) : target->world;
            ape::TraceCall("Act_SpawnObjectAt", "%s %s %.3f %.3f %.3f", def.c_str(), target->name.c_str(),
                           where.at(0, 3), where.at(1, 3), where.at(2, 3));
        }
        if (Entity* e = w.SpawnGeom(def, where, object)) {
            if (!object.empty()) {
                const uint32_t h = ape::HashName(object);
                // C8e3188::vf0c releases its previous object when the slot is replaced.
                if (auto it = d.slotSpawns.find(h); it != d.slotSpawns.end() && it->second != e->id && d.Object(object) == it->second) {
                    if (Entity* previous = w.Get(it->second)) {
                        w.SetEmitRate(*previous, 0);
                        w.SetVisible(*previous, false);
                        game::Director_ReleaseLater(previous->id, 0);
                    }
                }
                d.objects[h] = e->id;
                d.slotSpawns[h] = e->id;
            }
            if (d.ownSpawns >= 1) d.spawned.push_back(e->id);
        }
        return true;
    }
    if (a.NameHash() == kAttachObject) {
        // object follows target's Part (a bone) at LOCATOR (one of target's geometry locators), PosX/Y/Z, ROTX/Y/Z
        Entity* e = w.Get(d.Object(attr(a, "object")));
        Entity* t = w.Get(d.Object(attr(a, "target")));
        if (!e || !t) return true;
        float px = 0, py = 0, pz = 0, rx = 0, ry = 0, rz = 0;
        a.GetFloat(ape::HashName("PosX"), &px, 0), a.GetFloat(ape::HashName("PosY"), &py, 0), a.GetFloat(ape::HashName("PosZ"), &pz, 0);
        a.GetFloat(ape::HashName("ROTX"), &rx, 0), a.GetFloat(ape::HashName("ROTY"), &ry, 0), a.GetFloat(ape::HashName("ROTZ"), &rz, 0);
        const float k = 3.14159265f / 180;
        auto rot = [](int axis, float r) {
            Mat4 m;
            const int i = (axis + 1) % 3, j = (axis + 2) % 3;
            m.at(i, i) = std::cos(r), m.at(i, j) = -std::sin(r), m.at(j, i) = std::sin(r), m.at(j, j) = std::cos(r);
            return m;
        };
        const Mat4 off = Translate({px, py, pz}) * rot(2, rz * k) * rot(1, ry * k) * rot(0, rx * k);
        int translationOnly = 0;
        a.GetInt(ape::HashName("TranslationOnly"), &translationOnly, 0);
        w.Attach(*e, *t, attr(a, "Part"), attr(a, "LOCATOR"), off, translationOnly != 0);
        ape::TraceCall("Act_AttachObject", "%s %s %s", attr(a, "object").c_str(), attr(a, "target").c_str(), attr(a, "LOCATOR").c_str());
        return true;
    }
    if (a.NameHash() == ape::HashName("AttachEntity")) {
        // FUN_00040120 resolves the child and parent as entity references and
        // binds the child to the parent's authored attachment part.
        const std::string parentName = attr(a, "Parent"), childName = attr(a, "child");
        Entity* parent = w.Get(d.Object(parentName));
        Entity* child = w.Get(d.Object(childName));
        if (!parent) parent = w.Find(parentName);
        if (!child) child = w.Find(childName);
        if (parent && child && child != parent && child->attachTo != parent->id) {
            const char* part = a.GetString(0x20c00073u);
            w.Attach(*child, *parent, part ? part : "", "", Mat4{});
            ape::TraceCall("Act_AttachEntity", "%s %s %s", child->name.c_str(), parent->name.c_str(), part ? part : "");
        }
        return true;
    }
    if (a.NameHash() == ape::HashName("FadeObject")) {
        // FUN_0004a5d0 interpolates over the event's elapsed time and sends
        // the resulting 8-bit alpha to the object.
        if (Entity* e = w.Get(target(d, a))) {
            float from = 1, to = 0, duration = 0;
            a.GetFloat(ape::HashName("FROM"), &from, 1);
            a.GetFloat(ape::HashName("To"), &to, 0);
            a.GetFloat(ape::HashName("duration"), &duration, 0);
            const float alpha = duration >= 1e-5f && d.time < duration
                                    ? from + (to - from) * d.time / duration
                                    : to;
            w.SetAlpha(*e, float(int(alpha * 255.0f) & 0xff) / 255.0f);
        }
        return true;
    }
    if (a.NameHash() == ape::HashName("SetColor")) {
        // SetColor color="#RRGGBBAA" object=: on a <Material Name Value> the director declares, that material's
        // diffuse colour (System Cracker's ship lifetime lights the floor tiles and the hexagons green at its spawn)
        const std::string obj = attr(a, "object"), col = attr(a, "color");
        static const uint32_t kMaterial = ape::HashName("Material");
        unsigned v = 0;
        bool ok = col.size() == 9 && col[0] == '#' && std::sscanf(col.c_str() + 1, "%8x", &v) == 1;
        if (!ok) {   // (the XMB's colour type: R, G, B, A)
            uint8_t c[4]{0, 0, 0, 0};
            const uint8_t def[4]{0, 0, 0, 0};
            a.GetColour(ape::HashName("color"), c, def);
            v = uint32_t(c[0]) << 24 | uint32_t(c[1]) << 16 | uint32_t(c[2]) << 8 | c[3];
            ok = v != 0;
        }
        if (!ok) return true;
        const uint8_t rgba[4]{uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        uint32_t objHash = 0;   // (the object: a string, or its hash)
        a.GetU32(ape::HashName("object"), &objHash, 0);
        for (ape::XmbNode m = d.def.FirstChild(kMaterial); m; m = m.NextSibling(kMaterial))
            if (ape::HashName(attr(m, "Name")) == objHash) {
                const std::string material = attr(m, "Value");
                w.SetMaterialColour(material, rgba);
                ape::TraceCall("Act_SetColor", "%s %s %s", obj.c_str(), material.c_str(), col.c_str());
            }
        uint32_t texture = 0;
        if (!a.GetU32(kMaterial, &texture, 0) && texture) {
            // The railgun declares its shared projectile geometry in the object's val.
            const uint32_t object = ape::HashName("object");
            for (ape::XmbNode c = d.def.FirstChild(object); c; c = c.NextSibling(object)) {
                if (ape::HashName(attr(c, "Name")) != objHash) continue;
                uint32_t geometry = 0;
                if (!c.GetU32(ape::HashName("val"), &geometry, 0) && geometry && w.SetPropTextureColour(geometry, texture, rgba))
                    ape::TraceCall("Act_SetColor", "%s %08x %08x %08x", obj.c_str(), geometry, texture, v);
                break;
            }
        }
        return true;
    }
    if (a.NameHash() == kEmitRate) {
        Entity* e = w.Get(d.Object(attr(a, "object")));
        float rate = -1;
        a.GetFloat(ape::HashName("rate"), &rate, -1);
        if (e) w.SetEmitRate(*e, rate);
        return true;
    }
    if (a.NameHash() == kMoveObject) {
        Entity* e = w.Get(d.Object(attr(a, "object")));
        if (!e) return true;
        // an attached object moved to a <Matrix> variable the code set (the CPU boss's localEyeMatrix) moves within its
        // attachment: the matrix is its offset from the bone it follows, and the frame's next MoveObjects on it too
        // (other attached objects keep following their attachment as before)
        static std::map<int, int> s_matrixMoved;   // entity id -> the frame it was last moved to a matrix variable
        const std::string matrix = attr(a, "Matrix");
        const auto mv = matrix.empty() ? d.vars.matrices.end() : d.vars.matrices.find(ape::HashName(matrix));
        if (mv != d.vars.matrices.end() && e->attachTo >= 0) s_matrixMoved[e->id] = ape::Frame();
        const auto sm = s_matrixMoved.find(e->id);
        const bool attached = e->attachTo >= 0 && sm != s_matrixMoved.end() && sm->second == ape::Frame();
        Mat4 m = attached ? e->attachLocal : e->base;
        if (mv != d.vars.matrices.end()) m.m = mv->second;
        else if (!matrix.empty())
            if (Entity* src = w.Get(d.Object(matrix))) m = src->world;
        float px = 0, py = 0, pz = 0;
        a.GetFloat(ape::HashName("PosX"), &px, 0);
        a.GetFloat(ape::HashName("PosY"), &py, 0);
        a.GetFloat(ape::HashName("PosZ"), &pz, 0);
        bool local = false;
        a.GetBool(ape::HashName("local"), &local, false);
        if (px != 0 || py != 0 || pz != 0) m = local ? m * Translate({px, py, pz}) : Translate({px, py, pz}) * m;
        if (attached) e->attachLocal = m;
        else w.SetTransform(*e, m);
        return true;
    }
    static const uint32_t kPlay = ape::HashName("GamePlayAnim"), kSpawn = ape::HashName("SpawnEntity"), kVisible = ape::HashName("SetVisible"),
                          kStop = 0xf5c11b05u, kPush = ape::HashName("PushCamera"), kPop = ape::HashName("PopCamera"),
                          kSetPos = ape::HashName("SetPos"), kKill = ape::HashName("Kill");
    const uint32_t k = a.NameHash();
    if (k == kPlay) {
        std::string anim = attr(a, "animation");
        if (anim.empty()) anim = attr(a, "clip");
        float speed = 1, blend = 0;
        a.GetFloat(ape::HashName("speed"), &speed, 1);
        a.GetFloat(ape::HashName("Blend"), &blend, 0);
        bool motion = false, wait = false;
        a.GetBool(ape::HashName("ExtractMotion"), &motion, false);
        a.GetBool(0x375509acu, &wait, false);
        const EndState end = ape::HashName(attr(a, "EndState")) == ape::HashName("loop") ? EndState::Loop : EndState::Authored;
        // h_a4871dcb: a float variable of the script (TimeInState: the moving boards' state length, C8d9930::vf1a4) the
        // clip is fitted to: speed = the clip's length / the variable (> 0), its sign the speed's (0x55110)
        if (const char* var = a.GetString(0xa4871dcbu); var && *var) {
            const auto it = d.vars.floats.find(ape::HashName(var));
            const AnimClip* c = w.Anims().Find(anim);
            if (it != d.vars.floats.end() && it->second > 0 && c && c->duration > 0) speed = std::copysign(c->duration / it->second, speed);
        }
        const int id = target(d, a);
        ape::TraceCall("Act_GamePlayAnim", "%s %s", attr(a, "object").c_str(), anim.c_str());
        float duration = 0;
        if (id == 0) {
            w.PlayCamera(anim, speed, blend);
            if (const AnimClip* c = w.Anims().Find(anim)) duration = c->duration;
        } else if (Entity* e = w.Get(id)) {
            w.PlayAnim(*e, anim, speed, blend, end, motion, &duration);
        } else {
            ape::Log("GamePlayAnim can't find %s in %s", attr(a, "object").c_str(), d.name.c_str());
        }
        if (wait && speed != 0 && duration > 0) d.ExtendTo(d.time + duration / std::fabs(speed));
        return true;
    }
    if (k == kSpawn) {
        const std::string def = attr(a, "EntityDefName"), at = attr(a, "SpawnPt"), object = attr(a, "object");
        ape::TraceCall("Act_SpawnEntity", "%s %s %s", def.c_str(), object.c_str(), at.c_str());
        Mat4 where;
        if (!at.empty() && !w.PointWorld(at, &where)) ape::Log("SpawnEntity %s: no spawn point %s", def.c_str(), at.c_str());
        const Entity* ref = w.Get(d.Object(attr(a, "RefObject")));
        if (ref) where = ref->world;
        float offset[3]{};
        const float zero[3]{};
        a.GetVec3(ape::HashName("OffsetPos"), offset, zero);
        where = where * Translate({offset[0], offset[1], offset[2]});
        if (ref)
            ape::TraceCall("Act_SpawnEntityAt", "%s %s %.3f %.3f %.3f", def.c_str(), ref->name.c_str(),
                           where.at(0, 3), where.at(1, 3), where.at(2, 3));
        if (Entity* e = w.Spawn(def, where, attr(a, "entityName"), object)) {
            if (d.ownSpawns >= 2) d.spawned.push_back(e->id);
            if (!object.empty()) {
                d.objects[ape::HashName(object)] = e->id;
                share(ape::HashName(object), e->id);
            }
        }
        return true;
    }
    if (k == ape::HashName("SwapDef")) {
        // FUN_00396a28 swaps the object's geometry definition in place, keeping the actor and its lifetime.
        uint32_t def = 0;
        a.GetU32(ape::HashName("Def"), &def, 0);
        if (Entity* e = w.Get(target(d, a)); e && def && w.SwapGeometry(*e, def))
            ape::TraceCall("Act_SwapDef", "%s %08x", e->name.c_str(), def);
        return true;
    }
    if (k == kVisible) {
        bool visible = true, propagateChildren = false;
        a.GetBool(ape::HashName("visible"), &visible, true);
        a.GetBool(ape::HashName("PropagateChildren"), &propagateChildren, false);
        // C8e32a0::vf0c passes PropagateChildren to the object's visibility method.
        if (Entity* e = w.Get(target(d, a))) w.SetVisible(*e, visible, propagateChildren);
        return true;
    }
    if (k == kSetPos) {
        // SetPos object PTName: the entity to a point (its transform)
        Mat4 at;
        if (Entity* e = w.Get(target(d, a)); e && w.PointWorld(attr(a, "PTName"), &at)) {
            e->base = at;
            w.SetVisible(*e, e->visible);
        }
        return true;
    }
    if (k == kKill) {
        Entity* e = w.Get(target(d, a));
        if (!e) {
            // FUN_00053464 falls back to a level entity name when the director has no binding.
            const std::string object = attr(a, "object");
            if (!object.empty()) e = w.Find(object);
        }
        if (e) {
            bool damage = false;
            a.GetBool(0x66d71193u, &damage, false);
            // Let a lifetime finish its actions when delivering lethal damage to itself.
            if (damage && e->lifetime == &d) game::Director_ReleaseLater(e->id, 0.0f);
            else w.Remove(e->id);
        }
        return true;
    }
    if (k == kStop) {
        if (Entity* e = w.Get(target(d, a))) w.StopAnim(*e);
        return true;
    }
    if (k == kPush) {
        CameraRig::Pushed p;
        p.type = attr(a, "CameraType");
        Mat4 t;
        if (w.PointWorld(attr(a, "TargetObj"), &t)) p.target = {t.at(0, 3), t.at(1, 3), t.at(2, 3)};
        float off[3] = {0, 0, 0};
        const float zero[3] = {0, 0, 0};
        a.GetVec3(ape::HashName("OFFSET"), off, zero);
        p.offset = {off[0], off[1], off[2]};
        a.GetFloat(ape::HashName("HorizRange"), &p.horizRange, 0);
        a.GetFloat(ape::HashName("VertRange"), &p.vertRange, 0);
        a.GetFloat(ape::HashName("HorizSpeed"), &p.horizSpeed, 0);
        a.GetFloat(ape::HashName("VertSpeed"), &p.vertSpeed, 0);
        ape::TraceCall("World_PushCamera", "%s %s", p.type.c_str(), attr(a, "TargetObj").c_str());
        w.PushCamera(p, 0.5f);
        return true;
    }
    if (k == kPop) {
        float ease = 0;
        a.GetFloat(ape::HashName("EaseTime"), &ease, 0);
        ape::TraceCall("World_PopCamera", "%.2f", ease);
        w.PopCamera(ease);
        return true;
    }
    return false;
}

void Actions_Install() {
    game::Director_SetActionHandler(Actions_Run);
    game::Director_SetRelease([](int id) { Current().Remove(id); });
}

}  // namespace world
