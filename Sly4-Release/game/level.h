#pragma once
#include <unordered_map>
// A level of the installed copy on the shared runtime (ape-world, the shared Director runtime, Agl): the registry
// (Scripts/Sly4Levels.xmb -> Scripts/Levels/<path>/Levels.xmb -> the combined cooked scene, LevelParams.xmb), the cooked
// resources (ENTF entity definitions, DIRF directors, ACLF clip tables, SBKF sound banks), the animations (the installed
// native overlay or a load-time conversion), the world actions, and the level's control script "StartLevel".
// The front end (UI/Frontend) and the game's levels (New Game -> Paris/Streets, --level) both load through it.

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>

#include "world/world_sound.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "agl/agl.h"
#include "cooked.h"
#include "director.h"
#include "rng.h"
#include "xmbl.h"

namespace world { class World; struct Entity; }

namespace cane::sly4 {

class Assets;
struct HavokStats;

inline constexpr auto frontendLevelPath = "UI/Frontend";
// New Game's first level (RPCS3: GameApp state 28, the story prompt, then the loading states 0 / 1 and state 2 here)
inline constexpr auto firstLevelPath = "Paris/Streets";

struct InstalledLevel {
    std::string name;
    std::string member;
    hp::Cooked cooked;
    agl::LevelSettings settings;
};
// Resolve the combined scene and settings from the installed registry and level documents.
// The cooked level comes from the install's packs (data.h readCookedLevel); havok: its animations' state.
InstalledLevel readLevel(const Assets& assets, std::string_view registryPath, HavokStats* havok = nullptr);
// a level's game mechanic, its LevelParams <Mechanic Type> ("SystemCracker", "Marble", "AlterEgo"; "" for none): what the
// original's level load creates (a job's goal in such a level is a hacking mission: game/job.cpp). Cached per path.
std::string LevelMechanic(const Assets& assets, const std::string& registryPath);

// One loaded level: its world, directors, documents and HUD entities (the shared HUD runtime and its 3D layer). Load,
// Start, then Update / Draw each frame; Unload (or the destructor) releases the world before the documents it borrows.
class LevelSession {
public:
    struct Host {
        std::function<uint32_t(const char* name, float volume, uint32_t group, int priority)> playSound;
        std::function<int()> frame;
        std::function<void(const std::string&)> trace;
        std::function<float(const char* key)> tuneFloat;                     // Scripts/Tuning.xmb (the HUD camera)
        std::function<std::array<float, 3>(const char* key)> tuneVec3;
        std::function<bool(const char* key)> tuneHas;                       // (the file sets it: else the registered default)
        int language = 0;                                                    // English
        // (a level's game, game/job.h) the cooked level before the world loads it (streamed clips, collision) and
        // the director actions it runs before the shared HUD and world actions
        std::function<void(hp::Cooked&)> prepare;
        std::function<bool(ape::Director&, const ape::XmbNode&)> action;
        // the directors' message box (msg, ContinueMsg: the autosave warning)
        std::function<void(const std::string&, const std::string&)> messageBox;
        // an entity's AnimEvent the level does not run itself (RSendEvent, RFireProjectile: El Jefe's)
        std::function<void(int entity, const ape::XmbNode& event)> animEvent;
        std::function<int(const std::string&)> adoptNamedEntity;
    };
    explicit LevelSession(Host host);
    ~LevelSession();
    LevelSession(const LevelSession&) = delete;
    LevelSession& operator=(const LevelSession&) = delete;

    // registryPath: "UI/Frontend", "Paris/Streets" ... (Scripts/Sly4Levels.xmb)
    void Load(const Assets& assets, std::string_view registryPath);
    void Unload();
    bool Loaded() const { return bool(m_world); }

    // the level's control script in its first state, its "Camera" bound to the app camera (entity 0)
    void Start();
    void Update(float dt);
    // the world and the HUD's 3D layer (the caller ends the frame: agl::EndFrame, then the GUI)
    void Draw(int width, int height, bool hud = true);   // (hud false: the scene alone, the polaroid's frame)

