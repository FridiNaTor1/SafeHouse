#pragma once
// The binocucom and its photos: the Japan jobs' photo goals (Goals.xmb <h_1a2767de><Entity .../>, the goal
// class FUN_0032b358 / FUN_0032bcd0: done when each entity was photographed). As the game's strings and GUI describe it
// ("Every character has a binocucom that can be activated by pressing R3 ... taking recon photos", "Press R1 to take
// photo"; InGame.Binocucom01: Reticle_NG / Reticle_Partial / Reticle_Full with Target_Name, BinocucomPhotoError;
// InGame.BinocucomPhoto: the polaroid, Binocucom_PhotoDisplay_Start / _End):
//  - R3 looks through the binocucom: a first-person view from the character's head, the right stick (mouse) turns it,
//    the left stick zooms; R3 or Circle puts it away (the player does not move meanwhile).
//  - The reticle follows the selected target's projected marker. Its facing, distance from the screen centre,
//    and apparent size at the current FOV determine framing, zoom guidance or focus.
//  - R1 takes the photo while focused. The goal counts the entity and the polaroid uses the goal's display time.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace world { class World; class Goals; }
namespace ape { class XmbNode; class XmblDocument; }

namespace cane::sly4 {

class GameApp;

class Binocucom {
public:
    static constexpr const char* kDefaultFrame = "STATIC_SlyBicom";   // (a component without h_1914c72b)
    explicit Binocucom(GameApp& app);
    ~Binocucom();
    bool Active() const;
    // one frame: toggles with R3 (allowed: the player has control), aims, takes photos; head = the eye's position
    // (the player's head), facing = the view's yaw as it opens (radians: forward = (-sin, 0, -cos)); look / zoom: the
    // sticks (-1..1)
    void Update(float dt, uint32_t pressed, uint32_t held, float lookX, float lookY, float zoom, const float head[3], float facing,
                bool allowed, world::World& w, world::Goals& goals);
    // the view while active (x right, y up, looking down -z)
    void Camera(float out[16], float* fovY) const;   // (column-major, as agl::Mat4::m)
    // the game camera as the view opens, and the opening's length (the character's Equip_Binocucom_Pull_Out): the
    // camera stays fixed through the equip, then cuts to the eye and the frame comes in
    void SetOpeningCamera(const float m[16], float fovY, float seconds);
    bool Equipping() const;
    // developers (SLY4_GOAL_AUTOPLAY): the first photo target, photographed from where the player stands
    bool AutoPhoto(world::World& w, world::Goals& goals);
    void Close();
    // the character shoots through it (Bentley's darts: the binocucom shoot state FUN_0013fe78): asked each
    // frame of the view with the eye, the view's forward, its FOV and R1 held; true: this character shoots (R1 is its
    // shot, not a photo)
    void SetShooter(std::function<bool(const float eye[3], const float fwd[3], float fovDeg, bool fire)> fire);
    // the level's director scripts with "This" bound (SlyBicom_Show / SlyBicom_Hide on the frame)
    void SetScriptRunner(std::function<void(const char* script, int entity)> run);
    // the character looking through it: its definition's Binocucom component (<components><component
    // Name="Binocucom_Sly"/> -> <Binocucom Name="Binocucom_Sly" h_1914c72b="STATIC_SlyBicom" PrefixName="Sly">): the
    // frame's geometry and its clips' prefix (<p>Bicom_Intro / _Idle)
    void SetFrame(const std::string& geometry, const std::string& prefix);
    // the component's own fields (FUN_0029fe68): the show / hide scripts per type, the character and static
    // scripts, the frame's sounds; absent ones from Tuning.xmb's EntityComp.Binocucom.Default*
    void SetComponent(const ape::XmbNode& component);

    // ---- the binocucom conversations: the character boxes (director action h_fd97e64d, task FUN_00437f44 /
    // FUN_0043809c / FUN_004382f8) on the player's Binocucom component (states 0..5 of FUN_002a9190, entered by
    // FUN_002a1658, left by FUN_002a2998): the frame's IGC clips, the speakers' actors (the speaker table h_fa405f99) in
    // the two screens (FUN_0045a718's "Binoc_Left" / "Binoc_Right" views), the talk lines' clips on them (h_780316bb)
    enum class TalkType { InGame = 0, Cinematic = 1, Tutorial = 2 };
    struct Boxes {
        bool visible = false, force = false, animated = true, staticScreen = false;
        TalkType type = TalkType::Cinematic;   // (the task's default: a Type that is none of the three)
        std::string left, right;               // speaker names (h_00239807 / h_04a5c9fc)
    };
    void LoadSpeakers(const std::vector<const ape::XmblDocument*>& entityDocs);
    // owner: the entity whose component it is (the player, or the action's Entity); the slots' actors' ids out
    void SetBoxes(const Boxes& b, int owner, world::World& w, int slotEntities[2]);
    bool BoxesSettled(bool visible) const;   // FUN_004382f8: shown (state 3) / hidden (state 0)
    // a talk line starts (FUN_002a9190's +0x198 bit 30): the speaker (SubtitleType) and the two actors' clips
    void TalkLine(const std::string& speaker, const std::string& leftClip, const std::string& rightClip);
    void TalkUpdate(float dt, world::World& w);
    int TalkState() const;
    bool TalkOpen() const;   // a conversation's frame is up (states 1..5)
    // each frame before the scene is drawn: the two screens' views (only the cinematic / tutorial types, FUN_0045a9d8)
    void DrawTalkViews(world::World& w);
    void ClearTalk(world::World* w);   // (the level going: the actors and the frame gone with it)

    // ---- the local split screen: every player has a binocucom of its own (its frame, view, zoom, photos,
    // reticle and polaroid), drawn in its own view only
    void SetSeat(int seat);   // 0 player 1 (the GUI's own widgets), else a copy of them for that seat
    // the frame models' wide-aspect continuation is the models', shared by every binocucom of the level
    void ShareFrames(const Binocucom& with);
    // one split view (from Job::BeginView): own = the view is this binocucom's player's: its frame and GUI are drawn,
    // the reticle placed for the view's shape and the frame continued to its width; else both hidden for the view.
    // EndView puts them back as they were.
    void BeginView(world::World& w, float aspect, bool own);
    void EndView(world::World& w);

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
