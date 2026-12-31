#pragma once
// Developers: a route pilot that plays a level with the pad, and records what it pressed as an input
// script (ape::InputScript entries, one a line) that replays the same run with nothing but pad input
// (--input-file). The pilot's route is a text file (SLY4_PILOT=route.txt, SLY4_PILOT_RECORD=out.txt):
//   aim X Z            steer the left stick towards (X, Z) (camera-relative, as a person would) until stop
//   reach R            wait until within R m (horizontally) of the aim (gives up after 20 s: logged)
//   reachy R Y         ... and within 1 m of height Y
//   reachx X / reachz Z    wait until past x = X (z = Z) going towards the aim
//   mag V              stick deflection (1 run, 0.7 walk)
//   stick X Y          the left stick held at (X, Y) (-1..1, +Y up) until stop / aim
//   stop               release the left stick
//   press BTN [N]      press a button for N frames (2): cross circle square triangle l1 r1 start ...
//   hold BTN / release BTN
//   wait N             frames
//   goal NAME          wait until the job's current goal is NAME
//   ifgoal NAME        when the current goal is no longer NAME, skip to the next goal command
//   control            wait until the player has control
//   camera-look        wait until the cinematic gives the player camera control
//   ground / air / climb   wait until the player is on the ground / in the air / on a climb path
//   look X Y           the right stick (-1..1) until changed
//   qte                wait until a quick-time event asks (the end's steal prompt)
//   msgbox             wait until a message box asks (the autosave warning)
//   fight R [S] [goal-change]   punch the nearest guard within R m (S seconds at most)
//                       goal-change ends the fight command when the active goal changes
//   sc                 a hacking mission's System Cracker played with the sticks: the left stick towards the
//                      current goal's place, the right stick firing at the nearest enemy (the minigame's read-only view,
//                      hackpack::guest::SystemCrackerView); done when the mission is over
//   fish               the fishing minigame played with the pad: the left stick moves the magnet to the
//                      nearest free fish (the tracked one while tracking), Cross at the capture prompt; done when it ends
//   sentry NAME LO HI [S]  wait until the SentryLight NAME's sweep parameter is in [LO, HI] (and its speed's sign
//                      is S: 1, -1, 0 waiting), as a person watching the lamp before crossing its sweep
//   end                stop piloting (the run goes on with no input)
#include "pad_state.h"

#include <array>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace cane::sly4 {

struct PilotState {
    int frame = 0;
    float pos[3]{};
    float camYaw = 0;
    std::string goal;
    bool control = false, grounded = false, climbing = false, messageBox = false, qte = false;
    bool cameraLook = false;
    std::vector<std::array<float, 3>> foes;   // the guards still up (the fight command's targets)
    // (a hacking mission owns the frame; its System Cracker's view while one is played)
    bool mission = false, sc = false, scHasTarget = false;
    float scShip[3]{}, scRight[3]{}, scUp[3]{}, scTarget[3]{};
    std::function<bool(const float a[3], const float b[3])> scClear;   // (no wall between: the sc command's paths)
    // the fishing minigame while it runs: the magnet, the fish to go for, the stick's axes, the capture prompt
    bool fishing = false, fishHasTarget = false, fishCapture = false;
    float fishMagnet[3]{}, fishTarget[3]{}, fishAx[3]{}, fishAz[3]{};
    // a SentryLight's sweep by name: its parameter u and speed (false: no such light)
    std::function<bool(const std::string&, float* u, float* speed)> sentry;
};

class GameApp;
class Pilot;
// the run's route pilot (SLY4_PILOT; one for the run: it outlives the job across a mission)
Pilot& RoutePilot(GameApp& app);

class Pilot {
public:
    bool Load(const std::string& routePath, const std::string& recordPath, std::function<void(const std::string&)> log);
    bool Active() const { return m_active; }
    // the pad for this frame (the sampled pad's other inputs kept); recorded
    void Step(const PilotState& s, ape::PadState& pad);
    // the frame's final pad recorded (after Step and whatever else drives the pad that frame: the boss autoplay)
    void Commit(int frame, const ape::PadState& pad);
    bool Recording() const { return m_out != nullptr; }
    ~Pilot();

private:
    struct Cmd {
        std::string op;
        std::vector<std::string> args;
        int line = 0;
    };
    void record(int frame, const ape::PadState& pad);
    void flush(int frame);
    std::vector<Cmd> m_cmds;
    size_t m_pc = 0;
    bool m_active = false;
    bool m_commit = false;   // (Step ran this frame: Commit records)
    float m_aim[2]{}, m_aimY = 0;
    bool m_aiming = false, m_raw = false;
    float m_rawX = 0, m_rawY = 0;
    float m_mag = 1.0f, m_lookX = 0, m_lookY = 0;
    uint32_t m_held = 0;
    int m_wait = 0, m_waitStart = -1, m_fightCool = 0;
    bool m_fighting = false, m_scSeen = false;
    std::string m_fightGoal;
    float m_scBest = 1e9f;
    int m_scStuck = 0, m_scDodge = 0;
    // the sc command's path round the walls: a grid search from the ship to the goal's place, replanned
    // when the goal's place moves or every 2 s
    std::vector<std::array<float, 3>> m_scPath;
    float m_scPathTo[3]{1e9f, 0, 0};
    int m_scPlanned = -1000;
    void scPlan(const PilotState& s);
    struct Press {
        uint32_t bit;
        int left;
    };
    std::vector<Press> m_presses;
    std::function<void(const std::string&)> m_log;
    // recording: runs of one value per channel ("lx", "ly", "rx", "ry", each button)
    FILE* m_out = nullptr;
    struct Run {
        std::string name;
        int value = -1, start = 0;
    };
    std::vector<Run> m_runs;
};

}  // namespace cane::sly4
