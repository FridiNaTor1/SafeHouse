#pragma once
// The level's navigation graph: Levels/<Episode>/<Level>/NavGraph.bfx_res, the bfx middleware's resource
// (the EBOOT's bfxSystem / bfxPlanner / bfxNavigator, 0x638000..0x6d8000; loaded by FUN_000106ec). The AI's navigators (the
// Enemy AI's +0xd4 navigator, the Critter AI's UseNavigation) ask it for the next point toward a goal each frame
// (FUN_006c0b24 plans, FUN_006c1c14 the point to steer at, FUN_006c1d40 the path's end, FUN_006c1a44 the distance
// left) and walk there.
//
// The format (big-endian, read from the files of every episode; notes/PROGRESS.md):
//   0x00  ffffffff, version 2, size - 0x18, a checksum, ..., 0x2c the format's revision (0x25 / 0x26)
//   0x38  the first island's end (relative to 0x40); 0x40 the build's navigator: scale 1.0, 0.1, 1.0, the radius
//         (0.25 / 0.2), the height 3.5; 0x54 the bounds (min, max)
//   0x17c the polygons, one after another to the bounding-volume tree at the end: centre (3 floats), radius,
//         ffffffff, 0, a word whose low 7 bits are the vertex count, ..., then per vertex 0x18 bytes: the link (the
//         neighbour polygon across the edge from this vertex to the next, as its offset - 0x40; 0 = a wall), x y z,
//         flags (ffff0000 / ffff8000), the neighbour's edge record; then 0x10 bytes of runtime space (the last
//         polygon has none). Every link is mutual (checked for all 39 files).
// The polygons are already shrunk by the navigator radius, so a path through their shared edges keeps that distance from
// the walls. The planner below is the shortest path over the polygons (A* on the edges' midpoints, then the funnel
// over the shared edges): the bfx planner's own cost terms are not decoded (their result is compared with RPCS3's
// guards in notes/PROGRESS.md).
#include "climb.h"   // V3

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace cane::sly4 {

class NavGraph {
public:
    bool Load(const std::vector<uint8_t>& bytes);
    void Clear() { m_polys.clear(), m_grid.clear(), m_links.clear(), m_polyLinks.clear(); }
    bool Empty() const { return m_polys.empty(); }
    size_t Size() const { return m_polys.size(); }
    float AgentRadius() const { return m_radius; }
    // the polygon under p (its plane within maxDy of p's height; the nearest such), -1 none
    int Locate(const float p[3], float maxDy = 2.5f) const;
    // the nearest point of the graph to p (within maxDist across, maxDy in height); false: none
    bool Closest(const float p[3], float out[3], float maxDist = 4.0f, float maxDy = 4.0f) const;
    // the path from `from` to `to` (both snapped onto the graph), its corners after `from` ending at the goal;
    // false: no path (another island, off the graph). jumps: per corner, 1 when the navigator jumps from it to the next
    // (a jump link); withJumps false: the polygons' own links only
    bool FindPath(const float from[3], const float to[3], std::vector<V3>* corners, std::vector<uint8_t>* jumps = nullptr,
                  bool withJumps = true) const;
    // a jump link between the polygons under its two ends (the level's AINavJumpLinkSetting splines:
    // Spline_jumplinkNN, first point -> last point; walked both ways, RPCS3 ref/mc5: the crate pallet's guard jumps
    // down Spline_jumplink018 and back up); false: an end is not on the graph
    bool AddJumpLink(const float a[3], const float b[3]);
    size_t JumpLinks() const { return m_links.size() / 2; }
    // a straight walk from a to b stays on the graph (the bfx CollideLineSegmentAndNavGraph test)
    bool Walkable(const float a[3], const float b[3]) const;

private:
    struct Poly {
        float c[3]{};
        float r = 0;
        std::vector<std::array<float, 3>> v;
        std::vector<int> link;   // per edge v[i] -> v[i + 1]: the neighbour's index, -1 a wall
        float minX = 0, maxX = 0, minZ = 0, maxZ = 0;
    };
    bool inside(const Poly& p, float x, float z) const;
    static void funnel(std::vector<std::pair<V3, V3>> portals, const float a[3], const float b[3], std::vector<V3>* corners);
    float heightAt(const Poly& p, float x, float z) const;
    std::vector<Poly> m_polys;
    struct Link {
        int from = -1, to = -1;
        float a[3]{}, b[3]{};
    };
    std::vector<Link> m_links;                // directed (each jump link both ways)
    std::vector<std::vector<int>> m_polyLinks;   // per polygon: its links out
    float m_radius = 0.25f, m_height = 3.5f;
    // a uniform grid over x / z (the polygons whose bounds touch a cell)
    float m_minX = 0, m_minZ = 0, m_cell = 4;
    int m_nx = 0, m_nz = 0;
    std::vector<std::vector<int>> m_grid;
};

// one navigator's path (the bfx navigator's state): replanned when the goal moves, the next corner to steer at
class NavPath {
public:
    // the point to walk toward from `pos` for the goal `goal` (the goal itself without a graph / path)
    void Steer(const NavGraph* g, const float pos[3], const float goal[3], float out[3]);
    // the path's next corner is a jump's take-off and pos is at it: the landing (the path moves past the jump)
    bool TakeOff(const float pos[3], float landing[3]);
    // what is left of the path (its length from pos), the goal's straight distance without one
    float Remaining(const float pos[3]) const;
    void Reset() { m_corners.clear(), m_jumps.clear(), m_next = 0, m_valid = false; }
    const std::vector<V3>& Corners() const { return m_corners; }

private:
    std::vector<V3> m_corners;
    std::vector<uint8_t> m_jumps;
    size_t m_next = 0;
    float m_goal[3]{};
    bool m_valid = false;
};

}  // namespace cane::sly4
