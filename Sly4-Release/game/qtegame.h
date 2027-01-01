#pragma once
// The QTE minigame: Pretty in Pinker's "Play Dance MiniGame!" (the top-level goal h_7a6e6b01), ported from
// the EBOOT.
//   goal     FUN_0033a520 (via FUN_00322d88) parses the goal into a 0xb50 object (ctor FUN_00339bb0, vtable 0xb1f078; the
//            settings at +0xa20). The base minigame goal's vf 0x328bf0 creates the minigame in state 4 (vf 0x6c
//            0x33b91c: FUN_003d3704(world, settings, 0x7719a548, goal), installed with FUN_0047c550 at GameApp
//            +0x1281f4); its message handler 0x328a04: 0xd from the minigame completes the goal, 0xe fails it
//   object   0x200 bytes, vtable 0xb20678 (base FUN_0047c5f8 / 0xb21bc0: the state machine FUN_0045cac0, the lifetime
//            director param[8] from LifetimeScript, 0x490ba0 / 0x490e60)
//   start    FUN_003d3fd0: every sound released (FUN_00449970), the mood high (2), the event states cleared, the groups'
//            records (+0x170), the last button event (+0x1e8); the player switched to the settings' character
//            (FUN_00488138: MadameMurrayIGC) and held (+0xb8 |= 0x40000000, vf 0xb0(1)); the music's stream opened
//            paused (BGMusic); the HUD DanceMenu (0x56c50372) shown with its parts (FUN_004a5b68: the anchor
//            0x33977211 and the triangle / square / circle / cross rows 0x330a7e73..76); one copy of
//            STATIC_DanceMenuT / X / O / S (FUN_0058025c) per button event, run by DanceButton_*_Lifetime (Gold*: a
//            group's)
//   frame    FUN_003d75a8 (state 1): the music started once the streams are ready (FUN_00443ee0; OnStartMusic, the
//            mood's start, FUN_003d7408), the timer max(itself, the stream's position) (+dt before the music), the
//            player's health at 0 fails (FUN_004653dc), the pad (FUN_003d7310), the DanceMenu pulse on each whole second
//            (+ BeatOffset; DanceMiniGame_OnBeat), the button copies placed on their rows (Mechanic.QTEGame.*), the
//            events activated (FUN_003d6c18) and run (FUN_003d5ee8); a press with no button: a miss (FUN_003d54d8(-1)).
//            State 2 (after the last event): after the end delay the buttons and the HUD go and the screen fades out
//            (FadeOutTime); state 3: faded, the goal's success (FUN_004653a4 / FUN_00482d34) and a 0.25 s fade in
//   events   button: active from its time - h_845b099b, hit in [time - h_ec216027, time + h_ec216027] by its button
//            alone (FUN_003d58e8: inputSuccess, heal h_07d1ddf0, its anim or its group's, buttonSuccess /
//            rewardButtonSuccess, the streak's combo state), else a miss (FUN_003d54d8: inputFail, damage
//            h_30f444c4, its bad anim, buttonFail); sequence: the good or bad IGC by the health ratio against its
//            threshold (FUN_003d6c18; onSequenceStart, the in-game sequence h_603299ca held), at its end the heal
//            h_b16c2a48 (FUN_003d5cc8). Groups (h_eb697ab0, the gold buttons): every one hit plays the group's anim
//            (rewardSeqSuccess), one missed fails the group and shows the events whose h_b4a2d71c names it (FUN_003d5100)
//   mood     the first idle (low 0.3 / med 0.6 / high 1.0) whose threshold the health ratio is under: the player's idle
//            and From<X>To<Y>Mood (FUN_003d4c70)
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "world/world.h"
#include "xmbl.h"

namespace ape { class Director; }

