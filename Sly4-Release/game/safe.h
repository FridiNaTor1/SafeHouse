#pragma once
// The episodes' safes: the vault in each hub (the entity class "Safe", 0x0026b78d: SafeA, Japan Village's
// INST_Safe1 with the treasure SafeTreasureC_HUB; England / West / IceAge / Arabia have theirs), opened with the
// episode's clue bottles by turning its three gears. Ported from the EBOOT:
// - the definition (FUN_001e6b18 / FUN_001e6300 -> FUN_001e5170, 0x1e0 bytes, vtable 0xb18110): the gear parts
//   STATIC_SmallGear / MidGear / BigGear (h_ca9b378e / h_07ab8180 / h_caf309b3), their glows (h_00f161a9 / da59999b /
//   4b3b3ece), arrow glows (h_a4c980a9 / f86846f7 / a3bb4824), the door's arrow glow (h_1f114a8a), the tolerance
//   h_16dd189a (degrees around 0 / 360), CameraOffset / CameraFOV / the camera's blend h_462137c5, the time h_ca7ea426,
//   SpawnDelayTime, each gear's ease h_19c09dde / c55ef4eb / 6af36019 (a fraction a frame), SoundBank, the clicks
//   (h_db732e22 / 5977f5af / db1b5bfd), the confirms (h_cd553c2a / 3b15e5b7 / ccfd6a05), SoundReset, SoundOpen, the
//   timer HUD h_8dac3405 ("Timer"), the prompt HUD h_07e04656 ("RightButtonAction"), the turn speed h_3ef33b23
//   (degrees a frame at a full input); the instance record (FUN_001e6d78): the treasure h_06556689, SpawnEntityOffset
//   (0xc88e4511), the open script h_675c8395 (Japan_OpenSafe: GiveAward JapanSafe).
// - the entity (FUN_001e5cd8, 0x270 bytes, vtable 0xb18158): the gears' parts found by name (FUN_001e57e8; the glows
//   hidden), random start angles, the sounds; FUN_001e5398: closed (state 0, SafeA_Idle_Closed, new random angles: the
//   big gear 300 .. 330, the mid one -290 .. -70, the small one 430 .. 650; the glows and HUDs off).
// - its Interact component (CompInteract_SafeA, NoReuse): FUN_002df198 (the episode manager at a level's start) binds the
//   one named INST_Safe1 (0x8624af0b): the use test FUN_002e74c8 (the episode's bottles collected >= its count, else
//   the box $SAFE_MESSAGE01), the state change FUN_002e7588 (the component's state into the episode's safe bits);
//   available, or disabled when the save has it opened (3).
// - the use (FUN_002b72dc -> vf 0xf8 FUN_001e8ab0): the camera at CameraOffset in the safe's frame (FOV, blended in),
//   the user hidden, the guards held (FUN_0048a088), the timer HUD up, the control pool {left stick, right stick, tilt},
//   gear 0, the time h_ca7ea426, a control drawn from the pool, state 1.
// - the frame (vf 0x10 FUN_001e79a8): while the component is active (2): state 0 spins the gears round; state 1: the
//   timer ("%2.2f", re-shown each second from Entity.Safe.CountDownBeepStartTime: the .Scroll beep), the prompts
//   (FUN_001e77c8: "$LSTICK_LR_ANIM $STR_ROTATE" / "$RSTICK_LR_ANIM $STR_ROTATE" in RightButtonAction, the tilt:
//   FX_PS3Controller), the gear's glow, the control turns it (FUN_001e7588: speed x the stick, or minus speed x the
//   tilt's x from the SIXAXIS's 0.25 s mean, normalised), a click every 5 degrees, wrapped at +-360; inside the
//   tolerance of 0 / 360: the confirm, the arrow glow, the gear at 0, the next gear with a control drawn from the pool;
//   after the third: state 2, SafeA_Open_A, "Open" to the open script. Time out: SoundReset, closed again (the user let
//   go, FUN_002b7704). State 2 past SpawnDelayTime: SoundOpen, the gears reset, closed, the treasure spawned at
//   SpawnEntityOffset, the use done (FUN_002b719c: disabled -> SafeA_Idle_Open, the save's safe 3).
//   Every frame: each gear's shown angle eases to its target (h_19c09dde ... a frame) and turns its part about the axis.
// - the end (vf 0xfc FUN_001e9050): the camera popped, the user shown, the guards let go.
#include <array>
#include <functional>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"

