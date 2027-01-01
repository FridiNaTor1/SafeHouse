#include "actioninput.h"
#include "activate.h"
#include "render.h"
#include "scenesw.h"
#include "damage.h"
#include "diver_input.h"
#include "update.h"
#include "aihit.h"
#include "airide3.h"
#include "binoc.h"
#include "binoc_art.h"
#include "carry.h"
#include "pocket.h"
#include "binoc3.h"
#include "rtgt.h"
#include "skipcut.h"
#include "vtnative.h"
#include "asega.h"
#include "game/guru3.h"
#include "game/scptgame3.h"
#include "game/scptrun3.h"
#include "xf.h"
#include <cmath>
#include "game/sly3.h"
#include "clock.h"
#include "frame.h"
#include "gang.h"
#include "guard.h"
#include "joy.h"
#include "jump.h"
#include "jt.h"
#include "lo.h"
#include "menuwheel.h"
#include "game/task3.h"
#include "objmethod.h"
#include "po.h"
#include "pcinput.h"
#include "pcrc.h"
#include "promptglyph.h"
#include "prompthints.h"
#include "textids.h"
#include "step.h"
#include "so.h"
#include "sly.h"
#include "sw.h"
#include "wr.h"
#include <algorithm>
#include <cfloat>
#include <fstream>
#include <memory>
#include "../platform/controller_family.h"
#include "binoc_touch.h"
#include <cstdio>
#include <chrono>

extern int g_frameJoy;
void ResetProjectiles();
void TakePickupRcCar3(LO*, LO*);   // game/rccar3.cpp