namespace cane::sly4 {

class Player;

class QteGame {
public:
    static constexpr uint32_t kElement = 0x7a6e6b01u;   // the goal kind
    struct Host {
        world::World* world = nullptr;
        Player* player = nullptr;
        std::function<world::Entity*()> playerEntity;
        std::function<ape::Director*(const std::string& script)> startScript;   // the lifetime, DanceMiniGame_OnBeat
        // a director with "This" bound to an entity (the button copies' lifetimes); is it still running
        std::function<ape::Director*(const std::string& script, int entity)> startBound;
        std::function<bool(ape::Director*)> running;
        std::function<ape::Director*(const std::string& script)> startIgc;      // FUN_0046c3d8: the IGC queued
        std::function<bool(ape::Director*)> igcBusy;    // FUN_0042c22c / FUN_0046c770: running or still queued
        std::function<bool()> blocked;                  // an IGC queued (GameApp +0x128214)
        std::function<void(const std::string& sequence, bool paused)> pauseSequence;   // FUN_0042be98
        std::function<void(const std::string& sequence)> endSequence;                  // FUN_0042c00c
        std::function<void(float seconds, bool toBlack)> fade;   // FUN_00468c60 (GameApp +0x128290)
        std::function<bool()> fading;                             // its +0x1282a0 bit 30
        std::function<void()> complete;   // msg 0xd: the goal's element done
        std::function<void()> failed;     // msg 0xe: the goal fails (its msgFail)
        std::function<void()> meter;      // FUN_0047bc60: the player's meter shows the health
        // (the shake) the camera manager's animated camera (GameApp +0x1281e0 vf 200; loop: EndState loop), its
        // clip over (FUN_000d8760), the player's anim speed (FUN_00276e4c)
        std::function<bool(const std::string& clip, bool loop)> playCamera;
        std::function<bool()> cameraDone;
        std::function<void(float speed)> animSpeed;
        std::function<float(const char* name, float fallback)> tuning;
        std::function<void(const std::string&)> trace;
    };
    void Start(const ape::XmbNode& element, Host host);   // FUN_003d3fd0
    void Stop();                                          // FUN_003d4934
    bool Active() const { return m_active; }
    // pressed / held: the original's pad bits (0x80 Cross, 0x40 Circle, 0x20 Square, 0x10 Triangle)
    // the SIXAXIS's accelerometer channels this frame (FUN_0045b180 0x12..0x14: game::tilt::ShakeInput, a gyro pad's
    // accelerometer or the stick / mouse fallbacks), for the shake step
    void Update(float dt, uint32_t held, uint32_t pressed, const float sixaxis[3]);   // FUN_003d75a8 (msg type 2, dt)
    // the shake step is up (the prompt for the active shake input: job.cpp)
    bool Shaking() const { return m_active && m_shakeActive; }

private:
    struct Event {   // the 0x4c record (FUN_0033a520)
        int type = 0;            // [0] 0 button, 1 shake, 2 sequence, 3 / 4 / 5 / 6 the others
        float time = 0;          // [1] StartTime + the time offset h_5e29e81f
        int group = -1;          // [2] h_b6f597cb
        int altGroup = -1;       // [3] h_b4a2d71c: shown only once that group failed
        int button = 0;          // [4] button: 0 triangle, 1 cross, 2 circle, 3 square
        float threshold = 0;     // [4] sequence: the health ratio for the good IGC
        std::string good, bad;   // [5] / [6] the anims (button) or the IGCs (sequence)
        float heal = 0;          // [7] sequence: h_b16c2a48
        float appear = 0, open = 0, close = 0;   // [7] / [8] / [9] button: time - appear, time -/+ the window
        std::string name;        // [4] types 3 / 4: a director / a lifetime state
        bool enable = false;     // [4] type 6
        // type 1, the shake (FUN_0033a520): [4] h_3be02df7 the anim at the first shake, [5] h_a3da62b5 the anim at the
        // start, [6] h_97a319b0 the camera at the start, [7] h_3f79c61c its loop, [8] h_97fad54f the camera at the end
        // (none: the in-game sequence goes on at once), [9] / [10] the good / bad anims (in good / bad); [11] the shakes
        // counted from (StartTime + h_65b86615 - h_845b099b), [12] no shaking from then on fails (StartTime +
        // h_65b86615), [13] h_cb0d8208 (+ the accumulated offset) the success, [15] h_9e548bc7 the longest gap between
        // shakes, [16] h_04a30025 the threshold, [17] / [18] h_4361dd4c / h_42eed845 the anim's speed over the step
        std::string shakeAnim, intoAnim, camIn, camLoop, camOut;
        float detect = 0, deadline = 0, end = 0, lead = 0, gap = 0, threshold2 = 0, speedLo = 1, speedHi = 1;
    };
    struct Runtime {   // the 0x28 record (+0x188)
        int state = 0;           // 0 inactive, 1 active, 2 complete, 3 failed
        ape::Director* igc = nullptr;   // +4
        bool shown = false;      // (the button copy's visibility: the lifetime's SetVisible)
        // the button's copy (FUN_0058025c: its prefab in the HUD pass, the HUD camera's space) and its lifetime
        // DanceButton_*_Lifetime / GoldDanceButton_*_Lifetime ("This" = the copy: hearts / stars, inputSuccess's sparks
        // and burst, inputFail's Wrong)
        int copy = -1;
        ape::Director* life = nullptr;
    };
    struct Group {   // config +0x40 (h_eb697ab0) and runtime +0x170
        std::string good, bad;
        int total = 0;           // the events naming it
        int hits = 0, state = 0; // 0 untouched, 1 begun, 2 complete, 3 failed
    };
    void read(const ape::XmbNode& element);
    void lifeState(Runtime& r, const char* state);   // FUN_004cfa08 on a button copy's lifetime
    void dropCopy(Runtime& r);
    void send(uint32_t state);                 // FUN_004cfa08 on the lifetime
    void playerAnim(const std::string& clip);  // FUN_002775a8 (1.0, blend 0.25)
    float ratio() const;
    void heal(float amount);                   // the player's vf 0x13c, FUN_0047bc60, the mood
    void moodCheck();
    void moodChange(int from);                 // FUN_003d4c70
    void moodStart();                          // FUN_003d7408
    void activate(int i);                      // FUN_003d6c18
    void active(int i, float dt);              // FUN_003d5ee8
    void shakeActive(int i, float dt);         // FUN_003d5ee8's shake event (type 1), FUN_003d360c
    void shakeOver(int i, bool good);          // its success / failure
    void cameraClip(const std::string& clip, bool loop);   // GameApp +0x1281e0 vf 200 (1.0, blend 0.25)
    void hit(int i);                           // FUN_003d58e8
    void miss(int i);                          // FUN_003d54d8
    bool groupProgress(int i);                 // FUN_003d5100
    void sequenceEnd(int i);                   // FUN_003d5cc8
    void lastCheck(int i);                     // the last event: state 2
    void showMenu();                           // FUN_0036735c(-1, DanceMenu, 0, 1)
    void showHud(const char* hud);             // FUN_0036735c(-1, hud, 0, 1)
    void hideButtons();
    void placeButtons();
    void setState(int s);