namespace cane::sly4 {

class Teleporters;

class Safes {
public:
    // the user's input this frame (FUN_001e7588's pad: the analog values FUN_0045b180 0 / 2, the SIXAXIS)
    struct Input {
        float leftX = 0, rightX = 0;   // -1 .. 1, right positive
        bool sixaxis = false;          // a SIXAXIS reading (game/motion.h, the gyro / stick / mouse as the pad's tilt)
        float accel[3]{0, -1, 0};      // that reading in g (x right, y = -1 at rest, z towards the player)
        // where the reading comes from: a gyro pad shows the original's FX_PS3Controller, the stick / the mouse
        // their hint (tiltPrompt) in the prompt HUD instead
        bool gyro = false;
        std::string tiltPrompt;
    };
    struct Host {
        world::World* world = nullptr;
        std::function<void(const std::string&)> trace;
        std::function<float()> unit;                               // the game's generator ([0, 1])
        std::function<void(const std::string& sound)> sound;       // a 2D bank sound (".SafeClick_01")
        std::function<bool()> canOpen;                             // FUN_002e74c8's test (the episode's bottles)
        std::function<void()> refused;                             // its box ($SAFE_MESSAGE01)
        std::function<void(const std::string& def, const world::Mat4& at, int seat)> spawn;   // the treasure
        std::function<void(const std::string& script)> openScript; // "Open" to the open script (its award)
        std::function<void(int state)> saveState;                  // FUN_002e7588 (3: opened)
        std::function<void(bool held)> holdWorld;                  // FUN_0048a088: the guards held while it plays
        std::function<void(int seat, bool visible)> showUser;      // the user's character shown / hidden (vf 0x58)
        std::function<ape::XmbNode(const std::string& entity)> instanceRecord;   // its <instances> entry (FUN_001e6d78)
        std::function<void()> tiltRecentre;                        // a tilt gear drawn: the gyro's level := now
    };
    // the level's safes (after the iProps are adopted: INST_Safe1 is one); `opened`: the episode's safe state is 3
    void Load(Host host, Teleporters& interact, bool opened);
    void Clear() { m_safes.clear(), m_active = -1; }
    bool Has(const std::string& name) const { return find(name) >= 0; }
    // FUN_002b72dc for a safe: the use test, then "active" and vf 0xf8; false: not used (the box shown)
    bool Use(const std::string& name, int seat, const world::Mat4& camera, float fov);
    bool Active() const { return m_active >= 0; }
    int Seat() const { return m_seat; }
    // the user's input for this frame (the job's input code, before the use state clears it)
    void Feed(const Input& in) { m_in = in, m_fed = true; }
    // one frame (every safe: the gears' ease; the active one: FUN_001e79a8)
    void Update(float dt);
    // the safe's camera while one is used (blended in from the view at the use)
    bool Camera(world::Mat4* out, float* fov) const;
    // (the debug menu / tests) the active safe's gear angles: shown, target
    bool GearAngles(int i, float* shown, float* target) const;

private:
    struct Gear {
        std::string part, glow, arrow;   // the part names (STATIC_BigGear, Static_BigGearGlow, Static_BigGearArrowGlow)
        std::vector<int> parts;          // the entity's parts that are this gear (its node and the ones under it)
        std::vector<world::Mat4> rest;   // their locals as placed
        world::Mat4 node, parent;        // the gear node's and its parent's transforms as placed (World::PartsUnderNode)
        float shown = 0, target = 0, start = 0;
        float ease = 0.05f;
        std::string click, confirm;
    };
    struct Safe {
        std::string name;
        int entity = -1;
        int state = 0;                   // the entity's state 0 closed, 1 dialling, 2 opened (vf 0x1c / 0x20)
        float stateTime = 0;
        Gear gears[3];                   // 0 big, 1 mid, 2 small (+0x1bc / 0x1c0 / 0x1c4)
        std::string doorArrow;           // Static_Door_TopArrowGlow
        float tolerance = 8;             // h_16dd189a
        float camOffset[3]{0, 0.85f, -1.9f};
        float camFov = 55, camBlend = 0.5f;
        float time = 30, spawnDelay = 1, speed = 4;
        std::string reset, open;         // SoundReset, SoundOpen
        std::string timerHud, promptHud;
        std::string treasure, openScript;
        float spawnOffset[3]{0, 0, 0};
        // the dial (+0x224 timer, +0x22c the gear, +0x230 its control, +0x1a8 the control pool, +0x234 / 0x235)
        float timer = 0;
        int gear = -1, control = -1;
        std::vector<int> pool;
        bool promptChanged = false, promptShown = false;
        std::string promptText;          // the text shown (the tilt's hint follows its source)
        bool tiltHud = false;
    };
    int find(const std::string& name) const;
    void setPart(Safe& s, const std::string& part, bool visible);
    void applyGear(Safe& s, Gear& g);
    void close(Safe& s, bool reset);   // FUN_001e5398
    void resetGears(Safe& s);          // FUN_001e70d0
    int drawControl(Safe& s);          // the pool's random pick (removed from it)
    void prompts(Safe& s);             // FUN_001e77c8
    float turn(const Safe& s, float target) const;   // FUN_001e7588
    void end(Safe& s);                 // vf 0xfc FUN_001e9050
    float randomUnit() const { return m_host.unit ? m_host.unit() : 0.5f; }
    void trace(const std::string& l) const {
        if (m_host.trace) m_host.trace(l);
    }

    Host m_host;
    Teleporters* m_interact = nullptr;
    std::vector<Safe> m_safes;
    int m_active = -1, m_seat = 0;
    Input m_in;
    bool m_fed = false;
    std::vector<std::pair<double, std::array<float, 3>>> m_tilt;   // the SIXAXIS samples (FUN_0046428c's 0.25 s mean)
    double m_clock = 0;
    // the camera: the view at the use, the safe's, the blend's time
    world::Mat4 m_fromCam, m_toCam;
    float m_fromFov = 55, m_toFov = 55, m_camTime = 0, m_camBlend = 0.5f;
};

}  // namespace cane::sly4
