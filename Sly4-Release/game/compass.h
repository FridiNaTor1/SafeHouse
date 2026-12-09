#pragma once
// The objective compass: the arrow on the ground at the player's feet that points to the active goal (L3, and on its
// own when a goal brings a new waypoint). The original's radar component (type 0x18: the def FUN_00299a60, vtable
// 0xb1c9e8; the runtime FUN_0025aae0, its frame FUN_0029a978 and update FUN_0029ef74):
// - the player definition's <Radar Name="CompRadar_Sly" h_5d6f9f1d="PlayerRadar_OnActivate" InitScript=
//   "PlayerRadar_Init" h_7c4ebdf7="STATIC_Compass" h_a7fc59b2="SGS" h_c9796122="Sly"> with its <CompassPiece Def=
//   "STATIC_CompassArrowA" Indicator="STATIC_CompassArrowAHeat"/> list (A..J);
// - the anchor (+0x8dc, STATIC_Compass) follows the player's position; the OnActivate director (+0x8e4, the level
//   UI\Compass's PlayerRadar_OnActivate: Player_Compass scaled / faded in at onActive, back at onRefresh, out at
//   onDeactive) shows it; EntityComp.Radar.DefaultActiveDuration / DefaultRefreshDuration (8 s) after onActive /
//   onRefresh it is sent onDeactive (FUN_0029a978's +0x8f4 countdown);
// - L3 shows it (FUN_0029a420(1): onRefresh while onActive, else the director restarted), L3 again hides it; a new
//   waypoint while it is enabled and not shown shows it (FUN_0029d8b0: +0x920 bit 3);
// - each waypoint (FUN_0029d8b0 / FUN_0029d58c: the goal's ShowMarker entities) has its own set of pieces in the
//   character's colour; the nearest waypoint's (FUN_0029d2a8) piece for the target's elevation (10 pieces over 0..90
//   degrees) stands at the anchor, turned toward the target at most EntityComp.Radar.MaxCompassArrowRotSpeed (360
//   degrees / s), up or upside down by the target's side, with the anchor's alpha and scale (FUN_0029c240).
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"
#include "markers.h"

namespace ape { class Director; }

namespace cane::sly4 {

class LevelSession;

class Compass {
public:
    struct Target {
        std::string name;   // the goal entity (its identity)
        world::Vec3 pos{};  // where the arrow points
        // the goal marker (FUN_0029d8b0): the radar's <MarkerType> entry for the score (location, entity, binoPhoto,
        // binoRecord, hacking, vehicle, blueprint, follow, switch) over markerPos (the entity's matrix x its offset)
        std::string markerKind;
        std::string markerDef;   // (the goal's MarkerDef: this Marker definition instead of the kind's)
        world::Vec3 markerPos{};
        bool hideMarker = false;   // (the goal entry's HideMarker: the marker spawned, kept hidden; FUN_0029c240)
        // (FUN_0029dfc0: the record's +0x78 bit 31 with the component's +0x920 bit 1) the compass pieces; off: the marker
        // alone (FUN_0029d58c added / the pieces removed when it changes)
        bool pieces = true;
        bool ownColour = false;      // (the record's colour, +0x00; else the character's)
        uint8_t colour[4]{255, 255, 255, 255};
        // (bit 29: the Safehouse) the marker's name label: the GUI widget copied and its text ($STR_...)
        std::string labelGui, label;
    };
    // the player's Radar component; nothing when the definition has none. Clear() first on a character change.
    void Setup(LevelSession& level, const world::Entity& player, const std::string& colourDef, float activeDuration,
               float refreshDuration, float maxRotSpeed, const world::Vec3& markerOffset);
    void Clear();
    // one frame: L3 pressed this frame (the player in control), the active goal's waypoints, the player's position
    // (playerActive: the player in control; off in cinematics)
    void Update(float dt, bool playerActive, bool l3, const std::vector<Target>& targets, const world::Vec3& playerPos);
    // a new level: forget the old one's entities without touching them
    void Reset();
    bool Active() const { return m_active; }
    // FUN_0029d838(1): the compass shown (clears +0x920 bit 7, sets bit 3)
    void RequestShow() { if (m_anchor >= 0) m_active = false, m_showRequest = true, m_hiding = false; }
    // the markers' name labels drawn (off: a split screen, the labels being full-screen GUI)
    void SetLabelsShown(bool shown) { m_labelsShown = shown; }
    bool Ready() const { return m_anchor >= 0; }
    int Anchor() const { return m_anchor; }
    // (the director's InterpScale on Player_Compass) the anchor's scale
    void SetAnchorScale(const world::Vec3& s) { m_scale = s; }
    // the goal markers' projectors (queued for the frame's draw)
    void DrawMarkers() { m_markers.Draw(); }

private:
    struct Piece {
        int def = -1, indicator = -1;   // entity ids
    };
    struct Waypoint {
        std::string name;
        world::Vec3 pos{};
        std::vector<Piece> pieces;
        int last = -1;                  // the piece shown last frame (+0x44)
        world::Vec3 forward{0, 0, 1};   // its heading
        int marker = -1;                // its goal marker (Markers id)
        bool wantPieces = true;
        uint8_t colour[4]{255, 255, 255, 255};
    };
    void show();
    void hide();
    void orient(Waypoint& wp, float dt, bool shown, float alpha);
    void removePieces(Waypoint& wp);
    void addPieces(Waypoint& wp);
    ape::Director* director() const;

    LevelSession* m_level = nullptr;
    std::string m_onActivate;
    std::vector<std::pair<std::string, std::string>> m_pieceDefs;   // CompassPiece Def / Indicator
    uint8_t m_colour[4]{255, 255, 255, 255};
    int m_anchor = -1;
    ape::Director* m_director = nullptr;
    std::string m_lastState;
    std::vector<Waypoint> m_waypoints;
    bool m_active = false;      // +0x920 bit 7
    bool m_showRequest = false; // +0x920 bit 3
    bool m_hiding = false;      // +0x920 bit 4
    bool m_enabled = true;      // +0x920 bit 5
    float m_timer = 0;          // +0x8f4
    float m_activeDuration = 8, m_refreshDuration = 8, m_maxRot = 360;
    world::Vec3 m_scale{1, 1, 1};
    world::Vec3 m_anchorPos{};
    bool m_labelsShown = true;
    std::map<std::string, std::string> m_markerTypes;   // <MarkerType>: the score kind -> the Marker definition
    Markers m_markers;
};

}  // namespace cane::sly4