    Host m_host;
    bool m_active = false;
    // the settings (+0xa20 -> the object)
    struct Idle {
        std::string anim;
        float threshold = 0;
    } m_idles[3];                                     // +0x84: low, med, high
    struct Button {
        std::string lifetime, gold, param;            // h_410d6de1 / h_db054a33 (the clones' names), h_e955c5c0
    } m_buttons[4];                                   // +0x9c
    std::string m_music;                              // +0xe0 BGMusic
    std::string m_missAnim;                           // +0x130 h_de167b50
    std::string m_lifetime;                           // +0x134 LifetimeScript
    std::string m_sequence;                           // +0x138 h_603299ca
    float m_heal = 5, m_damage = 20;                  // +0x13c / +0x140
    float m_start = 0, m_endDelay = 0, m_fadeOut = 8; // +0x14c / +0x154 / +0x158
    std::vector<Event> m_events;
    std::map<int, Group> m_groups;
    std::map<int, std::string> m_combos;              // +0x58: the streak's state (h_a3549dbd -> h_6e824e86)
    // runtime
    std::vector<Runtime> m_rt;
    int m_state = 0;            // the base state: 1 running, 2 ending, 3 faded
    float m_stateTime = 0;
    int m_mood = 2;             // +0x1b0
    float m_timer = 0, m_prev = 0;   // +0x1b4 / +0x1b8
    int m_current = -1;         // +0x1bc
    int m_pressed = 0;          // +0x1c0
    int m_streak = 0;           // +0x1c4
    bool m_armed = true, m_hit = false, m_miss = false, m_musicOn = false, m_groupAnim = false;   // +0x1c8 bits 31 30 29 27 26
    int m_lastButton = -1;      // +0x1e8
    uint32_t m_musicHandle = 0; // +0x1a8
    bool m_wasBlocked = false;  // (PTR_DAT_00f65848: an IGC was queued last frame)
    bool m_completeSent = false;
    // the shake (+0x1cc threshold, +0x1d0 the gap, +0x1d4 the time since the last shake, +0x1d8 shaken once; +0x1c8 bits
    // 24 (shaking now) / 25 (the step is up); +0x1dc the loop camera next (+0x1e0), +0x1dd the in-game sequence next)
    float m_shakeThreshold = 0, m_shakeGap = 0, m_shakeTime = 0;
    bool m_shaken = false, m_shakingNow = false, m_shakeActive = false, m_camLoopNext = false, m_seqNext = false;
    std::string m_camLoop;
    float m_sixaxis[3]{0, 0, 0};
    ape::Director* m_director = nullptr;   // +0x20
    std::string m_anchor, m_rows[4];       // the DanceMenu's parts (+0x1ec; +0x1f0 triangle, +0x1f4 square, +0x1f8 circle, +0x1fc cross)
    std::string m_prefab[4], m_goldPrefab[4];   // STATIC_DanceMenuT / X / O / S and the gold rings
    // Mechanic.QTEGame.* (FUN_004227f0)
    float m_spm = 2, m_mpm = 3.5f, m_detect = 0.25f, m_beat = 0.1f, m_zbuf = 0.15f;
    int m_pre = 3, m_post = 2;
    bool m_cheat = false;
};

}  // namespace cane::sly4
