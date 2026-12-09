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
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../diagnostics.h"
#include "actions.h"
#include "world.h"

namespace world {

namespace {
ActionHost g_host;
World& Current() { return g_host.world(); }
int frameNumber() { return g_host.frame ? g_host.frame() : 0; }
void stopSound(uint32_t h) {
    if (g_host.stopSound) g_host.stopSound(h, true);
}
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}
// the entity an action names: Object="X" (the director's binding), else Entity="NAME" / entity="NAME"
int target(ape::Director& d, const ape::XmbNode& a) {
    const std::string obj = attr(a, "object");
    if (!obj.empty()) return d.Object(obj);
    std::string ent = attr(a, "Entity");
    if (ent.empty()) ent = attr(a, "entity");
    if (ent.empty()) return -1;
    if (Entity* e = Current().Find(ent)) return e->id;
    return g_host.adoptNamedEntity ? g_host.adoptNamedEntity(ent) : -1;
}
// the id of `parent`'s <EntityChild> called `name` (its nameOverride), -1 when it has none
int entityChild(const Entity& parent, const std::string& name) {
    const uint32_t h = ape::HashName(name);
    for (int id : Current().EntityChildren(parent.id))
        if (const Entity* c = Current().Get(id); c && ape::HashName(c->name) == h) return id;
    return -1;
}
// a spawned entity's object binding goes to every running script that declares the object and has none yet (the
// FrontEnd mechanic shares IndoorEntities' and FrontEndManager's objects: FUN_002e6374)
void share(uint32_t object, int id) {
    for (ape::Director* o : (g_host.directors ? g_host.directors() : std::vector<ape::Director*>{}))
        if (auto it = o->objects.find(object); it != o->objects.end() && it->second < 0) it->second = id;
}

} // namespace

