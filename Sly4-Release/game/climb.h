#pragma once
// What Sly climbs on: the level's attach splines, ropes and the iProps' own splines, in world space.
//
// The original names the climb types in a table (EBOOT 0xaca6e0, 20 bytes a row: "Rail", "Point", "Pole", "Chain",
// "Zipline", "Swing", "Hang", "Grind", "Track", "Spring", "Sidle", "Edge" ...; its clips "<Actor>_Attach_<Type>_*").
// In Paris the data gives them as:
// - the level's spline instances (SPIS) carry a Spline TAG2 Type, with a name token fallback (FUN_004a12c4);
// - ropes: a pair of points Rope_<kind><Name>_01 / _02 (kind "rail": a wire Sly walks, "zipLine": slides down); the
//   level's <rope SplineType="rail|zipline" Tension> defs; the directors switch them (h_d1bb9067 Entity h_903b1e30);
// - the iProps' lifetimes: SpawnObject Def="SPLINE_POINT*" / "SPLINE_POLE*" attached to the iProp (AntennaA, the
//   chimney spires, roof fans, satellite dishes, drain pipe, flag poles), placed at each of the level's iProp instances.
#include <array>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "bphys_math.h"
#include "camera.h"
#include "xmbl.h"

namespace world { class World; }
namespace ape { class Director; class DirectorRuntime; }

namespace hp { struct Instance; }

namespace cane::sly4 {

enum class ClimbType { Point, Pole, Rail, Zipline, Sidle, Swing, Spring, Grind, Track, Crawl, Count };
const char* ClimbTypeName(ClimbType t);
// a SurfaceType name's index in the original's surface table (0xad1644; 0: none / unknown)
int SurfaceTypeIndex(uint32_t nameHash);   // the clips' name ("Point", "Pole", "Rail", "Zipline", "Sidle")

using V3 = std::array<float, 3>;
class Tuning;
class Player;

struct RopeRider {
    int path = -1;
    float parameter = 0;
};

struct ClimbPath {
    ClimbType type = ClimbType::Point;
    std::string name;
    std::vector<V3> pts;      // a polyline (the splines sampled)
    std::vector<float> at;    // the distance along it at each point
    V3 right{1, 0, 0};       // authored instance axis (pole)
    V3 forward{0, 0, 1};     // authored instance axis (swing)
    bool enabled = true, parentVisible = true;
    int sidleGuide = -1;      // child spline defining the outward side of the ledge
    bool closed = false;
    bool raycastHighlight = false;  // the authored spline Raycast flag
    bool lockExit = false;
    bool grindForwardOnly = false;
    bool holdTrackEnd = false;
    float jumpHeight = -1, superSpringHeight = -1;
    float trackSpeed = -1;
    // the surface type (the table at 0xad1644: 16 rope, 22 cable ...): the Spline TAG2's "surface" byte
    // (FUN_004a14c0 -> climb component +0x55), a rope's definition SurfaceType (FUN_001baffc -> +0xa5); the
    // Climb_<Type>_FX script's Surface and the climbing character's sounds' register 1 (surfacetype.h)
    uint8_t surface = 0;
    // the path's move in the last UpdateSplineParents (its frame now x its frame before, rows of a 3x4)
    std::array<float, 12> motion{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    V3 Moved(const V3& p) const {
        const auto& m = motion;
        return {m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
                m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
    }
    uint32_t colPartOwner = 0, colPartName = 0;  // lifetime AttachObject target and named part
    bool IsEnabled() const { return enabled && parentVisible; }
    float Length() const { return at.empty() ? 0 : at.back(); }
    V3 Pos(float s) const;
    V3 Tangent(float s) const;   // unit, towards increasing s
    // the closest point's distance along and the distance to it
    float Closest(const V3& p, float* dist) const;
};

class ClimbSet {
public:
    void Build(world::World& w, const ape::DirectorRuntime& directors, const Tuning& tuning);
    const SplineCameraVolume* Camera(uint32_t trigger) const {
        const auto it = m_cameras.find(trigger);
        return it == m_cameras.end() ? nullptr : &it->second;
    }
    void UpdateSplineParents(world::World& w, const Player& collision);
    bool AddScriptSpline(world::World& w, const hp::Instance& source, int entity);
    const std::vector<ClimbPath>& Paths() const { return m_paths; }
    // a rope by its point's name (Rope_zipLineA_01 -> Rope_zipLineA) or a spline by name
    void Enable(const std::string& name, bool on);
    // the nearest enabled path of the given types to p within the reach box (horizontal radius, below, above); -1 none
    int Nearest(const V3& p, unsigned typeMask, float radius, float below, float above, float* s) const;
    const ClimbPath& Path(int i) const { return m_paths[size_t(i)]; }
    // the ropes drawn: a rope point pair's level rope definition (Entities.xmb <rope Name SplineType
    // FROM>: PrologueWireA_Rail / _Zipline from WestWireA, its <segment Def="STATIC_WestWireA"> and Spacing) as a chain
    // of its segment geometry along the path, shown while the path is enabled (the directors' h_d1bb9067)
    void BuildRopes(world::World& w, const std::vector<const ape::XmblDocument*>& entityDocs, const Tuning& tuning);
    void UpdateRopes(world::World& w, const Tuning& tuning, float dt, std::span<const RopeRider> riders);
    size_t RopeSegments() const;
    void UpdateHighlights(world::World& w, ape::DirectorRuntime& directors, const Tuning& tuning,
                          std::span<const Player* const> players);

private:
    std::vector<ClimbPath> m_paths;
    struct Highlight {
        size_t path;
        ape::Director* script;
    };
    std::vector<Highlight> m_highlights;
    std::map<uint32_t, SplineCameraVolume> m_cameras;
    struct ParentedSpline {
        size_t path = 0;
        int parent = -1;
        int owner = -1, bone = -1;
        bool scriptSpawn = false;
        const hp::Instance* prefabPlacement = nullptr;
        const hp::Instance* prefabRoot = nullptr;
        const hp::Instance* prefabPart = nullptr;
        std::vector<V3> points;
        V3 right{}, forward{};
        std::array<float, 16> last{};   // the frame of the update before (column-major world::Mat4 storage)
        bool hasLast = false;
    };
    std::vector<ParentedSpline> m_parentedSplines;
    std::set<uint32_t> m_placedSplineTemplates;
    struct RopeVisual {
        struct Node {
            bphys::Vec3 pos, vel, impulse;
            float mass = 0;
        };
        size_t path = 0;
        std::vector<int> segments;   // entity ids
        std::vector<Node> nodes;
        float restLength = 0, mass = 0, localDamp = 0, worldDamp = 0;
        float retract = 0, extend = 0;
        float segmentStart = 0;
        int segmentAxis = 1;
        bool shown = true;
    };
    std::vector<RopeVisual> m_ropes;
    float m_ropeTime = 0;
};

inline unsigned ClimbMask(ClimbType t) { return 1u << unsigned(t); }

}  // namespace cane::sly4
