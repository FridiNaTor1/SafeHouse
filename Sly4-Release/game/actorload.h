#pragma once
// Any character in any level: a level's cooked data only holds the actors its jobs use (the gang in most
// levels, an ancestor in their own episode's). AddActors copies what an actor needs from a level that has it into the
// level being loaded, before the world indexes it, as the streamed clips are (game/streaming.h):
//  - its documents: every ENTF / ACLF / DIRF resource of its folder (Scripts\Actors\<Folder>\: Entities.xmb with the
//    Character definitions, Combat.xmb, AnimClip.xmb's AnimSets, Director.xmb's lifetime scripts) and its sound bank
//    (the definition's SoundBank: Audio\...\SFX_Global_<Actor>.sbnk);
//  - every geometry those documents name (objDefName, the fX / binocucom pieces ...: GEOB with its LODs, skeleton bones
//    and locators), their meshes (MESH), the meshes' materials (MATL) and the materials' textures (TEXR, their payloads
//    still fetched from the other level's pack while agl uploads them);
//  - the Havok skeletons the documents name (HKSF: SKEL_Rioichi ...), the folder's skeleton maps (HKMF) and clips (HKAF);
//  - the definitions' streamed clips (<AsyncFileGroup Name="Rioichi_Animation"/> -> /Streaming/Rioichi_Animation.ftd).
// The other level is the one a job of the actor's starts in (progress::Data()), else the first registry level whose
// documents define it (remembered for the run).
#include <functional>
#include <string>
#include <vector>

namespace hp { struct Cooked; }

namespace cane::sly4 {

class Assets;

namespace actors {

struct Added {
    std::string actor, from;      // the actor and the registry level it came from ("" when it was already here)
    size_t docs = 0, geoms = 0, meshes = 0, materials = 0, textures = 0, skeletons = 0, clips = 0;
};

// the actor's Character / Entity definition is in the cooked level's ENTF documents
bool Defined(const hp::Cooked& cooked, const std::string& actor);

// the actors' bundles kept for the run: an actor's first copy reads the level that has it (its whole tree and
// resources, the slow part: about a second each) and keeps what it copied (the chunks' inline bytes, the documents,
// the sound bank; the textures' and mesh buffers' payloads stay in the packs and are read per load); every later level
// copies from the bundle. Built on the loading thread when a level needs the actor.
struct CacheStats {
    size_t actors = 0;
    size_t bytes = 0;           // resident
    size_t externalBytes = 0;   // read from the packs per load (the GPU's share once uploaded)
};
CacheStats Cached();

// the registry's playable actors (Scripts/Sly4Levels.xmb <Actors><Actor Name>: Sly, Rioichi, Murray, Bentley,
// CarmelitaFox, KidCooper, SirGalleth, CavemanCooper, Salim), in order, once
const std::vector<std::string>& Playable(const Assets& assets);

// copies every actor of `wanted` the level does not define; trace: a line per actor
// streamed: the streamed groups it added (/Streaming/<group>.ftd), for Job::Prepare not to read them again
std::vector<Added> AddActors(const Assets& assets, hp::Cooked& cooked, const std::vector<std::string>& wanted,
                             const std::function<void(const std::string&)>& trace, std::vector<std::string>* streamed = nullptr);

}  // namespace actors
}  // namespace cane::sly4