bool Actions_Run(ape::Director& d, const ape::XmbNode& a) {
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
            std::string name = attr(a, "SoundName");
            // (h_e3a6dccd: a variable holding the sound, Common_Collect_Item's SoundToPlay)
            if (const char* var = a.GetString(0xe3a6dccdu); name.empty() && var)
                if (const auto it = d.vars.strings.find(ape::HashName(var)); it != d.vars.strings.end()) name = it->second;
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
                    stopSound(uint32_t(it->second)), it->second = 0;
            uint32_t h = 0;
            // h_6334ae6f="1": RefObject names a world entity (Sly 4 PlaySound FUN_00083dc4: FUN_000d6a28 looks the
            // name hash up in the world's entity list; none found -> the director's own object). Prologue's Pipe2_Banter:
            // the window VO on SEntitySpawner_Paradox01, the spawner's spawned entity.
            bool byName = false;
            a.GetBool(0x6334ae6fu, &byName, false);
            Entity* e = nullptr;
            if (!ref.empty() && w.Loaded()) {
                if (byName) e = w.Find(ref);
                if (!e) e = w.Get(d.Object(ref));
            }
            if (e) {
                const std::string at = attr(a, "AttachType");
                h = w.PlayEntitySound(*e, name, at.empty() ? 0u : ape::HashName(at), true, volume, attr(a, "Part"), group, priority);
            } else {
                h = g_host.playSound ? g_host.playSound(name.c_str(), volume, group, priority) : 0u;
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
            if (it != d.vars.ints.end() && it->second) stopSound(uint32_t(it->second)), it->second = 0;
            return true;
        }
        if (k == kSetMusic) {
            bool force = false;
            a.GetBool(ape::HashName("ForcePlay"), &force, false);
            bool keyOff = true;   // (Sly 4 FUN_0008c4e4: KeyOff defaults to 1)
            a.GetBool(ape::HashName("KeyOff"), &keyOff, true);
            if (g_host.requestMusic) g_host.requestMusic(attr(a, "Music").c_str(), force, keyOff);
            else if (g_host.setMusic) g_host.setMusic(attr(a, "Music").c_str(), force);
            return true;
        }
        if (k == kStopMusic) {
            if (g_host.stopMusic) g_host.stopMusic();
            return true;
        }
        if (k == kMixState) {
            // ActivateMixState (MixState, activate, CrossfadeDuration): the FrontEnd's views (GeneralView,
            // ArcadeCabZoom, PrizeView, TurnOffExt: the exterior ambience off indoors ...)
            bool on = true;
            float fade = 0;
            a.GetBool(ape::HashName("activate"), &on, true);
            a.GetFloat(ape::HashName("CrossfadeDuration"), &fade, 0);
            if (g_host.mixState) g_host.mixState(attr(a, "MixState").c_str(), on, fade);
            return true;
        }
        if (k == kSoundReg) {
            int32_t reg = 0, v = 0;
            bool global = false;
            a.GetInt(ape::HashName("RegisterNum"), &reg, 0);
            a.GetInt(ape::HashName("regValueInt"), &v, 0);
            a.GetBool(ape::HashName("Global"), &global, false);
            if (global && g_host.globalRegister) g_host.globalRegister(reg, v);
            return true;
        }
    }
    if (!w.Loaded()) return false;
    if (a.NameHash() == ape::HashName("IfEntity")) {
        // FUN_0007e65c tries the bound object first, then the live entity by name.
        const Entity* entity = w.Get(d.Object(attr(a, "object")));
        if (!entity) entity = w.Find(attr(a, "Entity"));
        uint32_t definition = 0, name = 0;
        bool reverse = false;
        a.GetU32(ape::HashName("EntityDef"), &definition, 0);
        a.GetU32(0xc48e8ca9u, &name, 0);
        a.GetBool(ape::HashName("Reverse"), &reverse, false);
        const bool matches = entity &&
            ((definition && entity->def && definition == ape::HashName(entity->def->name)) ||
             (name && name == ape::HashName(entity->name)));
        if (matches != reverse) d.RunActions(a);
        return true;
    }
    if (a.NameHash() == ape::HashName("FXTrail")) {
        w.StartTrail(d.Object(attr(a, "object")), a);
        return true;
    }
    if (a.NameHash() == kSpawnObject) {
        const std::string def = attr(a, "Def"), object = attr(a, "object");
        Mat4 where;
        if (const Entity* target = w.Get(d.Object(attr(a, "target")))) {
            // FUN_004c2860 takes the target's current pose at its authored part or locator.
            where = w.ObjectPose(*target, attr(a, "Part"), attr(a, "LOCATOR"));
            bool translationOnly = false;
            a.GetBool(ape::HashName("TranslationOnly"), &translationOnly, false);
            if (translationOnly) where = Translate({where.at(0, 3), where.at(1, 3), where.at(2, 3)});
            ape::TraceCall("Act_SpawnObjectAt", "%s %s %.3f %.3f %.3f", def.c_str(), target->name.c_str(),
                           where.at(0, 3), where.at(1, 3), where.at(2, 3));
        }
        if (Entity* e = w.SpawnGeom(def, where, object)) {
            bool visible = true;
            if (a.GetBool(ape::HashName("visible"), &visible, true) == 0) w.SetVisible(*e, visible);
            if (!object.empty()) {
                const uint32_t h = ape::HashName(object);
                // C8e3188::vf0c releases its previous object when the slot is replaced.
                if (auto it = d.slotSpawns.find(h); it != d.slotSpawns.end() && it->second != e->id && d.Object(object) == it->second) {
                    if (Entity* previous = w.Get(it->second)) {
                        w.SetEmitRate(*previous, 0);
                        w.SetVisible(*previous, false);
                        g_host.releaseLater(previous->id, 0);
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
    if (a.NameHash() == ape::HashName("AttachEntity") || a.NameHash() == ape::HashName("DetachEntity")) {
        // FUN_00040120 resolves the child and parent as entity references (the parent's own <EntityChild> of that name
        // first: every Sly has a SlyCrook) and binds the child to the parent's authored attachment part.
        // DetachEntity (0x852da936: parse FUN_00071c7c Parent / child, run FUN_00071d48 -> FUN_000d72c0): the
        // child off the parent's attachment list, left where it is this frame (not hidden); it stays the parent's
        // entity child (SlyHideout_Attach_Root at Hideout_Select_B's 1.2 %, Sly_Lifetime's SwapCaneToLeftHand /
        // ReturnCaneToNormal before their AttachEntity)
        const bool detach = a.NameHash() == ape::HashName("DetachEntity");
        const std::string parentName = attr(a, "Parent"), childName = attr(a, "child");
        Entity* parent = w.Get(d.Object(parentName));
        Entity* child = w.Get(d.Object(childName));
        if (!parent) parent = w.Find(parentName);
        if (!child && parent) {
            const uint32_t h = ape::HashName(childName);
            for (int id : w.EntityChildren(parent->id))
                if (Entity* c = w.Get(id); c && (ape::HashName(c->name) == h || (c->def && ape::HashName(c->def->name) == h))) {
                    child = c;
                    break;
                }
        }
        if (!child) child = w.Find(childName);
        if (detach) {
            if (parent && child && child->attachTo == parent->id) {
                const Mat4 at = child->world;
                child->attachTo = child->attachBone = child->attachPart = -1;
                w.SetTransform(*child, at);
                ape::TraceCall("Act_DetachEntity", "%s %s", child->name.c_str(), parent->name.c_str());
            }
        } else if (parent && child && child != parent && child->attachTo != parent->id) {
            const char* part = a.GetString(0x20c00073u);
            w.Attach(*child, *parent, part ? part : "", "", Mat4{});
            ape::TraceCall("Act_AttachEntity", "%s %s %s", child->name.c_str(), parent->name.c_str(), part ? part : "");
        }
        return true;
    }
    if (a.NameHash() == ape::HashName("Crossfade")) {
        // (Sly 4) Crossfade (parse FUN_00070390, run FUN_00070bb8): object; DefaultMat 0x455d877f; h_11cccbf1 the shader
        // type that keeps its own material (the eyes); <Material FROM To> pairs; FromAlpha / ToAlpha 0..255 (the own
        // materials'); Duration; h_c1df2672 the default material for the unlisted ones; h_16c2f884 the cross-fade
        // materials dropped at the end. The Paris window's silhouettes: Mat_LeParadox_Dark at once (LeParadoxSilhouette_Lifetime)
        Entity* e = w.Get(target(d, a));
        if (!e) return true;
        agl::CrossfadeSpec spec;
        if (const char* m = a.GetString(0x455d877fu)) spec.defaultMaterial = ape::HashName(m);
        if (const char* sh = a.GetString(0x11cccbf1u)) spec.keepShader = ape::HashName(sh);
        a.GetBool(0xc1df2672u, &spec.useDefault, false);
        static const uint32_t kMat = ape::HashName("Material");
        for (ape::XmbNode m = a.FirstChild(kMat); m; m = m.NextSibling(kMat)) {
            const char* from = m.GetString(0x00210faau);
            const char* to = m.GetString(0x00000a7bu);
            if (from && to) spec.pairs.emplace_back(ape::HashName(from), ape::HashName(to));
        }
        int32_t from = 255, to = 255;
        a.GetInt(0xaaffe3d4u, &from, 255);
        a.GetInt(0xe61203a3u, &to, 255);
        float duration = 0;
        a.GetFloat(0xb7ea3d94u, &duration, 0);
        bool restore = false;
        a.GetBool(0x16c2f884u, &restore, false);
        const bool ok = w.StartCrossfade(*e, spec, float(std::clamp(from, 0, 255)) / 255.0f, float(std::clamp(to, 0, 255)) / 255.0f,
                                         duration, restore);
        ape::TraceCall("Act_Crossfade", "%s %s %d -> %d %.2f s%s", e->name.c_str(), attr(a, "DefaultMat").c_str(), from, to, double(duration),
                       ok ? "" : " (no cross-fade material)");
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
        if (mv != d.vars.matrices.end() && e->attachTo >= 0) s_matrixMoved[e->id] = frameNumber();
        const auto sm = s_matrixMoved.find(e->id);
        const bool attached = e->attachTo >= 0 && sm != s_matrixMoved.end() && sm->second == frameNumber();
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
        // ROTX / ROTY / ROTZ (degrees) with local="1": the object turned in its own frame after the offset
        // (Sly 4's MoveObject FUN_004c4e98: the x, y, z half-angle quaternions multiplied in that order, composed with
        // the position into the object's matrix in its local branch: the weather cells' rain tilt, footprints, dirt).
        // The non-local branch's absolute rotation is not ported here.
        float rx = 0, ry = 0, rz = 0;
        a.GetFloat(ape::HashName("ROTX"), &rx, 0), a.GetFloat(ape::HashName("ROTY"), &ry, 0), a.GetFloat(ape::HashName("ROTZ"), &rz, 0);
        if (local && (rx != 0 || ry != 0 || rz != 0)) {
            const float k = 3.14159265f / 180;
            auto rot = [](int axis, float r) {
                Mat4 q;
                const int i = (axis + 1) % 3, j = (axis + 2) % 3;
                q.at(i, i) = std::cos(r), q.at(i, j) = -std::sin(r), q.at(j, i) = std::sin(r), q.at(j, j) = std::cos(r);
                return q;
            };
            m = m * (rot(0, rx * k) * rot(1, ry * k) * rot(2, rz * k));
        }
        if (attached) e->attachLocal = m;
        else w.SetTransform(*e, m);
        return true;
    }
    static const uint32_t kPlay = ape::HashName("GamePlayAnim"), kSpawn = ape::HashName("SpawnEntity"), kVisible = ape::HashName("SetVisible"), kSetObject = ape::HashName("SetObject"),
                          kStop = 0xf5c11b05u, kPush = ape::HashName("PushCamera"), kPop = ape::HashName("PopCamera"),
                          kSetPos = ape::HashName("SetPos"), kKill = ape::HashName("Kill");
    const uint32_t k = a.NameHash();
    if (k == kPlay) {
        std::string anim = attr(a, "animation");
        if (anim.empty()) anim = attr(a, "clip");
        // AnimationVar: a variable of the script holding the clip (CrankA_Dragon_Lifetime's MoveableIdleAnim, a
        // Hash parameter of the roller's instance record)
        if (const char* var = a.GetString("AnimationVar"); anim.empty() && var && *var)
            if (const auto it = d.vars.strings.find(ape::HashName(var)); it != d.vars.strings.end()) anim = it->second;
        float speed = 1, blend = 0;
        a.GetFloat(ape::HashName("speed"), &speed, 1);
        a.GetFloat(ape::HashName("Blend"), &blend, 0);
        bool motion = w.gamePlayAnimExtractMotion, wait = false;
        a.GetBool(ape::HashName("ExtractMotion"), &motion, motion);
        a.GetBool(0x375509acu, &wait, false);
        const EndState end = ape::HashName(attr(a, "EndState")) == ape::HashName("loop") ? EndState::Loop : EndState::Authored;
        // h_a4871dcb: a float variable of the script (TimeInState: the moving boards' state length, C8d9930::vf1a4) the
        // clip is fitted to: speed = the clip's length / the variable (> 0), its sign the speed's (0x55110)
        if (const char* var = a.GetString(0xa4871dcbu); var && *var) {
            const auto it = d.vars.floats.find(ape::HashName(var));
            const AnimClip* c = w.Anims().Find(anim);
            if (it != d.vars.floats.end() && it->second > 0 && c && c->duration > 0) speed = std::copysign(c->duration / it->second, speed);
        }
        int id = target(d, a);
        if (const char* child = a.GetString("EntityChild"); child && *child) {
            const Entity* parent = w.Get(id);
            id = parent ? entityChild(*parent, child) : -1;
        }
        ape::TraceCall("Act_GamePlayAnim", "%s %s", attr(a, "object").c_str(), anim.c_str());
        float duration = 0;
        if (id == 0) {
            // (the camera is an entity to the action as any other: its EndState too -- StartLevel's FrontEnd_Camera
            // "loop" wraps the 83.3 s fly-by for as long as the title runs, RPCS3 frontend; was held at its end)
            w.PlayCamera(anim, speed, blend, end);
            if (const AnimClip* c = w.Anims().Find(anim)) duration = c->duration;
        } else if (Entity* e = w.Get(id)) {
            if (w.PlayAnim(*e, anim, speed, blend, end, motion, &duration))
                e->player.accumulateMotion = w.gamePlayAnimExtractMotion;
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
        // Part="X": that part of the object's entity (the binocucom frames' talk screens); an object bound to a part
        // (SetObject Part=) is that part
        std::string part = attr(a, "Part");
        if (part.empty())
            if (auto it = d.objectParts.find(ape::HashName(attr(a, "object"))); it != d.objectParts.end()) part = it->second;
        if (Entity* e = w.Get(target(d, a))) {
            if (!part.empty()) w.SetPartVisible(*e, part, visible);
            // C8e32a0::vf0c passes PropagateChildren to the object's visibility method.
            else w.SetVisible(*e, visible, propagateChildren);
        }
        return true;
    }
    if (k == 0x1ddc65f3u) {
        // SetChildVisible child="MechWolfSwordA" visible RefObject PropagateChildren: the RefObject's <EntityChild> of
        // that name (its nameOverride) shown / hidden (the MechWolf's sword and flashlight, Sly's crook: their clips'
        // AnimEvents run MechWolf_ShowSword / _HideSword ...)
        bool visible = true, propagateChildren = false;
        a.GetBool(ape::HashName("visible"), &visible, true);
        a.GetBool(ape::HashName("PropagateChildren"), &propagateChildren, false);
        Entity* e = w.Get(d.Object(attr(a, "RefObject")));
        if (!e && !attr(a, "Entity").empty()) e = w.Find(attr(a, "Entity"));
        if (e && !attr(a, "child").empty()) e = w.Get(entityChild(*e, attr(a, "child")));
        if (e) w.SetVisible(*e, visible, propagateChildren);
        return true;
    }
    if (k == ape::HashName("MapEntityToVar")) {
        // MapEntityToVar child="SlyCrook" ObjectVar="SlyCrook" fromObjVar="This": the object bound to that child of
        // fromObjVar's entity (Sly's lifetime then hides / shows it); Entity="X": the level's entity of that name
        int id = -1;
        if (!attr(a, "child").empty()) {
            if (const Entity* from = w.Get(d.Object(attr(a, "fromObjVar")))) id = entityChild(*from, attr(a, "child"));
        } else if (const Entity* e = w.Find(attr(a, "Entity"))) {
            id = e->id;
        }
        if (id >= 0) d.objects[ape::HashName(attr(a, "ObjectVar"))] = id;
        return true;
    }
    if (k == kSetObject) {
        // SetObject Part="P" object="O" target="T": T is the part P of O's entity
        const int id = target(d, a);
        const uint32_t t = ape::HashName(attr(a, "target"));
        if (t && id >= 0) {
            d.objects[t] = id;
            const std::string part = attr(a, "Part");
            if (part.empty()) d.objectParts.erase(t);
            else d.objectParts[t] = part;
        }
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
    // (Sly 4) h_df50133e: a ProcAnim component's gravity on the object (h_1f7fe8e8 the component, gravity: Carmelita's
    // OnEnterAim / CompShooting_OnExit: her tail hangs while she aims)
    if (k == 0xdf50133eu) {
        if (Entity* e = w.Get(target(d, a))) {
            const char* name = a.GetString(0x1f7fe8e8u);
            const uint32_t comp = name ? ape::HashName(name) : 0;
            float g[3]{0, 0, 0};
            const float zero[3]{0, 0, 0};
            a.GetVec3(ape::HashName("gravity"), g, zero);
            for (Entity::Chain& c : e->chains)
                if (c.def && (!name || ape::HashName(c.def->name) == comp))
                    c.gravitySet = true, c.gravity = {g[0], g[1], g[2]};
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
            if (damage && e->lifetime == &d) g_host.releaseLater(e->id, 0.0f);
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

void Actions_SetHost(ActionHost host) { g_host = std::move(host); }

}  // namespace world
