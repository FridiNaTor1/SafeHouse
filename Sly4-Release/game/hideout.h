#pragma once
// The episode's hideout: a level whose LevelParams carry <Mechanic Type="Hideout"> (Scripts/Levels/<Episode>/
// Hideout, every episode's LevelHideout). As the original runs it (RPCS3, build/ref/hideout1-2;
// FUN_003b94c8 the selectables, the Hideout_Lifetime director's camera states):
//  - the character select: the gang at the table (the Mechanic's characters, h_ba3bd856: Def, SpawnDef, spawn point,
//    name, job icon, indicator), the ones the episode's available jobs list as playable (their <h_54004ddd Name>);
//    left / right picks one (Hideout_Select / Hideout_Deselect clips, the indicator over the picked one), the ticker says
//    "<name> has a job available: "<job>." Press X to play as <name>." or "Press X to play as <name>.", the job icon
//    floats over each character with an available job. Cross: the character's job starts (its level, the loading tip),
//    or, with no job, after "<name> doesn't have a job available. Are you sure you want to continue?", the episode's hub
//    (LevelParams DestLevel) as that character (game/job.h free roam).
//  - L1 / R1: the views around the room (CharSelect -> Costume -> LevelSelect -> Arcade -> Collectables), each a camera
//    move of the Hideout_Lifetime director (LeftFrom* / RightFrom* / OnEnter* / OnLeave*) with its ticker.
//  - the views' own menus, Cross in each view (RPCS3 build/ref/views1-4):
//    the wardrobe (the Mechanic's <Costume> entries: the unlocked ones, the episode's flag 0x20, browsed left / right with
//    their camera clips, CostumeMenu with the title and text, the right stick orbits; the mannequins dressed by their
//    Costume*_Unlocked / _Locked directors), the van (the time machine opens, the cockpit: Replay Jobs / Time Travel, the
//    ReplayMenu with the episode's jobs, the TravelMenu with the story episodes and their completion), the arcade (the
//    "Out of Order" cabinet close-up while it is broken; the table tennis rally), the treasures (the collected ones on
//    their shelves, TreasureMenu with the episode data's title and text).
//  - Triangle: ThiefNet on Bentley's laptop (ThiefNetIntro / ThiefNetOutro, the ThiefNetMenu HUD): the upgrades on sale
//    and bought (game/progress.h), five rows around the focus, New / Sold, price, the description and "Press X to purchase",
//    Cross buys at once when affordable (Thiefnet_Lifetime purchase / purchaseFailed), Circle back.
//  - the arcade view's table tennis table (FUN_003c0ce8 / FUN_003c6ea8; RPCS3 build/ref/pp1): right / left between the cabinet and the table (the arrow slides over), Cross at the table: the camera
//    to it, "Would you like to play table tennis?" (X 1 Player, Triangle 2 Players with a second pad, Circle No), the
//    game (game/pingpong.h) until Circle, then back to the arcade view.
#include <cstdint>
#include <memory>
#include <string>

namespace ape { class XmbNode; struct PadState; }

namespace cane::sly4 {

class GameApp;
class LevelSession;

class Hideout {
public:
    // mechanic: the LevelParams' <Mechanic Type="Hideout">; params: the <LevelParams> root
    Hideout(GameApp& app, LevelSession& level, const ape::XmbNode& params, const ape::XmbNode& mechanic);
    ~Hideout();
    Hideout(const Hideout&) = delete;
    Hideout& operator=(const Hideout&) = delete;

    // the level's LevelParams has a hideout mechanic (null: none)
    static bool Find(const LevelSession& level, ape::XmbNode* params, ape::XmbNode* mechanic);

    // one frame (the level's update included); menu buttons: MenuButtons(pad) and the newly pressed ones
    void Update(float dt, uint32_t held, uint32_t pressed);
    void SetStick(float rx, float ry);   // the right stick this frame (-1..1): the close-ups' Orbit
    // the players' pads this frame (player 2: null without a second seat), for the table tennis game
    void SetPads(const ape::PadState* player1, const ape::PadState* player2);
    // the table tennis prompt / a two-player game wants a second pad (GameApp::Players: seat 2 opens)
    bool WantsSecondPlayer() const;
    bool InMenu() const;   // ThiefNet or a question is open (no pause menu then)
    // (the local split screen, game/localcoop.h) the character select for every player: each other player moves their
    // own numbered marker over the gang with their controller and picks one with Cross (Circle undoes it; the same
    // character as someone else's is fine); player 1's Cross starts the job once everyone seated has picked.
    // GameApp::Draw: the players' markers over the characters (the 2D pass open; sx / sy its scale)
    void DrawPlayers(int width, int height, float sx, float sy);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
