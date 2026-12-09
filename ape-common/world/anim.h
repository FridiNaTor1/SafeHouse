#pragma once
// Animation playback (the engine's Havok animation use, on our own native tables: ape-common/havok_native.h).
// A level's animations are its pack's "Havok Anim" items (HKAF = HKAH header: u8 version, char name[64], char
// path[64]; HKAD = the .anim.hkx) and its skeletons the "Havok Skel" items (HKSF: the *_BasePose.anim.hkx). The game
// finds an animation by the hash of its name (GamePlayAnim animation="FrontEnd_Camera_Intro_To_Exterior", or an
// AnimSet clip's <Anim AnimName>), decodes nothing up front and samples the spline-compressed tracks at the player's
// time (hkaSplineCompressedAnimation vf1c 0x843870). Here the same: the install stores each HKAD / HKSD as our native
// tables (install codec 7, notes/FORMATS.md "Native Havok"), read in place from the level's cooked bytes (no Havok
// parsing at run time); the sampler decodes only the control points a time needs (the B-splines at any time, not the
// frame grid), blended over the clip's / action's blend time (slerp), root motion from the extracted reference frame
// (ExtractMotion="1").
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../cooked.h"
#include "../havok_native.h"

namespace world {

using Qs = hp::hk::Qs;

// Cooked geometry and scripts can use an unqualified name from a Havok skeleton: the name after its export namespaces
// ("c:b:sk:" on the characters' bones, "c:m:" on the iProps' node bones: PARsecurityGate_SKEL's
// c:m:STATIC_PARsecurityGateDoorL, which the prefab's part STATIC_PARsecurityGateDoorL follows), as the
// skeleton mapper's bone key (world.cpp boneKey)
inline std::string_view UnqualifiedBoneName(std::string_view name) {
    const size_t colon = name.rfind(':');
    if (colon != std::string_view::npos) name.remove_prefix(colon + 1);
    return name;
}

// one decoded animation (one hkaAnimationBinding of an .anim.hkx)
struct AnimClip {
    std::string name;            // the HKAH name ("FrontEnd_Camera_Intro_To_Exterior")
    std::string skeletonName;    // the binding's originalSkeletonName ("Camera", "Bentley")
    float duration = 0;
    hp::hkn::AnimView view;      // the native table in the level's cooked bytes (the sampler)
    std::vector<std::string> trackNames;   // the bone of each transform track (annotation names, "c:b:sk:" stripped)
    std::vector<int> trackToBone;          // the binding's indices (used when a track has no name)
    std::vector<std::string> floatSlots;   // the float tracks' slots (the camera: FOV, focalDist, range, blendAlpha ...)
    std::vector<std::array<float, 4>> motion;   // extracted motion (x y z, yaw) per frame
    std::unique_ptr<hp::hk::Skeleton> skeleton;  // the skeleton the file carries (cameras, props), if any

    // the tracks' local transforms at a time (clamped to 0..duration) and the float tracks
    void Sample(float t, std::vector<Qs>& tracks, std::vector<float>* floats = nullptr) const;
    // the extracted motion at a time: (x y z, yaw radians) relative to the clip's start
    std::array<float, 4> Motion(float t) const;
    float Float(const std::vector<float>& floats, const char* slot, float def) const;
    // the skeleton bone of each transform track (-1: none): by the track's name, else the binding's index; computed
    // once per skeleton
    const std::vector<int>& BoneMap(const hp::hk::Skeleton& sk) const;

private:
    mutable std::vector<std::pair<const hp::hk::Skeleton*, std::vector<int>>> m_boneMaps;
};

// the level's animations and skeletons by name (case-insensitive: the game compares Xmb_HashName)
class AnimLib {
public:
    void Clear();
    // the cooked pack's HKAF / HKSF items (the pack's raw bytes stay owned by the caller: agl::Level::cooked)
    void Index(const hp::Cooked& cooked);
    const AnimClip* Find(const std::string& name);      // decoded on first use; nullptr if the level has none
    const AnimClip* Find(uint32_t nameHash);
    // a *_BasePose skeleton by its HKSH name (the entity defs' skeleton: "SKEL_Bentley") or its hkaSkeleton name
    const hp::hk::Skeleton* Skeleton(const std::string& name);
    // (opt-in, Sly 4) a skeleton no HKSF item has: the one a clip made for it carries (the binocucom frames' clips:
    // SlyBicom_Intro carries the STATIC_SlyBicom rig)
    bool clipSkeletons = false;
    size_t Count() const { return m_anims.size(); }
    std::vector<std::string> Names() const;

private:
    struct Entry {
        std::string name;
        const hp::CookedChunk* data = nullptr;
        std::unique_ptr<AnimClip> clip;
        bool tried = false;
    };
    const hp::Cooked* m_cooked = nullptr;
    std::map<uint32_t, Entry> m_anims;
    std::map<uint32_t, std::unique_ptr<hp::hk::Skeleton>> m_skeletons;   // by the skeleton's name hash
    std::vector<std::pair<std::string, const hp::CookedChunk*>> m_skelChunks;
    bool m_skeletonsRead = false;
};

// a pose being played: one clip with its time, speed and end behaviour, cross-faded from the previous pose
enum class EndState : uint8_t { Hold, Loop, Stop, Authored };
struct AnimPlayer {
    const AnimClip* clip = nullptr;
    float time = 0, speed = 1;
    float loopOffset = 0;          // completed loops, in seconds of clip time
    EndState end = EndState::Hold;
    bool done = false;              // reached its end (hold / stop); the camera's OnCameraDone
    bool extractMotion = false;
    bool accumulateMotion = false;  // advance the base by the clip's motion delta each update
    // cross-fade: the pose before the play, faded out over `blend` seconds
    std::vector<Qs> from;
    float blend = 0, blendTime = 0;

    void Play(const AnimClip* c, float speed, float blendSeconds, EndState e, bool motion, float startTime = 0);
    // advances; returns true on the frame it finishes
    bool Advance(float dt);
};

// quaternion / transform helpers
Qs Lerp(const Qs& a, const Qs& b, float t);   // translation / scale lerp, rotation nlerp on the short arc

}  // namespace world
