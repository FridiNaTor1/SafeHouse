#pragma once
// The Marker entities (the original's Marker class, BCUS98247): the character's goal marker over a waypoint
// (SlyGoalMarker: the pillar with the character's badge), the photo marker, the job / safehouse markers.
//
// - definition (parser FUN_0020a298, def FUN_0020a0f0, vtable 0xb19498): objInstName (the marker's prefab, e.g.
//   STATIC_SlyMarker with its STATIC_SlyMarkerText badge 3.76 m up), h_3d6a1c6c the footer, h_bd10d20c the text part,
//   h_c9796122 the character type (its colour, FUN_004883e0), ScaleDistMin / ScaleDistMax (15 / 300), ScaleMin /
//   ScaleMax (1 / 25), NoScale, h_291411ae (the projector's turn speed, degrees a second, default 10), FROM inheritance
//   (SlyGoalMarker FROM SlyMarker);
// - entity (spawn FUN_0020a9c8, constructor FUN_0020a688, vtable 0xb194e8): its projector component (type 0x14, the
//   definition's CompProjector_<Char>Marker: ProjectorFooterMarker_C.tga from OffsetPos (0, 8, 0) straight down)
//   turned about the vertical by the accumulated h_291411ae x dt (FUN_0020ad00);
// - frame (FUN_0020b060): the prefab at the entity's place + the tuning's Entity.Marker.Offset (0, 0.5, 0), no
//   rotation, scaled uniformly unless NoScale by the camera's distance d: ScaleMin up to ScaleDistMin, then
//   ScaleMin + (ScaleMax - ScaleMin) (d - ScaleDistMin) / (ScaleDistMax - ScaleDistMin), at most ScaleMax.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"
#include "xmbl.h"

namespace gui { class Widget; }

namespace cane::sly4 {

class LevelSession;

class Markers {
public:
    // the level's Marker definitions (its entity documents' <Defs><Marker>) and the tuning's Entity.Marker.Offset
    void Load(LevelSession& level, const world::Vec3& offset);
    void Clear();
    // a marker of definition `def` at `pos` (its id, -1: no such definition / geometry)
    int Spawn(const std::string& def, const world::Vec3& pos);
    void Move(int id, const world::Vec3& pos);
    void Remove(int id);
    // (the marker entity's vf 0x58, FUN_0029c240 each frame from the waypoint's HideMarker bit) hidden: its geometry
    // and its projector not drawn
    void SetHidden(int id, bool hidden);
    // one frame: the scale by the camera's distance, the projectors' turn (call after the camera moved)
    void Update(float dt, const world::Vec3& camera);
    // the projectors (queued for the next frame's draw)
    void Draw();
    bool Has(const std::string& def) const;
    // (FUN_0029dfc0 -> FUN_00760108 -> the marker entity's +0x1b0) the marker's name label: a copy "MarkerName_Inst" of
    // the GUI widget `guiTemplate` (InGame.HideoutMarker.HideoutName) with `text`, in the definition's colour
    // (FUN_0020a688: FUN_004883e0 of its character type)
    void SetLabel(int id, const std::string& guiTemplate, const std::string& text);
    // FUN_0020b060's end: each label at the projection of its marker's text part (the definition's h_bd10d20c, its
    // prefab node; else the marker's place), hidden behind the camera, with a hidden marker or when !shown (cam: the
    // camera's world transform, its vertical fov, the screen's aspect)
    void PlaceLabels(const world::Mat4& cam, float fovY, float aspect, bool shown);
    // the labels taken out of the GUI (the GUI outlives the level)
    void DropLabels();

private:
    struct Def {
        std::string inst, footer, text, type, projectorTexture;
        float distMin = 15, distMax = 300, scaleMin = 1, scaleMax = 25, spin = 10;
        bool noScale = false, projector = false;
        float projOffset[3]{0, 8, 0}, projAngles[3]{90, 0, 0}, fov = 20, nearZ = 0.5f, farZ = 8.3f, projScale = 1;
        float cullDist = 0, cullRange = 0;
        uint8_t colour[4]{255, 255, 255, 255};
    };
    struct Marker {
        const Def* def = nullptr;
        int entity = -1;
        world::Vec3 pos{};
        float spin = 0;   // (+0x1a8)
        gui::Widget* label = nullptr;   // (+0x1b0)
    };
    const Def* def(const std::string& name);
    void dropLabel(Marker& m);

    LevelSession* m_level = nullptr;
    world::Vec3 m_offset{0, 0.5f, 0};
    std::map<uint32_t, ape::XmbNode> m_nodes;   // the <Marker> definitions by name
    std::map<uint32_t, ape::XmbNode> m_projectors;   // the <Projector> components by name
    std::map<uint32_t, Def> m_defs;
    std::map<int, Marker> m_markers;
    int m_next = 1;
};

}  // namespace cane::sly4