    const std::string& Name() const { return m_name; }
    const std::string& RegistryPath() const { return m_path; }
    world::World& World() { return *m_world; }
    // the level's ambient / sound zone volumes (their definitions from the level's entity documents; the job
    // adds the trigger bodies) and the audio listener: the camera, blended toward the target (the player) by
    // Audio.DefaultListenerPosCameraWeight; nullptr: the camera alone
    world::SoundVolumes& SoundVolumes() { return m_volumes; }
    void SetListenerTarget(const float* pos);
    // a placed iProp as an entity of the definition whose objInstName is its prefab (INST_TimeMachine1 ->
    // TimeMachine), once; null if none
    world::Entity* AdoptProp(const std::string& instance);
    // the level's gameplay tags (GMTF <GAMEPLAY><node Type="Sly_EntitySpawner" EntityDefName><association
    // Value=spawner>): a spawner's entity definition, "" if none
    std::string SpawnerDef(const std::string& spawner) const;
    // a character's colour: its definition's marker type (h_c9796122: KidCooper; Sly for Sly_SamuraiArmor)
    // -> the Marker definition of that type -> its Projector component's NormColor (KidCooperMarker #a77a0d); the
    // objective ticker's text is drawn in it (RPCS3: Kid's ticker #a77a0d, Galleth's #8a8ad1, Salim's #277476). False:
    // none in the level's data
    bool CharacterColour(const std::string& def, uint8_t rgba[4]) const;
    ape::DirectorRuntime& Directors() { return *m_directors; }
    const std::vector<const ape::XmblDocument*>& EntityDocs() const { return m_entityDocs; }
    // the level's LevelParams.xmb (its cooked LVLF resource; null: none): the hideout's Mechanic (game/hideout.h)
    const ape::XmblDocument* Params() const { return m_params; }
    ape::Rng& Random() { return m_rng; }   // (the game's generator: the directors' draws, SpawnDebris)
    // a document the level's directors borrow (a job's scripts): kept until the level unloads
    const ape::XmblDocument& Keep(std::unique_ptr<ape::XmblDocument> doc) {
        m_docs.push_back(std::move(doc));
        return *m_docs.back();
    }

private:
    void loadCharacterSoundBanks(const Assets& archive);
    Host m_host;
    std::string m_name, m_path;
    ape::Rng m_rng{0x12345678u};
    std::vector<std::unique_ptr<ape::XmblDocument>> m_docs;   // outlive the world and the directors
    std::vector<const ape::XmblDocument*> m_entityDocs, m_animDocs, m_directorDocs, m_gameplayDocs;
    // (CharacterColour's answers per definition; dropped when the entity documents change)
    struct ColourAnswer {
        bool found = false;
        uint8_t rgba[4]{};
    };
    bool characterColourLookup(const std::string& def, uint8_t rgba[4]) const;
    mutable std::unordered_map<std::string, ColourAnswer> m_colourCache;
    mutable size_t m_colourDocs = 0;
    mutable const ape::XmblDocument* const* m_colourDocsData = nullptr;
    const ape::XmblDocument* m_params = nullptr;
    std::unique_ptr<ape::DirectorRuntime> m_directors;
    std::unique_ptr<world::World> m_world;
    world::SoundVolumes m_volumes;
    // the radial warp's 16 slots (FUN_0042a248: DAT_010aa394, 0x28 bytes each; cleared by the level start
    // FUN_00428f34), the level's LevelParams h_e5a96f17 (the warp on: DAT_010aa1b0 bit 7) and h_fa12e627 ("WorldSpace":
    // DAT_010aa1b4 = 0, the grid in the camera's world; not ported)
    struct RadialWarpSlot {
        bool active = false;
        int entity = -1;    // (Object: the centre on the entity, else the screen's)
        float easeIn = 0, duration = 0, easeOut = 0, radius = 2, amplitude = -1, freq = 0, waveOffset = 1.5707964f, time = 0;
    };
    std::array<RadialWarpSlot, 16> m_warps{};
    bool m_warpLevel = false, m_warpWorldSpace = false;
    bool radialWarpAction(ape::Director& d, const ape::XmbNode& a);
    void updateRadialWarps(float dt);
    bool m_hasListenerTarget = false;
    float m_listenerTarget[3]{};
    bool m_reported = false;
};

}  // namespace cane::sly4