// Runs without a disc, window or controller. Samples physical bindings through the production input path.
int sly2actions::SelfTest() {
    namespace input = cane::sly2input;
    constexpr int wheelUp = cane::settings::kMouseWheelUp;
    constexpr int wheelDown = cane::settings::kMouseWheelDown;
    int checks = 0, failures = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) { ++failures; std::printf("FAIL: %s\n", message); }
    };
    {
        auto world = std::make_unique<SW>();
        int removed = 0, active = 0;
        auto increment = [](void* target, int value) { *static_cast<int*>(target) += value; };
        PostDeferredCall(&removed, 0x1CA8C0, increment, 1);
        PostDeferredCall(&removed, 0x1CA8C0, increment, 2);
        PostDeferredCall(&removed, 0x1CA8C1, increment, 4);
        PostDeferredCall(&active, 0x1CA8C0, increment, 8);
        CancelDeferredCalls(&removed, 0x1CA8C0);
        RunDeferredSpliceEvents(world.get());
        check(removed == 4 && active == 8, "proxy removal cancels only its own pending attach calls");
        PostDeferredCall(&removed, 0x1CA8C0, increment, 1);
        PostDeferredCall(&removed, 0x1CA8C1, increment, 2);
        CancelDeferredCalls(&removed);
        PostDeferredCall(&active, 0x1CA8C0, increment, 8);
        RunDeferredSpliceEvents(world.get());
        check(removed == 4 && active == 16, "object-wide cancellation still clears all its pending members");
    }
    {   // the world start's event 17: an ordinary object gets it, a proxy only with an attached object (0x1FC8D0)
        auto world = std::make_unique<SW>();
        CLS& proxyClass = g_acls[sly3::CID_PROXY];
        CLS& objectClass = g_acls[CID(0x03)];
        const CLS savedProxy = proxyClass, savedObject = objectClass;
        proxyClass.cid = sly3::CID_PROXY;
        proxyClass.cidLast = sly3::gen::aclass[sly3::CID_PROXY].cidLast;
        objectClass.cid = CID(0x03);
        static std::vector<OID> started;
        started.clear();
        for (CLS* cls : {&proxyClass, &objectClass})
        {
            auto object = std::make_unique<LO>();
            object->pcls = cls;
            object->oid = cls->cid;
            object->pframe = PframeNew();
            auto handler = std::make_shared<CMethod>();
            handler->m_pbasic = object.get();
            handler->m_pfnthunk = [](BASIC* target, int, CRef*) {
                started.push_back(static_cast<LO*>(target)->oid);
                return CRef(TAGK_Void);
            };
            CRef ref;
            ref.SetMethod(handler);
            object->pframe->RefAddBinding(SPLICEEV3_ATTACH, &ref);
            world->aploAll.push_back(std::move(object));
        }
        SendStartEvents3(world.get());
        check(started == std::vector<OID>{0x03}, "a proxy's attach event does not run at the world start without an object");
        world->aploAll.clear();
        proxyClass = savedProxy;
        objectClass = savedObject;
    }
    {
        sly3::MenuWheel wheel;
        check(wheel.step(-0.25) == 0 && wheel.step(-0.25) == 0 && wheel.step(-0.25) == 0 &&
              wheel.step(-0.25) == -1 && wheel.step(0) == 0 && wheel.step(0) == 0,
              "four fractional wheel messages move a menu selection down exactly one row");
        int up = 0;
        for (int i = 0; i < 6; ++i) up += wheel.step(20.0 / 120.0);
        check(up == 1, "six Windows wheel messages of 20 units equal one upward notch");
        wheel = {};
        check(wheel.step(0.75) == 0 && wheel.step(-0.75) == 0 && wheel.step(-0.25) == 0,
              "reversing a partial turn cancels the unsent fraction");
        wheel = {};
        check(wheel.step(-2.75) == -1 && wheel.step(-0.25) == 0 && wheel.step(0) == -1 &&
              wheel.step(0) == 0 && wheel.step(0) == -1 && wheel.step(0) == 0 && wheel.step(0) == 0,
              "ThiefNet gets a release between notches and retains input during the release");
        wheel.step(2.5);
        wheel = {};
        check(wheel.step(0.5) == 0 && wheel.step(0.5) == 1,
              "resetting the menu wheel discards queued and partial notches");
    }
    const auto dir = std::filesystem::temp_directory_path() /
        ("safehouse-action-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    auto p = input::load(dir);
    check(!p.enabled && p.keyboard[size_t(Action::BentleyDart)] == cane::settings::kMouseBindingBase &&
          p.keyboard[size_t(Action::Sprint)] == 340,
          "first use loads the advanced preset with the mode off");
    check(p.keyboard[size_t(Action::NoclipAscend)] == 32 && p.keyboard[size_t(Action::NoclipDescend)] == 341 &&
          p.keyboard[size_t(Action::NoclipFast)] == 340 && p.keyboard[size_t(Action::NoclipSlow)] == 342,
          "the advanced preset includes the independent noclip controls");
    check(p.keyboard[size_t(Action::ZoomIn)] == wheelUp && p.keyboard[size_t(Action::ZoomOut)] == wheelDown &&
          p.gamepad[size_t(Action::ZoomIn)] == cane::settings::kGamepadRightTrigger,
          "the advanced preset includes wheel and trigger zoom bindings");
    // (issue #74) the hack ship's guns: the right stick by default, as the PS2; a profile of before (revision 1, its
    // hack_fire on Square, the old default) moves to the stick; the stick binds to that action only
    check(p.gamepad[size_t(Action::HackFire)] == cane::settings::kGamepadRightStick &&
          cane::input::fromGlfwBinding(cane::settings::kGamepadRightStick) == cane::input::Button::RS,
          "the hack ship fires with the right stick by default");
    check(input::validPadBinding(Action::HackFire, cane::settings::kGamepadRightStick) &&
          !input::validPadBinding(Action::Jump, cane::settings::kGamepadRightStick) &&
          !cane::settings::validGamepadBinding(cane::settings::kGamepadRightStick),
          "only the hack ship's guns take the right stick");
    {
        std::filesystem::create_directories(input::profilePath(dir).parent_path());
        std::ofstream(input::profilePath(dir)) << R"({"version": 1, "enabled": true, "actions": {"hack_fire": {"keyboard": 2000, "controller": 2}, "jump": {"keyboard": 32, "controller": 1002}}})";
        const auto old = input::load(dir);
        check(old.enabled && old.gamepad[size_t(Action::HackFire)] == cane::settings::kGamepadRightStick &&
              old.gamepad[size_t(Action::Jump)] == input::kActions[size_t(Action::Jump)].defaultPad,
              "a revision 1 profile's hack_fire on Square moves to the right stick; no other action takes it");
        auto cur = old;
        cur.gamepad[size_t(Action::HackFire)] = 2;
        check(input::save(dir, cur) && input::load(dir).gamepad[size_t(Action::HackFire)] == 2,
              "a revision 2 profile keeps the hack ship on a button when the player chose one");
        std::filesystem::remove(input::profilePath(dir));
    }
    p.enabled = true;
    p.keyboard[size_t(Action::BentleyDart)] = 71;
    p.keyboard[size_t(Action::Sprint)] = 340;
    p.gamepad[size_t(Action::BentleyDart)] = 2;
    p.gamepad[size_t(Action::Sprint)] = 5;
    p.keyboard[size_t(Action::Photo)] = -1;
    p.keyboard[size_t(Action::ZoomIn)] = wheelDown;
    p.keyboard[size_t(Action::ZoomOut)] = wheelUp;
    p.keyboard[size_t(Action::NoclipAscend)] = wheelDown;
    p.gamepad[size_t(Action::NoclipSlow)] = 3;
    check(input::save(dir, p), "save advanced profile");
    auto loaded = input::load(dir);
    check(loaded.enabled && loaded.keyboard == p.keyboard && loaded.gamepad == p.gamepad,
          "keyboard, controller and unbound actions persist independently");
    loaded.enabled = false;
    check(input::save(dir, loaded) && !input::load(dir).enabled,
          "disabling advanced controls persists");
    check(input::load(dir).keyboard[size_t(Action::BentleyDart)] == 71,
          "mode toggle retains advanced bindings");
    Load(dir);
    profile.enabled = true;
    PADCTL pad;
    pad.nControl = 1;
    g_grfjoyt = 3;
    g_frameJoy = 0;
    g_clock.t = 10;
    auto sample = [&](std::initializer_list<int> keys, std::initializer_list<int> buttons = {}, bool usable = true) {
        std::array<bool, input::kActionCount> k{}, b{};
        for (size_t i = 0; i < k.size(); ++i) {
            for (int key : keys) if (key >= 0 && profile.keyboard[i] == key) k[i] = true;
            for (int button : buttons) if (button >= 0 && profile.gamepad[i] == button) b[i] = true;
        }
        ++g_frameJoy;
        Sample(k, b, usable);
        g_clock.t += 0.016f; // The engine advances its clock after sampling input.
    };
    {
        const auto savedProfile = profile;
        const auto savedKeyboard = g_pcinput.keyboard;
        check(!sly3::FDiverKeyboardActive3(), "swimming controls stay off without a playable swimmer");
        for (bool advanced : {false, true})
        {
            profile = input::defaults();
            profile.enabled = advanced;
            g_pcinput.keyboard = PcInputDefaults().keyboard;
            PADCTL swimmer;
            swimmer.nControl = 1;
            auto swim = [&](std::initializer_list<int> down, bool padSquare = false) {
                std::array<bool, PCA_Max> buttons{};
                std::array<bool, input::kActionCount> keys{}, controller{};
                auto held = [&](int binding) { return std::find(down.begin(), down.end(), binding) != down.end(); };
                for (int i = 0; i < PCA_Max; ++i) buttons[i] = held(Binding(i, false));
                for (size_t i = 0; i < keys.size(); ++i) keys[i] = held(profile.keyboard[i]);
                controller[size_t(Action::Attack)] = padSquare;
                sly3::MapDiverKeyboard3(buttons, keys);
                ++g_frameJoy;
                Sample(keys, controller, true);
                g_clock.t += 0.016f;
                constexpr uint32_t bits[] = {0x1000, 0x4000, 0x8000, 0x2000, 0x80, 0x20, 0x40, 0x10,
                                             0x800, 0x100, 4, 8, 1, 2, 0x200, 0x400};
                uint32_t raw = padSquare ? 0x80u : 0u;
                for (int i = 0; i < PCA_Max; ++i) if (buttons[i]) raw |= bits[i];
                swimmer.grfbtn = HeldButtons(&swimmer, raw, 0);
                StampPadctl(&swimmer);
                return swimmer.grfbtn;
            };
            check(swim({87}) == 0x10 && GrfPadctlTakePressed(&swimmer, 0x10, 0) == 0x10,
                  "physical W (AZERTY Z) starts a forward stroke without turning");
            check(swim({65}) == 0x80 && swim({83}) == 0x40 && swim({68}) == 0x20,
                  "physical A/S/D (AZERTY Q/S/D) swim left, back and right");
            check(swim({87, 83, 65, 68}) == 0 && swim({81, 69, 32, 49}) == 0,
                  "opposites cancel and old action keys no longer produce strokes or turbo");
            check(swim({87, 65, 340, 2000}) == 0x9C && GrfPadctlTakePressed(&swimmer, 8, 0) == 8 &&
                  GrfPadctlTakePressed(&swimmer, 0xF0, 0) == 0x90,
                  "diagonal swim, shift turbo and left mouse shot have independent edges");
            check(swim({2000}) == 8 && !GrfPadctlTakePressed(&swimmer, 8, 0),
                  "holding fire produces neither a second edge nor a left stroke");
            check(swim({}, true) == 0x80, "the physical gamepad Square remains a left stroke");
            if (advanced) {
                profile.keyboard[size_t(Action::MoveUp)] = 84;
                profile.keyboard[size_t(Action::Attack)] = 85;
                profile.keyboard[size_t(Action::Sprint)] = 89;
            } else {
                g_pcinput.keyboard[PCA_Up] = 84;
                g_pcinput.keyboard[PCA_Square] = 85;
                g_pcinput.keyboard[PCA_R1] = 89;
            }
            check(swim({87, 340, 2000}) == 0 && swim({84, 85, 89}) == 0x1C,
                  "swimming follows remapped movement, attack and sprint without default aliases");
            swim({});
        }
        profile = savedProfile;
        g_pcinput.keyboard = savedKeyboard;
    }
    sample({71});
    check(Take(&pad, Action::BentleyDart, 8, 0) && !Held(Action::Sprint),
          "dart key fires without sprinting; zero-time press survives clock update");
    check(!Take(&pad, Action::BentleyDart, 8, 0), "dart press is consumed once");
    sample({71});
    check(!Take(&pad, Action::BentleyDart, 8, 0), "holding a key does not repeatedly press it");
    sample({340});
    check(Held(Action::Sprint) && !Take(&pad, Action::BentleyDart, 8, 0), "sprint key does not fire darts");
    sample({71, 340});
    check(Held(Action::Sprint) && Take(&pad, Action::BentleyDart, 8, 0), "independent actions can be used together");
    sample({}, {2});
    check(!Take(&pad, Action::BentleyDart, 8, 0), "switching devices while an action stays held does not create a second press");
    sample({});
    sample({}, {2});
    check(Take(&pad, Action::BentleyDart, 8, 0) && !Held(Action::Sprint), "controller dart is independent of sprint");
    sample({}, {5});
    check(Held(Action::Sprint) && !Take(&pad, Action::BentleyDart, 8, 0), "controller sprint is independent of dart");
    sample({});
    sample({profile.keyboard[size_t(Action::Jump)]});
    check(Take(&pad, Action::Jump, 0x40, 0) && !Take(&pad, Action::DoubleJump, 0x40, 0),
          "one shared physical press cannot jump and double jump in the same frame");
    sample({});
    sample({profile.keyboard[size_t(Action::Jump)]});
    check(Take(&pad, Action::DoubleJump, 0x40, 0), "a second press can double jump");
    sample({71}, {}, false);
    check(!Active(), "menus disable advanced gameplay input");
    sample({71});
    check(!Take(&pad, Action::BentleyDart, 8, 0), "held menu input does not become a gameplay press");
    ScriptedFrame(true);
    check(!Applies(&pad), "scripted input retains the original path");
    ScriptedFrame(false);
    pad.nControl = 0;
    check(!Applies(&pad), "AI controllers retain the original path");
    pad.nControl = 1;
    profile.enabled = false;
    pad.atPressed[3] = g_clock.t;
    check(Take(&pad, Action::BentleyDart, 8, 0), "basic mode uses original button presses");
    {
        PADCTL actor;
        actor.nControl = 1;
        ClearPadctl(&actor);
        actor.grfbtn = 0x10080u; // scripted high bit and Square
        StampPadctl(&actor);
        check(GrfPadctlTakePressed(&actor, ~0u, 0.0f) == 0x80 &&
              GrfPadctlTakePressed(&actor, ~0u, 0.0f) == 0,
              "an all-buttons query consumes only real button presses");
        actor.atPressed[4] = g_clock.t + 1.0f;
        check(!GrfPadctlPressedWithin(&actor, 0x10, 0.15f), "future presses cannot survive a clock reset");
        actor.x = actor.uJoy = actor.uJoy2 = 1.0f;
        actor.atPressed[4] = g_clock.t;
        SetPadctlControl(&actor, 0);
        check(actor.x == 0 && actor.uJoy == 0 && actor.uJoy2 == 0 && !actor.grfbtn &&
              !GrfPadctlPressedWithin(&actor, 0x10, 0.15f),
              "transferring control mid-frame clears the previous actor's sticks and buttons");
    }
    profile.enabled = true;
    g_grfjoyt = 0;
    check(!Applies(&pad) && !Held(Action::BentleyDart), "locked controls cannot trigger advanced actions");
    g_grfjoyt = 3;

    {
        ALO pooled;
        pooled.gFade = 0.0f;
        pooled.dgFade = -1.0f;
        const auto flags = pooled.grfUpd & ~GRFUPD_Update;
        pooled.grfUpd = flags;
        FadeInSpawnedAlo3(&pooled);
        check(pooled.gFade == 0.01f && pooled.dgFade == 2.0f,
              "reusing a hidden guard restarts its half-second fade-in");
        check(pooled.grfUpd == (flags | GRFUPD_Update),
              "a dormant guard resumes updates without losing its other flags");
    }

    // At sea, an attached proxy can still be floating when movie 368 forces a reload.
    // Keep the transforms alive to inspect both controller chains after world teardown.
    const auto bindFloat = PfnObjectMethod(0x101848);
    const auto startFloat = PfnObjectMethod(0x101928);
    const auto stopFloat = PfnObjectMethod(0x1019A0);
    check(bindFloat && startFloat && stopFloat, "the wave binding, start and stop methods are registered");
    if (bindFloat && startFloat && stopFloat) {
        XF position, rotation, root;
        position.kind = 1;
        rotation.kind = 6;
        position.mat[3].z = 17;
        WR waves;
        auto world = std::make_unique<SW>();
        g_psw = world.get();
        auto boat = std::make_unique<ALO>();
        ALO* prop = boat.get();
        world->aploAll.push_back(std::move(boat));
        prop->apxfRef[0] = &position;
        prop->apxfRef[1] = &rotation;
        prop->apxfRef[2] = &root;
        std::vector<CRef> args(5);
        args[0].SetBasic(&waves);
        args[1].SetS32(-1);
        args[2].SetF32(10);
        args[3].SetF32(-1);
        args[4].SetS32(XFM_Snap);
        CTRL* rest = PctrlNewPos(prop, &position, -1, XFM_Static, 2, glm::vec4(0));
        bindFloat(prop, args);
        check(position.pctrlFirst && position.pctrlFirst->pnext == rest && rotation.pctrlFirst,
              "four-point flotation drives both transforms above the existing controller");
        position.mat[3].z = 29;
        stopFloat(prop, {});
        check(position.mat[3].z == 17 && position.pctrlFirst == rest && !rotation.pctrlFirst,
              "stopping restores the pose and the underlying controller");
        startFloat(prop, {});
        {
            SW temporary;
            temporary.aploAll.push_back(std::make_unique<ALO>());
        }
        check(position.pctrlFirst && position.pctrlFirst->pnext == rest && rotation.pctrlFirst,
              "unloading another world preserves resumed flotation");
        stopFloat(prop, {});
        ReleaseSwRuntimeTables();
        startFloat(prop, {});
        check(position.pctrlFirst == rest && !rotation.pctrlFirst, "a released proxy address cannot resume old waves");
        DeleteCtrl(&rest);
        args[2].SetF32(0);
        bindFloat(prop, args);
        check(position.pctrlFirst && !rotation.pctrlFirst, "a new one-point binding drives only translation");
        world.reset();
        check(!position.pctrlFirst && !rotation.pctrlFirst, "world destruction unlinks active float controllers");
    }

    // A world change can interrupt a call before either speaker releases its camera.
    {
        auto world = std::make_unique<SW>();
        g_psw = world.get();
        int speakers[4] = {};
        check(IrtgtAcquire(&speakers[0]) == 0 && IrtgtAcquire(&speakers[1]) == 1,
              "a Binocucom call reserves both portrait targets");
        world.reset();
        check(IrtgtAcquire(&speakers[2]) == 0 && IrtgtAcquire(&speakers[3]) == 1,
              "an interrupted call leaves both targets available for the next pair");
        ReleaseRtgt(&speakers[2]);
        ReleaseRtgt(&speakers[3]);
    }

    // c_oil_drum switches off its PE for the player pass, then reuses that
    // same charge for the guard pass. Replay the two field writes in each region.
    const auto effectOid = PfnObjectGetter(437);
    const auto setAmount = PfnObjectSetter(439);
    const auto amount = PfnObjectGetter(439);
    const auto detonate = PfnObjectMethod(0x105AA0);
    check(effectOid && setAmount && amount && detonate, "projectile blast properties registered");
    if (effectOid && setAmount && amount && detonate) {
        const int cid = S3CID(0x4F);
        g_acls[cid].cid = cid;
        g_acls[cid].cidLast = cid + 1;
        ALO charge;
        charge.pcls = &g_acls[cid];
        auto pass = [&](int oid, int damage) {
            CRef effect, hit;
            effect.SetS32(oid);
            hit.SetS32(damage);
            charge.SetField3(0, 0x148, static_cast<uint32_t>(oid));
            if (const auto setter = PfnObjectSetter(437)) setter(&charge, effect);
            setAmount(&charge, hit);
            const CRef value = effectOid(&charge);
            return value.m_tagk == TAGK_S32 && value.m_n == oid && amount(&charge).m_n == damage;
        };
        for (int oid : {78278, 78284}) {
            check(pass(-1, 20), "the first blast suppresses the effect and retains its player damage");
            check(pass(oid, 60), "the second blast retrieves the instance effect ID and guard damage");
        }

        // A target crossed into range since its last bounds update. Drive the
        // actual detonation method and observe the message before its script.
        auto world = std::make_unique<SW>();
        g_psw = world.get();
        const int base = S3CID(0x30);
        const auto oldClass = g_acls[base];
        g_acls[base].cid = base;
        g_acls[base].cidLast = base + 1;
        ALO target;
        target.pcls = &g_acls[base];
        SOE sphere;
        sphere.palo = &target;
        sphere.f49 = true;
        sphere.sRadius = 10;
        OXA bounds;
        bounds.pso = &target;
        bounds.posCenter.x = 1000;
        bounds.apsoe.push_back(&sphere);
        Sort(&target).poxa = &bounds;
        const bool oldDirty = g_physw.fAaoxDirty;
        g_physw.apoxa.push_back(&bounds);
        MarkOxaDirty1(&target);
        const auto oldEvent = g_pfnLoHitEvent3;
        static int count, received;
        count = received = 0;
        g_pfnLoHitEvent3 = [](CTMSG* hit) { ++count; received = std::abs(hit->nState); };
        charge.SetField3(0, 0x148, 0xFFFFFFFFu);
        charge.SetField3(0, 0x1C4, 0);  // no noise bank in the test world
        detonate(&charge, {});
        check(count == 1 && received == 60 && !charge.fInWorld, "a moved target receives the scripted blast exactly once");
        detonate(&charge, {});
        check(count == 1, "a removed charge cannot repeat the blast");
        ALO nextCharge;
        nextCharge.pcls = charge.pcls;
        nextCharge.SetField3(0, 0x1C4, 0);
        SetAloContactsOff(&target, true);
        detonate(&nextCharge, {});
        check(count == 1, "a nearby target with disabled contacts is excluded");
        g_pfnLoHitEvent3 = oldEvent;
        UnmarkAloDirty(&target);
        g_physw.apoxa.pop_back();
        g_physw.fAaoxDirty = oldDirty;
        g_acls[base] = oldClass;
        ResetProjectiles();
    }

    // PAL Venice guard 56253 has distinct knockout entries for fire and lasers.
    // Drive the actual contact receiver and job stack without loading animation assets.
    const auto takeHit = reinterpret_cast<bool (*)(ALO*, CTMSG*)>(PvNativeFn(0x207468));
    check(takeHit != nullptr, "guard contact receiver registered");
    if (takeHit) {
        const int cid = S3CID(0x38);
        g_acls[cid].cid = cid;
        g_acls[cid].cidLast = cid + 1;
        for (int scenario : {11, 12, 0}) {
            const bool firstFire = scenario == 0;
            const int bit = firstFire ? 12 : scenario;
            ALO object, source;
            object.pcls = source.pcls = &g_acls[cid];
            object.fInWorld = false;  // no active world to queue on lock/unlock
            GUARD* guard = PguardNew(&object);
            guard->n338 = guard->n33C = 30;
            PjobPush(guard, 0x9C);
            guard->aakinde[2][1].k = 0;
            guard->aakinde[2][11].k = guard->aakinde[2][12].k = 0;
            auto hit = [&](uint32_t kind, int flags) {
                CTMSG contact{};
                contact.ploSender = &source;
                contact.ploReceiver = &object;
                contact.grfFilter = kind;
                contact.grfAccepted = flags;
                contact.nState = 10;
                return takeHit(&object, &contact);
            };
            if (firstFire) {
                guard->f29C = 1;
                hit(0x1000, 2);
                check(guard->n33C == 30 && guard->tFireContact3 < 0 && !FGuardState(guard, 7), "fire respects guard immunity");
                guard->f29C = 0;
                hit(0x1000, 2);
                check(guard->n33C == 20 && guard->tFireContact3 == g_clock.t && !FGuardState(guard, 7),
                      "first fire contact signals a burn without increasing damage");
                hit(0x1000, 0x10);  // the authored knockout still selects its own animation
            } else {
                check(hit(2, 0x10) && FGuardState(guard, 7), "ordinary knockout started");
                check(hit(1u << bit, 0x10), "hazard reaches the guard during knockback");
            }
            auto* reaction = dynamic_cast<JOBHIT3*>(PjobFind(guard, 0xA3));
            check(reaction && reaction->pkinde == &guard->aakinde[2][bit],
                  "fire or laser immediately selects its dedicated knockout");
            const int hp = guard->n33C;
            hit(2, 0x10);
            hit(bit == 11 ? 0x1000u : 0x800u, 0x10);
            check(reaction && PjobFind(guard, 0xA3) == reaction && guard->n33C == hp,
                  "overlapping contacts cannot restart or replace a hazard knockout");
            ClearJobs(guard);
            ResetGuards();
            ResetSteps();  // the hit job also creates per-object physics state
        }
    }

    // A planted bomb is detached before contact dispatch. Its old pocket must
    // still identify the victim, even with other guards in the blast radius.
    if (takeHit) {
        auto world = std::make_unique<SW>();
        g_psw = world.get();
        const int carry = S3CID(0x64), bomb = S3CID(0x65);
        const auto oldAlo = g_acls[S3CID(0x30)];
        for (int c : {S3CID(0x30), carry, bomb}) {
            g_acls[c].cid = c;
            g_acls[c].cidLast = sly3::gen::aclass[c].cidLast;
        }
        ALO holder, bystander, pocket, mine, other, proxy;
        holder.pcls = bystander.pcls = &g_acls[S3CID(0x38)];
        mine.pcls = other.pcls = &g_acls[bomb];
        proxy.pcls = pocket.pcls = &g_acls[S3CID(0x30)];
        holder.fInWorld = bystander.fInWorld = pocket.fInWorld = mine.fInWorld = false;
        mine.fRemoved = true;
        auto& socket = *pocket.axf.emplace_back(std::make_unique<XF>());
        socket.tag = 0x255;
        socket.kind = 0xD;
        socket.palo = &pocket;
        socket.mat[0] = {0, 1, 0, 0};
        socket.mat[1] = {-1, 0, 0, 0};
        socket.mat[3] = {400, 250, 85, 1};
        socket.matWorld = socket.mat;
        auto& carried = *mine.axf.emplace_back(std::make_unique<XF>());
        carried.palo = &mine;
        carried.mat[3] = {125, -80, 20, 1};
        carried.matWorld = carried.mat;
        mine.apxfRef[0] = mine.apxfRef[1] = mine.apxfRef[2] = &carried;
        GUARD* guard = PguardNew(&holder);
        guard->plo494 = &pocket;
        guard->n338 = guard->n33C = 30;
        guard->aakinde[2][8].k = 0;
        PjobPush(guard, 0x9C);
        PocketOf(&holder).nMode = 1;
        check(FPlantPocketBomb(&holder, &mine, &proxy), "a pickable guard accepts the planted bomb");
        check(carried.pxfRef == &socket && carried.matWorld == socket.matWorld,
              "placement clears the old hand offset and adopts the pocket's orientation");
        socket.mat[3].x += 75;
        socket.matWorld = socket.mat;
        SetAloParent(&mine, nullptr, nullptr, 1);
        check(!carried.pxfRef && carried.matWorld[3] == socket.matWorld[3],
              "the blast detaches at the moving guard's pocket");
        check(FPlantedBombOn(&holder, &mine) && !FPlantedBombOn(&bystander, &mine) &&
              !FPlantedBombOn(&holder, &other), "a detached bomb retains only its own victim");
        CTMSG hit{};
        hit.ploSender = &mine;
        hit.ploReceiver = &holder;
        hit.grfFilter = 0x100;
        hit.grfAccepted = 0x10;
        hit.nState = -10;
        check(takeHit(&holder, &hit) && guard->n33C == 0, "a pocket bomb knocks out its guard even at full health");
        ClearJobs(guard);
        ResetPockets();
        check(!FPlantedBombOn(&holder, &mine), "pocket ownership ends on reset");
        ResetCarries();
        ResetGuards();
        ResetSteps();
        UnmarkAloDirty(&mine);
        UnmarkAloDirty(&pocket);
        g_acls[S3CID(0x30)] = oldAlo;
    }

    // The charm's amount is optional. Missing and explicitly zero differ.
    {
        const auto oldCar = g_acls[0x55], oldCharm = g_acls[0x69];
        for (int cid : {0x55, 0x69}) {
            g_acls[cid].cid = cid;
            g_acls[cid].cidLast = sly3::gen::aclass[cid].cidLast;
        }
        ALO car, charm;
        car.pcls = &g_acls[0x55];
        charm.pcls = &g_acls[0x69];
        car.SetField(0, 0x170, 100);
        SetSoHealth3(&car, 74);
        TakePickupRcCar3(&car, &charm);
        check(NSoHealth3(&car) == 84, "an unconfigured RC charm restores ten hit points");
        charm.SetField3(0, 0x1AC, 0);
        TakePickupRcCar3(&car, &charm);
        check(NSoHealth3(&car) == 84, "an explicit zero overrides the charm default");
        charm.SetField3(0, 0x1AC, 7);
        TakePickupRcCar3(&car, &charm);
        check(NSoHealth3(&car) == 91, "RC healing follows the authored amount");
        charm.SetField3(0, 0x1AC, 25);
        TakePickupRcCar3(&car, &charm);
        check(NSoHealth3(&car) == 100, "an RC charm cannot exceed the car's maximum");
        g_acls[0x55] = oldCar;
        g_acls[0x69] = oldCharm;
    }

    // Minimal native actors let us check context selection without loading a level.
    // PactorFromLo checks the whole PLAYER range before looking up the step.
    for (int cid : {S3CID(0x34), S3CID(0x35), S3CID(0x36), S3CID(0x37)}) {
        g_acls[cid].cid = cid;
        g_acls[cid].cidLast = sly3::gen::aclass[cid].cidLast;
    }
    ALO slyObject, caneObject;
    XF rootPose, tipPose, handPose;
    slyObject.pcls = &g_acls[S3CID(0x35)];
    auto* sly = dynamic_cast<SLY*>(PstepNew(&slyObject));
    check(sly && SlyCaneSide3(sly) == 0, "an incomplete rig keeps the combo fallback");
    if (sly) {
        slyObject.apxfRef[2] = &rootPose;
        caneObject.apxfRef[2] = &tipPose;
        sly->plo19A4 = &caneObject;
        sly->pxfHandRot = &handPose;
        // Face world +Y, so local +Y points along world -X.
        rootPose.matWorld[0] = {0, 1, 0, 0};
        rootPose.matWorld[1] = {-1, 0, 0, 0};
        rootPose.matWorld[3] = {100, 50, 0, 1};
        handPose.matWorld[3] = {102, 50, 0, 1};
        tipPose.matWorld[3] = {98, 50, 0, 1};
        check(SlyCaneSide3(sly) == 1, "the centered cane uses the nonnegative side");
        tipPose.matWorld[3].x = 99;
        check(SlyCaneSide3(sly) == 2, "the hand and cane midpoint selects the swing in local space");
        tipPose.matWorld[3].x = 95;
        check(SlyCaneSide3(sly) == 1, "an interrupted swing follows the current pose");
    }
    ALO murrayObject;
    murrayObject.pcls = &g_acls[S3CID(0x36)];
    auto* murray = dynamic_cast<MURRAY*>(PstepNew(&murrayObject));
    check(murray != nullptr, "native Murray created for ball checks");
    if (murray) {
        check(PactorFromLo(&murrayObject) == murray, "escort actor resolves through the PLAYER class");
        InitActorFields(murray);
        check(GrfAloXpBytes(&murrayObject, 0x100) == 2 && GrfAloXpBytes(&murrayObject, 0x800) == 2 &&
              GrfAloXpBytes(&murrayObject, 0x4000) == 2 && GrfAloXpBytes(&murrayObject, 1) == 0,
              "native actor accepts ordinary hits, darts and pits using Sly 3 contact bits");
        const auto accept = reinterpret_cast<bool (*)(ALO*, CTMSG*)>(PvNativeFn(0x140F50));
        check(accept != nullptr, "actor contact receiver registered");
        if (accept) {
            CTMSG msg{};
            msg.ploReceiver = &murrayObject;
            msg.grfFilter = 0x100;
            msg.nState = -10;
            check(!accept(&murrayObject, &msg), "escort script can consume cannon damage");
            msg.grfFilter = 0x200;
            msg.grfAccepted = 0x10;
            check(!accept(&murrayObject, &msg), "reaction-only contact does not lower ordinary health");
        }
        {
            // Keep the registered actor alive through ResetSteps, including Bentley's checks.
            murrayObject.oid = 26;
            murrayObject.SetField(0, 0x170, 60);
            JOB3 van;
            van.oid = 3509;
            JOB3* prior = g_tasks3.pjobCur;
            int playerHP = 40;
            int* previous = DmgCounterOf(murray);
            SetDmgCounter(murray, &playerHP);
            g_tasks3.pjobCur = &van;
            const auto capacity = PfnObjectGetter(937);
            const auto health = PfnObjectGetter(938);
            check(capacity && health, "the escort health script properties are bound");
            if (capacity && health) {
                SetSoHealth3(&murrayObject, 70);
                check(capacity(&murrayObject).m_n == 60 && health(&murrayObject).m_n == 60, "the escort starts at its own maximum");
                SetSoHealth3(&murrayObject, 43);
                check(health(&murrayObject).m_n == 43, "the escort reads its remaining health after a hit");
                SetSoHealth3(&murrayObject, -8);
                check(health(&murrayObject).m_tagk == TAGK_S32 && health(&murrayObject).m_n == 0, "the escort can still lose all health");
            }
            SetSoHealth3(&murrayObject, 50);
            check(*DmgCounterOf(murray) == 50 && playerHP == 40, "escort consumes the hit only once");
            SetSoHealth3(&murrayObject, 0);
            check(*DmgCounterOf(murray) == 0 && playerHP == 40, "last hit ends escort without altering player HP");
            g_tasks3.pjobCur = nullptr;
            if (capacity) check(capacity(&murrayObject).m_tagk != TAGK_S32, "Murray has no escort objective outside the job");
            g_tasks3.pjobCur = prior;
            SetDmgCounter(murray, previous);
        }
        XF root;
        const glm::vec3 center(300, -550, 170);
        root.matWorld[3] = glm::vec4(center, 1);
        root.matWorld[0] = glm::vec4(0, 0, 1, 0);
        root.matWorld[2] = glm::vec4(-1, 0, 0, 0);
        auto& body = *murrayObject.axf.emplace_back(std::make_unique<XF>());
        body.kind = 12;
        body.tag = 0x23;
        body.pxfRef = &root;
        sly3::InitBall3(murray);
        auto& ball = murray->ball;
        check(ball.pctrlBody && body.pctrlFirst == ball.pctrlBody, "the ball owns the dedicated body scale record");
        const glm::vec3 rest(0);
        sly3::RecordBallImpact3(ball, {0, 0, 100}, 2.0f);
        sly3::UpdateBallBody3(ball, center, rest, 2.1f, 0.1f);
        check(body.mat == glm::mat4(1), "minor floor contacts do not squash Murray");
        sly3::RecordBallImpact3(ball, {0, 0, 1500}, 3.0f);
        sly3::UpdateBallBody3(ball, center, rest, 3.1f, 0.1f);
        const glm::vec4 foot(-75, 0, 0, 1);
        check(body.mat[0][0] < 0.8f && body.mat[1][1] > 1 && std::fabs(glm::determinant(body.mat) - 1) < 0.001f,
              "an impact compresses along the world normal and preserves volume");
        check(glm::length(body.mat * foot - foot) < 0.001f, "the rolling body's contact point stays fixed");
        sly3::UpdateBallBody3(ball, center, rest, 4.0f, 0.1f);
        check(body.mat == glm::mat4(1), "the ball recovers after an impact");
        sly3::UpdateBallBody3(ball, center, {0, 0, 3000}, 4.2f, 0.2f);
        check(std::fabs(body.mat[0][0] - 1.5f) < 0.001f, "flight stretch is capped at the PAL limit");
        // Use the real motion path and contact solver with full spin and no physical pad.
        XF position;
        position.mode = XFM_Moving;
        position.aseg[3] = glm::vec4(0);
        murrayObject.apxfRef[0] = &position;
        murrayObject.psort = std::make_shared<SORT>();
        OXA contacts{};
        murrayObject.psort->poxa = &contacts;
        XP contact{};
        contact.axpd[0].paloRoot = &murrayObject;
        murray->jump.pactor = murray;
        ball.mode = 0;
        ball.uBlend = 1.0f;
        ball.pxpHolder = &contact;
        sly3::UpdateBallMotion3(murray);
        check(position.aseg[3].x == 0, "floor contact prevents extra air acceleration");
        ball.pxpHolder = nullptr;
        sly3::UpdateBallMotion3(murray);
        check(std::fabs(position.aseg[3].x - 515.0f * 3.5f) < 0.1f, "airborne spin steers freely away from walls");
        position.aseg[3] = glm::vec4(0);
        contacts.pxpInternal = &contact;
        contact.normal = {-1, 0, 0};
        sly3::UpdateBallMotion3(murray);
        check(std::fabs(position.aseg[3].x) < 0.1f, "a wall blocks acceleration into its surface");
        murrayObject.psort->poxa = nullptr;
        murrayObject.apxfRef[0] = nullptr;
        DeleteCtrl(&ball.pctrlBody);
        check(!body.pctrlFirst && body.mat == glm::mat4(1), "removing the ball controller restores the rig");
    }
    ALO bentleyObject;
    bentleyObject.pcls = &g_acls[S3CID(0x37)];
    auto* bentley = dynamic_cast<BENTLEY*>(PstepNew(&bentleyObject));
    check(bentley != nullptr, "native Bentley created for context checks");
    // Both players can be held up by a steep floor probe and a second contact.
    // Neither surface is landable alone. Exercise the actual contact solver.
    if (sly && bentley) {
        for (ACTOR* actor : {static_cast<ACTOR*>(sly), static_cast<ACTOR*>(bentley)}) {
            ALO* object = actor->palo;
            OXA contacts{};
            OX pair{};
            XP slope{}, side{};
            object->psort = std::make_shared<SORT>();
            object->psort->poxa = &contacts;
            contacts.pox = &pair;
            pair.pxp = actor->pxpFloor = &slope;
            slope.xpk = 0xE;
            slope.axpd[0].paloRoot = side.axpd[1].paloRoot = object;
            slope.normal = {0.8f, 0, 0.6f};
            side.normal = {1, 0, 0};
            const float start = g_clock.t - 2;
            check(!FActorStuckOnContacts(actor, start, nullptr), "a single sliding slope permits a fall");
            slope.pxpNext = &side;
            float stamp = start;
            check(!FActorStuckOnContacts(actor, g_clock.t - 0.5f, &stamp) && stamp == start,
                  "brief contact beside a wall does not trigger recovery");
            check(FActorStuckOnContacts(actor, start, &stamp) && stamp == g_clock.t,
                  "a steep probe cannot block recovery when a wall stops the slide");
            check(!FActorStuckOnContacts(actor, start, &stamp), "contact recovery observes its cooldown");
            slope.normal = {0, 0, 1};
            check(!FActorStuckOnContacts(actor, start, nullptr), "a landable floor takes priority over recovery");
            actor->pxpFloor = nullptr;
            object->psort.reset();
        }
    }
    if (bentley) {
        LO vanishedGuard;
        vanishedGuard.fInWorld = false;
        bentley->plo10DC = &vanishedGuard;
        bentley->n10E4 = 3;
        bentley->grf10E0 |= 2;
        bentley->fish.state = 3;
        bentley->fish.stLure = 2;
        ASEGMSG9 pickup{};
        pickup.n = 0x185;
        sly3::OnFishEvent3(bentley, &pickup);
        check(!(bentley->grf10E0 & 2) && bentley->fish.stLure == 0, "a late fishing event releases a vanished target");
        bentley->plo10DC = nullptr;
        bentley->n10E4 = -1;
        bentley->fish.state = -1;
        {
            struct DetachHost : SCPTHOST3 {
                SCPT3 script;
                bool bound = false, detachWhenTested = false;
                int after = 0;
                void SetActorRun(void*, RUN3* run) override { bound = run != nullptr; }
                void SetActorInteractObject(void*, void*) override {
                    if (!detachWhenTested) StopScpt3(&script);
                }
                bool FActorCmdDone(int, void*, int) override { StopScpt3(&script); return true; }
                void ScriptEvent(SCPT3*, int) override { ++after; }
            } detach;
            auto* prior = &ScptHost3();
            SetScptHost3(&detach);
            SCPT3& script = detach.script;
            script.acmd = {{0, -1, false, 1, 0, {}}, {0x29, -1, true, 0, 2, {-1}}, {0x15, -1, false, 0, 0, {1}}};
            StartScpt3(&script, &bentleyObject);
            check(!script.fRunning && !detach.bound, "a self-detaching actor command cannot bind a retired runner");
            detach.detachWhenTested = true;
            StartScpt3(&script, &bentleyObject);
            check(!script.fRunning && !detach.bound && !detach.after, "a stop inside a done test skips the next command");
            script.acmd = {{0, -1, false, 1, 0, {}}, {0, -1, false, 2, 0, {}},
                           {0x0E, -1, true, 0, 3, {7, 0}}, {0x4C, -1, false, 0, 0, {}}};
            StartScpt3(&script, &bentleyObject);
            check(script.arun.size() == 1 && !script.arun.front()->prunParent,
                  "a waiting child releases the link to its retired parent");
            SetScptAlarm3(&script, 7, true);
            UpdateScpt3(&script, 0.016f);
            check(!script.fRunning, "camera lookup after the parent has retired is safe");
            SetScptHost3(prior);
        }
        {
            struct WalkHost : SCPTHOST3 {
                float distance = 25.0f;
                int moves = 0, after = 0;
                bool bound = false;
                bool FDerivedFrom(void* p, int cid) override { return p != this && cid == 0x33; }
                void* PloFind(int, int oid, void*) override { return oid == 42 ? this : nullptr; }
                bool GetLoXf(void* p, float mat[9], float pos[3]) override {
                    SCPTHOST3::GetLoXf(p, mat, pos);
                    if (p == this) pos[0] = distance;
                    return true;
                }
                void SetActorRun(void*, RUN3* run) override { bound = run != nullptr; }
                void SetActorWatchTarget(void*, const float[3], float, bool) override { ++moves; }
                void ScriptEvent(SCPT3*, int) override { ++after; }
            } walk;
            auto* prior = &ScptHost3();
            SetScptHost3(&walk);
            SCPT3 script;
            // Walk at 1.0 to within 10 units of a fixed interaction, then signal arrival.
            script.acmd = {{0, -1, false, 1, 0, {}},
                           {0x30, -1, true, 0, 2, {42, 0x3F800000, 0x41200000, -1, 0}},
                           {0x15, -1, false, 0, 0, {1}}};
            StartScpt3(&script, &bentleyObject);
            const int approaches = walk.moves;
            check(script.fRunning && walk.bound && approaches > 0 && !walk.after, "approach drives toward a fixed target");
            walk.distance = 6.0f;
            UpdateScpt3(&script, 0.016f);
            check(!script.fRunning && !walk.bound && walk.after == 1 && walk.moves == approaches,
                  "arrival releases the actor without an extra step or placement");
            walk.distance = 0.0f;
            StartScpt3(&script, &bentleyObject);
            check(!script.fRunning && !walk.bound && walk.after == 2 && walk.moves == approaches,
                  "using a button already underfoot does not inject stick input");
            SetScptHost3(prior);
        }
        // Feed a real wait command to the script runner, with a controllable clock.
        struct CameraHost : SCPTHOST3 {
            float now = 5.0f;
            int launches = 0, option = -1;
            bool deployed = false, reached = false;
            float T(bool) override { return now; }
            bool FDerivedFrom(void*, int cid) override { return cid == 0x36 || cid == 0x33; }
            void* PloFind(int, int oid, void*) override { return oid == 42 ? this : nullptr; }
            void ActorCmd(int id, void*, void* target, void*, int, int, const float*) override {
                if (id == 0x74 && target == this) ++launches;
            }
            bool FActorCmdDone(int id, void*, int n) override {
                if (id == 0x29) return reached;
                option = n;
                return deployed;
            }
        } host;
        SCPT3 camera;
        camera.acmd = {{0, -1, false, 1, 0, {}}, {0x74, -1, true, 0, 0, {42, 1}}};
        auto* savedHost = &ScptHost3();
        SetScptHost3(&host);
        StartScpt3(&camera, &bentleyObject);
        check(camera.fRunning && host.launches == 1 && host.option == 1, "a scripted camera aims once and waits for deployment");
        host.now += 10.1f;
        UpdateScpt3(&camera, 10.1f);
        check(!camera.fRunning && host.launches == 1, "a failed camera placement times out without a second throw");
        camera.acmd[1].an[1] = 0;
        StartScpt3(&camera, &bentleyObject);
        check(camera.fRunning && host.option == 0, "a camera retry can omit the takeover");
        host.deployed = true;
        UpdateScpt3(&camera, 0.016f);
        check(!camera.fRunning && host.launches == 2, "the mission continues as soon as the camera is ready");
        // The cellar scripts record the time of each press only when the hand has arrived.
        SCPT3 press;
        press.acmd = {{0, -1, false, 1, 0, {}}, {0x29, -1, true, 0, 0, {42}}};
        StartScpt3(&press, &bentleyObject);
        check(press.fRunning, "a cellar button waits for the hand to reach it");
        host.now += 10.1f;
        UpdateScpt3(&press, 10.1f);
        check(press.fRunning, "the camera timeout does not bypass a pending button press");
        host.reached = true;
        UpdateScpt3(&press, 0.016f);
        check(!press.fRunning, "the script can timestamp the press when the pose settles");
        struct StopHost : SCPTHOST3 {
            SCPT3 child, parent;
            bool restartChild = false, startParent = false, interruptStart = false;
            void* PloFind(int, int oid, void*) override { return oid == 42 ? &child : nullptr; }
            bool FDerivedFrom(void*, int cid) override { return cid == 0x87; }
            SCPT3* PscptFromLo(void* p) override { return p == &child ? &child : nullptr; }
            void ScriptStarted(SCPT3* ps) override {
                if (ps == &child && interruptStart) {
                    interruptStart = false;
                    StopScpt3(ps);
                }
            }
            void ScriptStopped(SCPT3* ps) override {
                if (ps != &child) return;
                if (startParent) {
                    startParent = false;
                    StartScpt3(&parent, this);
                }
                if (restartChild) {
                    restartChild = false;
                    StartScpt3(&child, this);
                }
            }
        } stop;
        SetScptHost3(&stop);
        stop.child.acmd = {{0, -1, false, 1, 0, {}}, {0x0E, -1, true, 0, 0, {7, 0}}};
        stop.parent.acmd = {{0, -1, false, 1, 0, {}}, {0x17, -1, true, 0, 0, {42}}};
        stop.interruptStart = stop.restartChild = true;
        StartScpt3(&stop.child, &stop);
        check(stop.child.fRunning && stop.child.arun.size() == 1, "a stop and restart in message 5 starts only one runner");
        StopScpt3(&stop.child);
        StartScpt3(&stop.parent, &stop);
        stop.startParent = true;
        StopScpt3(&stop.parent);
        stop.startParent = false;
        check(!stop.parent.fRunning && !stop.child.fRunning, "a nested stop cannot restart the owner during cleanup");
        for (bool cancel : {false, true}) {
            StartScpt3(&stop.parent, &stop);
            SetScptAlarm3(&stop.child, 7, true);
            stop.restartChild = true;
            StopScpt3(&stop.child);
            if (cancel) StopScpt3(&stop.parent);
            else UpdateScpt3(&stop.parent, 0.016f);
            UpdateScpt3(&stop.child, 0.016f);
            check(!stop.parent.fRunning && stop.child.fRunning && !FScptAlarm3(&stop.child, 7),
                  "an old waiter neither waits for nor stops a restarted child, and its old alarm is gone");
            StopScpt3(&stop.child);
        }
        SetScptHost3(savedHost);
        bentley->jtthrow.state = 4;
        bentley->jtthrow.transitioning = true;
        check(!FScriptedGrappleDone3(bentley, true) && bentley->jtthrow.state == 4, "moving the aim does not release the camera");
        bentley->jtthrow.state = -1;
        bentley->jtthrow.transitioning = false;
        check(!FScriptedGrappleDone3(bentley, false), "a camera in flight is not deployed");
        bentley->nF04 = -1;
        check(ForButton(&bentleyObject, 11) == Action::Sprint && ForButton(&bentleyObject, 4) == Action::BentleySwing,
              "Bentley ground actions resolve independently");
        pad.plo = &bentleyObject;
        SetPoForced(nullptr, &bentleyObject);
        sample({});
        sample({67});
        check(GrfPadctlTakePressed(&pad, 0x400, 0) != 0, "C opens the Binocucom by default");
        sample({profile.keyboard[size_t(Action::Jump)]});
        check(Within(&pad, Action::Jump, 0x40, 0), "a jump is pending before opening the camera");
        bentley->nF04 = 1;
        bentley->nF20 = 0;
        pad.grfbtn = 0x40;
        BeginRecon(&pad);
        check(pad.grfbtn == 0 && !Within(&pad, Action::Jump, 0x40, 0.25f),
              "opening the camera immediately clears pending gameplay input");
        {
            sly3::BinocTouchZoom zoom;
            GLFWgamepadstate touch{};
            float& axis = touch.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
            float& left = touch.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER];
            float& right = touch.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER];
            touch.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] = GLFW_PRESS;
            touch.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER] = GLFW_PRESS;
            left = -1;
            right = 1;
            zoom.update(true, ForButton(&bentleyObject, PCA_R2) == Action::ZoomIn, touch);
            check(-axis == 1 && right == -1 && touch.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER] &&
                  touch.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER],
                  "touch R2 zooms without opening the shutter or suppressing R1 and L1");
            touch.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] = GLFW_PRESS;
            left = 1;
            zoom.update(true, true, touch);
            check(-axis == -1 && left == -1 && touch.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB],
                  "touch L2 zooms out and R3 still closes the view");
            left = 1;
            axis = 0;
            zoom.update(true, false, touch);
            check(left == -1 && !axis, "held touch zoom cannot fire a gadget after closing");
            zoom.update(true, false, touch);
            left = 1;
            zoom.update(true, false, touch);
            check(left == 1, "fresh L2 works again outside recon");
            right = 1;
            axis = .5f;
            zoom.update(false, true, touch);
            check(axis == .5f && left == 1 && right == 1, "physical and advanced controls are unchanged");
            zoom.update(true, true, touch);
            check(left == -1 && right == -1 && !axis, "opposite touch zoom buttons cancel");
            axis = .75f;
            zoom.update(true, true, touch);
            check(axis == .75f, "a camera swipe still zooms");
        }
        {
            struct Point { glm::vec2 pos; glm::vec4 rgba; };
            for (float extra : {0.f, 106.67f, 240.f, 533.33f}) {
                using sly3::binocart::Layout;
                auto diveX = [&](int elem, float x) {
                    return Layout::dive(extra, elem, true).place(Point{{x, 0}, {}}).pos.x;
                };
                check(diveX(1,320) == 320 && diveX(6,250) == 250 && diveX(8,390) == 390,
                      "Dimitri's sight and breathing valve keep their size and centre");
                check(std::abs(diveX(5,181) + extra - 181) < .001f &&
                      std::abs(diveX(24,16) + extra - 16) < .001f &&
                      std::abs(diveX(26,88) + extra - 88) < .001f &&
                      std::abs(diveX(23,610) - extra - 610) < .001f,
                      "swimmer portrait and meters stay at the edges without stretching");
                check(Layout::dive(extra, 26, false).extra == 0 && Layout::dive(extra, 37, true).extra == 0,
                      "swimmer gauge reflow excludes surface effects");
                const auto hose = Layout::dive(extra, 3, false);
                for (float side : {-1.f, 1.f}) {
                    float area = 0;
                    auto vertex = [&](float distance, float y) {
                        return hose.place(Point{{320 + side * distance, y}, {}});
                    };
                    hose.hoseBand(vertex(166,0), vertex(222,0), vertex(166,1), [&](Point a, Point b, Point c) {
                        const auto u = b.pos-a.pos, v = c.pos-a.pos;
                        area += side*(u.x*v.y-u.y*v.x);
                    });
                    check(std::abs(area - (56 + extra)) < .002f, "repeated hose strips retain width and winding");
                }
                for (bool lower : {false, true}) {
                    const auto rail = sly3::binocart::Layout::panel(extra, 0, lower, true);
                    auto x = [&](float offset) {
                        return rail.place(Point{{320 + offset, lower ? 415.f : 18.f}, {}}).pos.x;
                    };
                    check(x(0) == 320 && x(170)-x(95) == 75 && x(-210)-x(-224) == 14,
                          "Bentley reticle, waveform and fastener widths are fixed");
                    check(x(-240) == 80 && x(240) == 560 &&
                          std::abs(x(-254) - (66 - extra)) < .001f &&
                          std::abs(x(254) - (574 + extra)) < .001f,
                          "Bentley keeps the panel notches intact and moves only the outer lamps");
                    check(std::abs(x(320)-(640 + extra)) < .001f && std::abs(x(-320)+extra) < .001f,
                          "both ends of Bentley's frame cover the viewport");
                    const auto sly = sly3::binocart::Layout::panel(extra, 0, lower, false);
                    check(sly.inner == (lower ? 186 : 104) && sly.outer == (lower ? 212 : 204),
                          "Sly keeps his original rail layout");
                }
            }
        }
        check(!Within(&pad, Action::ReconClose, 0x400, 0.25f),
              "the C press that opened the Binocucom does not close it");
        check(ForButton(&bentleyObject, PCA_R1) == Action::BentleyDart && Binding(PCA_R1, false) == 71,
              "Bentley aiming resolves R1 to the dart binding");
        check(Binding(PCA_Cross, false) == -1 && Binding(PCA_Select, false) == -1 && Binding(PCA_L1, true) == -1,
              "the camera masks jump, gadget menu and gadget slot input before it reaches the game");
        sample({});
        sample({71, profile.keyboard[size_t(Action::Jump)], profile.keyboard[size_t(Action::GadgetMenu)]});
        check(HeldButtons(&pad, 0xC8, 0) == 0 && !GrfPadctlPressedWithin(&pad, 0xC8, 0),
              "camera input does not appear as regular held or pressed player buttons");
        check(!Pressed(Action::GadgetMenu) && Take(&pad, Action::BentleyDart, 8, 0),
              "dart fire remains available while gadget menu input is blocked");
        sample({wheelUp});
        check(WheelZoom(wheelUp, 2, true) == -2 && ZoomDirection() == 0,
              "mapped Wheel Up zooms out by two notches instead of triggering automatic zoom or held zoom");
        sample({wheelDown});
        check(WheelZoom(wheelDown, 1, false) == 1, "mapped Wheel Down zooms in with automatic zoom disabled");
        profile.keyboard[size_t(Action::ZoomIn)] = 90;
        profile.keyboard[size_t(Action::Jump)] = wheelUp;
        sample({90, wheelUp});
        check(ZoomDirection() == 1 && !Held(Action::Jump), "a held zoom key works while gameplay actions stay blocked");
        sample({}, {profile.gamepad[size_t(Action::ZoomOut)]});
        check(ZoomDirection() == -1, "a mapped controller button can hold zoom");
        profile.keyboard[size_t(Action::ZoomOut)] = 88;
        sample({wheelUp});
        check(WheelZoom(wheelUp, 1, true) == 0 && WheelZoom(wheelDown, 1, true) == -1,
              "gameplay wheel bindings suppress automatic zoom for their direction; noclip bindings do not");
        profile.keyboard[size_t(Action::Jump)] = p.keyboard[size_t(Action::Jump)];
        sample({profile.keyboard[size_t(Action::Jump)], 67});
        check(Take(&pad, Action::ReconClose, 0x400, 0), "a fresh C press closes the Binocucom by default");
        bentley->nF04 = -1;
        sample({profile.keyboard[size_t(Action::Jump)]});
        check(!Within(&pad, Action::Jump, 0x40, 0.25f), "jump presses during the camera view do not carry over on exit");
        sample({});
        sample({profile.keyboard[size_t(Action::Jump)]});
        check(Take(&pad, Action::Jump, 0x40, 0), "jump works on a fresh press after closing the camera");
        SetPoForced(nullptr, nullptr);
        pad.plo = nullptr;
    }
    g_pcinput.promptStyle = int(cane::input::PromptStyle::PlayStation);
    check(PromptGlyphFor('R').ch == 'R', "ordinary R1 prompt shows the sprint binding");
    {
        const PROMPTTEXTGLYPHS dartCue(720);
        const auto glyph = PromptGlyphFor('R');
        check(glyph.kind == PROMPTGLYPH::Glyph && glyph.ch == 'S', "dart tutorial shows the remapped Square icon");
        g_pcinput.fAlwaysOriginalPs = true;
        check(PromptGlyphFor('R').ch == 'R', "original icon preference keeps the retail prompt");
        g_pcinput.fAlwaysOriginalPs = false;
        profile.gamepad[size_t(Action::BentleyDart)] = -1;
        check(StrPromptFallbackText("Fire &2R&.").find("[Unbound]") != std::string::npos,
              "an unbound action displays its status in place of the old button icon");
        profile.gamepad[size_t(Action::BentleyDart)] = 2;
    }
    check(PromptGlyphFor('R').ch == 'R', "tutorial mapping is scoped to its own prompt");
    {
        // Every hint with a button (prompthints.h) shows the key of the action it teaches, whoever is in control.
        const auto hint = [](int id, char ch) { const PROMPTTEXTGLYPHS context(id); return PromptGlyphFor(ch).ch; };
        const auto pads = profile.gamepad;
        const auto basic = g_pcinput.gamepad;
        auto& pad3 = profile.gamepad;
        pad3[size_t(Action::SlyUppercut)] = 4;
        pad3[size_t(Action::BentleySpecial)] = 5;
        pad3[size_t(Action::BentleySwing)] = 0;
        pad3[size_t(Action::MurrayUppercut)] = 1;
        pad3[size_t(Action::DoubleJump)] = 3;
        pad3[size_t(Action::Paraglider)] = 4;
        pad3[size_t(Action::SlyPickpocket)] = 3;
        pad3[size_t(Action::CarryThrow)] = 5;
        pad3[size_t(Action::MurrayFlop)] = 4;
        pad3[size_t(Action::Photo)] = 1;
        check(hint(958, 'T') == 'L' && hint(964, 'S') == 'S' && hint(222, 'T') == 'L', "Sly's hints show his uppercut and attack keys");
        check(hint(693, 'T') == 'R' && hint(706, 'T') == 'R' && hint(2390, 'L') == 'L', "Bentley's hints show his special key");
        check(hint(886, 'S') == 'S' && hint(898, 'T') == 'O' && hint(902, 'O') == 'O' && hint(873, 'S') == 'L' && hint(913, 'S') == 'R',
              "Murray's hints show his uppercut, flop and throw keys");
        check(hint(293, 'R') == 'L' && hint(2509, 'R') == 'L' && hint(978, 'R') == 'R', "the paraglider and the run have their own keys");
        check(hint(294, 'X') == 'T' && hint(2801, 'X') == 'T' && hint(929, 'X') == 'T' && hint(792, 'X') == 'X',
              "the second jump shows the Double Jump key, a jump the Jump key");
        check(hint(973, 'O') == 'T' && hint(739, 'O') == 'O' && hint(1007, 'R') == 'O', "pickpocketing and the photo have their own keys");
        check(hint(1672, 'T') == 'T' && hint(2006, 'X') == 'X' && hint(3248, 'X') == 'X', "a vehicle's or Carmelita's hint shows the button's own action");
        // Ids that named a button in Sly 2 only are ordinary texts here.
        check(hint(753, 'R') == 'R' && hint(1465, 'R') == 'R' && hint(804, 'S') == 'S' && hint(1430, 'O') == 'O', "no cue is left on a Sly 2 text id");
        const std::string twice = "Hit &2X&. to jump, then &2X&. again";
        check(StrPromptHintGlyphs(twice, 938) == "Hit &2X&. to jump, then &2x&. again" && StrPromptHintGlyphs(twice, 929) == twice &&
              hint(938, 'X') == 'X' && hint(938, 'x') == 'T', "the double jump lesson shows both keys");
        // The pad taken (a talk, a code panel): the game reads the basic bindings.
        g_pcinput.gamepad[PCA_Cross] = 3;
        g_grfjoyt = 0;
        check(hint(1231, 'X') == 'T' && hint(958, 'T') == 'L', "a locked pad's prompt shows the basic binding, a lesson its action");
        g_grfjoyt = 3;
        check(hint(1231, 'X') == 'X', "with the pad free the prompt shows the action's key");
        profile.enabled = false;
        check(hint(958, 'T') == 'T' && hint(913, 'S') == 'S' && hint(792, 'X') == 'T' && hint(938, 'X') == 'T' && StrPromptHintGlyphs(twice, 938) == twice,
              "without Advanced Input Mapping every hint shows the basic binding");
        profile.enabled = true;
        profile.gamepad = pads;
        g_pcinput.gamepad = basic;

        using namespace sly3hint;
        std::vector<short> aid;
        for (auto [pid, c] : {std::pair{c_aidSly, std::size(c_aidSly)}, {c_aidBentley, std::size(c_aidBentley)},
                              {c_aidMurray, std::size(c_aidMurray)}, {c_aidOther, std::size(c_aidOther)}}) {
            check(std::is_sorted(pid, pid + c), "a list of hints is ascending");
            aid.insert(aid.end(), pid, pid + c);
        }
        std::sort(aid.begin(), aid.end());
        check(std::adjacent_find(aid.begin(), aid.end()) == aid.end(), "a hint speaks to one character only");
        bool fMapped = true, fHeld = true;
        for (short id : aid) fMapped &= sly3ids::IdUsaOfEurope(sly3ids::IdEuropeOfUsa(id)) == id;
        for (const HINTBUTTON& h : c_ahintbutton) fHeld &= std::binary_search(aid.begin(), aid.end(), h.id);
        check(fMapped, "every hint has its text on the European and Korean discs");
        check(fHeld, "a button of its own belongs to a listed hint");
    }
    {
        const PROMPTTEXTGLYPHS turretCue(3386);
        check(PromptGlyphFor('R').ch == 'S', "turret hint shows the mapped fire button");
        check(StrPromptButtonWords("Tryk på L3 tasten") == "Tryk på &2{&. tasten" &&
              StrPromptButtonWords("L3-Taste, R3-Taste") == "&2{&.-Taste, &2}&.-Taste" &&
              StrPromptButtonWords("AL3 L33 &2L&.") == "AL3 L33 &2L&.", "the words L3 / R3 become stick-press glyphs");
    }
    LO forcedOwner;
    forcedOwner.SetField(0, 0x154, 8);
    pad.plo = &forcedOwner;
    sample({});
    pad.grfbtnPrev = 0;
    pad.grfbtn = HeldButtons(&pad, 0, 8);
    StampPadctl(&pad);
    check((pad.grfbtn & 8) && Take(&pad, Action::BentleyDart, 8, 0), "script-forced held and pressed buttons survive advanced mode");
    check(!Take(&pad, Action::BentleyDart, 8, 0), "forced presses are consumed once");
    pad.plo = nullptr;
    sample({});
    check(Binding(PCA_Triangle, false) == g_pcinput.keyboard[PCA_Triangle],
          "unclassified Triangle uses the basic keyboard binding in advanced mode");
    const int basicTriangle = g_pcinput.keyboard[PCA_Triangle];
    g_pcinput.keyboard[PCA_Triangle] = wheelUp;
    profile.keyboard[size_t(Action::Jump)] = wheelUp;
    check(Binding(PCA_Triangle, false) == -1, "a wheel action does not also activate a basic fallback binding");
    sample({wheelUp});
    check(Take(&pad, Action::Jump, 0x40, 0), "wheel binding produces a press");
    sample({wheelUp});
    check(Take(&pad, Action::Jump, 0x40, 0), "scrolling again on the next frame produces another press");
    sample({wheelDown});
    check(!Held(Action::NoclipAscend), "noclip bindings are inactive during normal gameplay");
    g_pcinput.keyboard[PCA_Triangle] = basicTriangle;
    pad.grfbtnPrev = 0;
    pad.grfbtn = HeldButtons(&pad, 0x10, 0);
    StampPadctl(&pad);
    check((pad.grfbtn & 0x10) && GrfPadctlTakePressed(&pad, 0x10, 0) && !GrfPadctlTakePressed(&pad, 0x10, 0),
          "the basic Triangle press remains usable and is consumed once");
    check(VehicleWeaponAction(0x80) == Action::VehiclePrimary && VehicleWeaponAction(0x0A) == Action::VehicleSecondary,
          "RC tank turret and flame burst use the primary and secondary bindings");
    LO turret;
    g_acls[S3CID(0x45)].cid = S3CID(0x45);
    g_acls[S3CID(0x45)].cidLast = S3CID(0x45) + 1;
    turret.pcls = &g_acls[S3CID(0x45)];
    pad.plo = &turret;
    const int fireKey = profile.keyboard[size_t(Action::TurretFire)];
    const int sprintKey = profile.keyboard[size_t(Action::Sprint)];
    check(Binding(PCA_R1, false, &turret) == fireKey, "turret R1 projects the fire binding into raw script input");
    sample({fireKey});
    check((HeldButtons(&pad, 0, 0) & 8) != 0, "turret fire reaches scripts that check held R1");
    sample({fireKey});
    check((HeldButtons(&pad, 0, 0) & 8) != 0, "holding turret fire continues firing across frames");
    sample({sprintKey});
    check((HeldButtons(&pad, 0, 0) & 8) == 0, "sprint does not fire the turret");
    SetPoForced(nullptr, &turret);
    profile.keyboard[size_t(Action::ZoomIn)] = wheelDown;
    profile.keyboard[size_t(Action::ZoomOut)] = wheelUp;
    sample({wheelUp});
    check(WheelZoom(wheelUp, 2, true) == -2 && ZoomDirection() == 0,
          "turret zoom follows the shared wheel binding and overrides automatic zoom");
    sample({wheelDown});
    check(WheelZoom(wheelDown, 1, false) == 1, "turret wheel binding works with automatic zoom disabled");
    sample({}, {profile.gamepad[size_t(Action::ZoomIn)]});
    check(ZoomDirection() == 1, "turret shares the controller zoom binding with the Binocucom");
    SetPoForced(nullptr, nullptr);
    LO chopper;
    g_acls[S3CID(0x32)].cid = S3CID(0x32);
    g_acls[S3CID(0x32)].cidLast = S3CID(0x32) + 1;
    chopper.pcls = &g_acls[S3CID(0x32)];
    chopper.oid = kRcChopperOid;
    pad.plo = &chopper;
    profile.keyboard[size_t(Action::RcBomb)] = 72;
    profile.keyboard[size_t(Action::RcFire)] = 74;
    profile.gamepad[size_t(Action::RcBomb)] = 3;
    check(Binding(PCA_Cross, false, &chopper) == 72 && Binding(PCA_Square, false, &chopper) == 74,
          "story chopper raw inputs resolve to RC bomb and gun bindings");
    sample({72});
    check((HeldButtons(&pad, 0, 0) & 0xC0) == 0x40 && GrfPadctlTakePressed(&pad, 0x40, 0),
          "the RC bomb binding reaches the script as held and pressed Cross");
    sample({74});
    check((HeldButtons(&pad, 0, 0) & 0xC0) == 0x80, "the RC gun binding reaches the script as held Square");
    sample({}, {3});
    check((HeldButtons(&pad, 0, 0) & 0xC0) == 0x40, "remapped controller bombs reach story scripts");
    check(ForButton(&chopper, PCA_R2) == Action::RcUp && ForButton(&chopper, PCA_L2) == Action::RcDown &&
          ForButton(&chopper, PCA_R3) == Action::RcCamera, "the chopper uses its own flight and camera bindings");
    profile.enabled = false;
    check(Binding(PCA_Cross, false, &chopper) == g_pcinput.keyboard[PCA_Cross],
          "basic mode retains the original RC input");
    profile.enabled = true;
    LO showdownTank;
    showdownTank.pcls = &g_acls[S3CID(0x32)];
    showdownTank.oid = 72886;
    pad.plo = &showdownTank;
    profile.keyboard[size_t(Action::VehiclePrimary)] = 76;
    profile.gamepad[size_t(Action::VehiclePrimary)] = 3;
    sample({76});
    check(Binding(PCA_R1, false, &showdownTank) == 76 && (HeldButtons(&pad, 0, 0) & 8) != 0,
          "Tank Showdown projects the primary weapon binding onto its scripted cannon input");
    sample({sprintKey});
    check((HeldButtons(&pad, 0, 0) & 8) == 0, "sprint does not fire the Tank Showdown cannon");
    float left = 0.0f, right = 0.0f;
    SetPoForced(nullptr, &showdownTank);
    sample({81, 69});
    check(TankTrackAxes(left, right) && left == 1.0f && right == 1.0f, "Q and E drive both tracks forward");
    sample({65, 68});
    check(TankTrackAxes(left, right) && left == -1.0f && right == -1.0f, "A and D reverse both tracks");
    sample({87});
    check(TankTrackAxes(left, right) && left == 1.0f && right == 1.0f, "W alone drives both tracks forward");
    sample({83});
    check(TankTrackAxes(left, right) && left == -1.0f && right == -1.0f, "S alone reverses both tracks");
    sample({87, 83});
    check(TankTrackAxes(left, right) && left == 0.0f && right == 0.0f, "opposing shared inputs cancel");
    sample({87, 65});
    check(TankTrackAxes(left, right) && left == -1.0f && right == 1.0f, "an individual track can override the shared input");
    profile.keyboard[size_t(Action::TankBothForward)] = 88;
    sample({88});
    check(TankTrackAxes(left, right) && left == 1.0f && right == 1.0f, "the shared forward input can be remapped");
    profile.keyboard[size_t(Action::TankLeftForward)] = 90;
    profile.gamepad[size_t(Action::TankRightReverse)] = 3;
    sample({90}, {3});
    check(TankTrackAxes(left, right) && left == 1.0f && right == -1.0f, "remapped tracks can drive in opposite directions");
    left = right = 0.5f;
    sample({90, 65});
    check(TankTrackAxes(left, right) && left == 0.0f && right == 0.5f,
          "opposing binds cancel on one track while the other keeps its analog input");
    profile.enabled = false;
    check(!TankTrackAxes(left, right), "basic mode retains the original tank controls");
    profile.enabled = true;
    SetPoForced(nullptr, nullptr);
    check(!TankTrackAxes(left, right), "tank track bindings only apply to the tank");
    pad.plo = nullptr;
    {
        std::ofstream out(input::profilePath(dir));
        out << R"({"version":1,"enabled":true,"actions":{"sprint":{"keyboard":70}}})";
    }
    const auto partial = input::load(dir);
    check(partial.enabled && partial.keyboard[size_t(Action::Sprint)] == 70 &&
          partial.keyboard[size_t(Action::ZoomIn)] == wheelUp && partial.gamepad[size_t(Action::Sprint)] == 5 &&
          partial.keyboard[size_t(Action::TankLeftForward)] == 81,
          "partial profiles retain saved overrides and use the preset for missing bindings");
    {
        std::ofstream out(input::profilePath(dir));
        out << R"({"version":999,"enabled":true})";
    }
    check(input::load(dir).readOnly && !input::load(dir).enabled,
          "future profile versions are preserved and use basic controls");
    {
        std::ofstream out(input::profilePath(dir));
        out << "invalid json";
    }
    check(input::load(dir).readOnly && !input::load(dir).enabled,
          "damaged profiles safely fall back without overwriting the file");
    std::filesystem::remove_all(dir);
    {
        auto scene = std::make_unique<SCENE>();
        ALO glow;
        const auto oldClass = g_acls[0x80];
        g_acls[0x80].cid = 0x80;
        glow.pcls = &g_acls[0x80];
        auto& root = *glow.axf.emplace_back(std::make_unique<XF>());
        root.matWorld = glm::mat4(1.0f);
        root.matWorld[3] = {23, 45, 67, 1};
        auto& entry = scene->aglobset.emplace_back();
        entry.pglobset = std::make_shared<GLOBSET>();
        entry.pglobset->aglob.emplace_back();
        entry.amatGlob.resize(1);
        entry.apxfOwner.push_back(&root);
        CAMERA cam;
        cam.fMat = true;
        cam.pos = {100, 50, 20};
        PlaceSkiesAtCamera(*scene, {&glow}, cam);
        const glm::mat4 first = entry.amatGlob[0];
        check(glm::distance(glm::vec3(first[3]), glm::vec3(850, 50, 20)) < 0.01f && first[1].y < 0 &&
              first[2].z > 0 && !entry.fBounds, "Guru glow faces the camera independently of the model");
        cam.mat[0] = {0, 1, 0};
        cam.mat[1] = {-1, 0, 0};
        cam.fovY = 75;
        MoveSkies(*scene, {&glow}, glm::vec3(0), cam);
        const glm::mat4 second = entry.amatGlob[0];
        check(glm::distance(glm::vec3(second[3]), glm::vec3(100, 800, 20)) < 0.01f &&
              second[1].x > -first[1].y && root.matWorld[3].x == 23,
              "second viewport rebuilds glow orientation and FOV without moving the actor");
        g_acls[0x80] = oldClass;
    }
    // The China handoff keeps the entire team in the scene. Exercise SCPT
    // 0x13 through its real controller table, including a repeated selection.
    {
        auto world = std::make_unique<SW>();
        ALO guru, link;
        for (int cid : {sly3::CID_SO, sly3::CID_PO, sly3::CID_GURU, 0x7A}) {
            g_acls[cid].cid = cid;
            g_acls[cid].cidLast = sly3::gen::aclass[cid].cidLast;
        }
        guru.pcls = &g_acls[sly3::CID_GURU];
        guru.oid = 29;
        slyObject.oid = 24;
        bentleyObject.oid = 25;
        SetPlayer0Character3(world.get(), &slyObject);
        SetPlayer0Character3(world.get(), &bentleyObject);
        check(NPoEnabled(&slyObject) == 0 && NPoEnabled(&bentleyObject) == 1,
              "switching to Bentley retires Sly's pad while Sly is still present");
        PODATA* data = PpodataFromLo(&bentleyObject);
        PADCTL* old = data ? data->ppadctl : nullptr;
        if (old) { old->uJoy = 1.0f; old->grfbtn = 8; }
        SetPlayer0Character3(world.get(), &guru);
        SetPlayer0Character3(world.get(), &guru);
        check(old && old->nControl == 0 && old->uJoy == 0 && old->grfbtn == 0 &&
              NPoEnabled(&slyObject) == 0 && NPoEnabled(&guru) == 1 && PloPoCurrent(world.get()) == &guru,
              "only the Guru retains input after the script hands over control");
        ALO mount;
        mount.pcls = &g_acls[S3CID(0x38)];
        GUARD* guard = PguardNew(&mount);
        JOBRIDE3 ride;
        ride.pguard = guard;
        ride.ploRider = &guru;
        g_psw = world.get();
        PADCTL* riderPad = PpadctlOfSo3(&guru);
        if (riderPad) riderPad->uJoy = 1.0f;
        ride.GiveRiderPad();
        check(riderPad && riderPad->uJoy == 0 && NPoEnabled(&guru) == 0 && NPoEnabled(&mount) == 1 &&
              PloPoCurrent(world.get()) == &mount, "mount takes exclusive input and clears the rider's motion");
        ride.Release();
        check(NPoEnabled(&guru) == 1 && NPoEnabled(&mount) == 0 && PloPoCurrent(world.get()) == &guru,
              "dismount restores the Guru's input");
        ResetGuards();
        SetPlayer0Character3(world.get(), &slyObject);
        check(NPoEnabled(&slyObject) == 1 && NPoEnabled(&guru) == 0 && NPoEnabled(&bentleyObject) == 0,
              "handing control back to Sly leaves both companions scriptable");
        if (PADCTL* player = PpadctlOfSo3(&slyObject); sly && player) {
            const bool advanced = profile.enabled;
            profile.enabled = false;
            sly->nF04 = 1;
            sly->nF20 = 1;
            check(!PlayerReconActive(), "a scripted talk never claims the touch triggers");
            auto& players = world->mpcidaplo[S3CID(0x35)];
            players.push_back(&slyObject);
            OpenBinocPanel3(&slyObject, 1, &bentleyObject);
            check(FCutsceneActive(), "a real Binocucom call keeps its skip gesture");
            ShutBinocPanel3(&slyObject);
            sly->nF20 = 0;
            OpenBinocPanel3(&slyObject, 0, nullptr);
            check(!FCutsceneActive(), "Sly keeps touch controls with the recon frame open");
            CloseBinocPanel3(&slyObject);
            check(!FCutsceneActive(), "closing recon never claims the skip gesture");
            ShutBinocPanel3(&slyObject);
            players.pop_back();
            check(PlayerReconActive() && ForPromptButton(PCA_R1) == Action::Photo,
                  "Sly owns the manual Binocucom and its shutter after a character switch");
            sly3::BinocTouchZoom zoom;
            auto bindings = PcInputDefaults().gamepad;
            // A controller profile can reuse a trigger on a face button or R3.
            bindings[PCA_Cross] = bindings[PCA_L2];
            bindings[PCA_R3] = bindings[PCA_R2];
            ClearPadctl(player);
            player->grfbtnPrev = 0;
            for (int trigger : {PCA_R2, PCA_L2}) {
                GLFWgamepadstate touch{};
                touch.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = trigger == PCA_L2 ? 1.f : -1.f;
                touch.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = trigger == PCA_R2 ? 1.f : -1.f;
                zoom.update(true, PlayerReconActive(), touch);
                player->grfbtn = 0;
                for (auto [action, mask] : {std::pair{PCA_Cross, BTN_Cross}, {PCA_R3, BTN_R3},
                                            {PCA_L2, BTN_L2}, {PCA_R2, BTN_R2}, {PCA_R1, BTN_R1}})
                    if (FPadBindingHeld(touch, bindings[action])) player->grfbtn |= GrfbtnPs2FromLibpad(mask);
                StampPadctl(player);
                UpdateActorBinoc(sly, 0x4F0);
                check(-touch.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] == (trigger == PCA_R2 ? 1.f : -1.f) &&
                      !player->grfbtn && !Within(player, Action::Photo, 0xFA, 0) && sly->nF04 == 1,
                      "Sly zooms without taking a photo or closing the Binocucom through a trigger alias");
            }
            // A face button still provides an exit with R3 aliased to zoom.
            GLFWgamepadstate close{};
            close.buttons[GLFW_GAMEPAD_BUTTON_Y] = GLFW_PRESS;
            zoom.update(true, PlayerReconActive(), close);
            player->grfbtn = FPadBindingHeld(close, bindings[PCA_Triangle]) ? GrfbtnPs2FromLibpad(BTN_Triangle) : 0;
            StampPadctl(player);
            check(Take(player, Action::ReconClose, 0x410, .25f),
                  "Triangle can close even in photo-ready mode when R3 shares a trigger");
            bindings = PcInputDefaults().gamepad;
            close = {};
            close.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_THUMB] = GLFW_PRESS;
            zoom.update(true, PlayerReconActive(), close);
            player->grfbtn = FPadBindingHeld(close, bindings[PCA_R3]) ? GrfbtnPs2FromLibpad(BTN_R3) : 0;
            StampPadctl(player);
            UpdateActorBinoc(sly, 0x4F0);
            check(sly->nF04 == -1 && !PlayerReconActive(), "a fresh R3 still closes Sly's Binocucom");
            profile.enabled = advanced;
        }
        EnablePo(world.get(), &slyObject, 0);
        ResetPos(world.get());

        link.pcls = &g_acls[0x7A];
        link.oid = 7832;
        link.fInWorld = true;
        link.fRemoved = false;
        link.paloParent = &slyObject;
        check(JtlDescFromLo(&link) == JTL_Ride && FSafeTargetReattach(&link),
              "the scripted leap can attach to Sly's back");
        SetRideRider3(&link, &guru);
        check(sly3::PloLinkRider3(&link) == &guru, "a link on a player retains its rider");
        SetRideRider3(&link, nullptr);
        link.fRemoved = true;
        check(!sly3::PloLinkRider3(&link) && !FSafeTargetReattach(&link),
              "a released and removed link is unavailable for another leap");
    }
    if (bentley) {
        // Holland 3216 [4] issues the script close while using the dart scope.
        g_acls[sly3::CID_PLAYER].cidLast = sly3::gen::aclass[sly3::CID_PLAYER].cidLast;
        const auto hooks = g_scpthooks3;
        InstallBinocCam3();
        bentley->nF20 = 0;
        bentley->nF04 = 1;
        g_scpthooks3.pfnCloseBinoc(&bentleyObject);
        check(bentley->nF04 == 2, "a script close exits Bentley's active dart view");
        UpdateBinoc(bentley);
        check(bentley->nF04 == -1, "the native scope finishes closing before the handoff");
        g_scpthooks3 = hooks;
    }
    ResetSteps();
    std::printf("Action input: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
