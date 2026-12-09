#pragma once
// The hideout's table tennis: the original's minigame class Cb20608 (vtable 0xb20608, 0x250 bytes, the global
// DAT_00f65844), made by the hideout mechanic's ping pong state FUN_003c6ea8 (game/hideout.cpp) with Sly's and
// Bentley's hideout entities and the two-player flag, and run by its vf64 every frame until Circle quits.
//   start    vf50 FUN_003d2cd0: the camera Camera_PingPong (the scene's CAMH, pushed with FUN_000fc040's 0.5 s blend,
//            refreshed every frame by FUN_003d26b8); the scene points Spawn_PingPongNet / Spawn_TableA / Spawn_TableB /
//            Spawn_PlayerA / Spawn_PlayerB; the players FUN_003d28c8 (their splines Spline_PlayerA / _B, their paddle
//            entity PingPongPaddle at their spawn point); the ball FUN_003cbc24 (PingPongBall at Spawn_PlayerA);
//            player A serves (+0x50 1), B receives (4) and is the computer without the two-player flag; the counters
//            SlyCounter / BentleyCounter shown with "0"
//   frame    vf64 FUN_003d280c: PingPongGameStarted to the hideout director once; FUN_003d26b8 the camera;
//            FUN_003d2514 the players (FUN_003cf648 a human, FUN_003d1ad8 the computer; a state's timer runs while
//            it stays); FUN_003cb968 the ball; FUN_003d2020 the scores (eleven wins: states 7 / 8, the winner's
//            counter pulses); the post-animation callback FUN_003d33ac puts the paddles in the hands (Hand_R_Attach;
//            player B and a character without it: GearA)
//   player   (0x90 bytes) states 0 reset to +0x50 at the spline's middle, 1 serve (FUN_003cf0f8 / 003d1268), 2 toss
//            (FUN_003cc068 / 003cfa18), 3 rally: to hit (FUN_003ce2c0 / 003d0598), 4 rally: the other's turn
//            (FUN_003cd4a0 / 003d03a0), 5 point won (FUN_003cca60 / 003d0158), 6 point lost, 7 / 8 match won / lost
//            (FUN_003cc720 / 003cc420, Cross plays again)
//   ball     states 1 Begin, 2 held, 3 the toss falling (FUN_003cb618), 4 back on the table: the server's miss
//            (FUN_003cb430), 5 past the table (FUN_003cb808), 6 the hit's flight (FUN_003cb260: a lerp with a
//            parabola of height 1 over a second, times the ball's time scale, +0.2 a power hit)
//   aim      FUN_003cdea0: the hit sends the ball from where it is to the other half of the table: its point
//            (Spawn_TableX) moved 0.13 towards the hitter, then across by the swing (the hand to the ball plus 0.3 x
//            the hitter's velocity) x 1.2, within 1.4, 0.06 up
//   stop     vf54 FUN_003d3190: the camera popped, the paddles removed, the counters hidden
#include <cstdint>
#include <memory>

namespace ape { class Director; struct PadState; }

namespace cane::sly4 {

class GameApp;
class LevelSession;

class PingPong {
public:
    PingPong(GameApp& app, LevelSession& level);
    ~PingPong();
    PingPong(const PingPong&) = delete;
    PingPong& operator=(const PingPong&) = delete;

    // FUN_003c6ea8 + vf50: sly / bentley the hideout's entities (+0x58 / +0x5c), two players (+0x244), the hideout's
    // director (+0x214). False: the level lacks the minigame's data (nothing started).
    bool Start(int sly, int bentley, bool twoPlayers, ape::Director* hideout);
    void Stop();   // vf54
    bool Active() const;
    // vf64; pads[i]: player i's pad (null: none; player B's only matters with two players)
    void Update(float dt, const ape::PadState* const pads[2]);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
