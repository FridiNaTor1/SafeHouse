#pragma once
// The lasers: the original's laser system (the manager DAT_00f657fc, FUN_003a09c0 .. FUN_003a20f8), the
// museum's red security beams and the sewer control room's green floor fields in Paris, the barns', the West Town and
// Arabia laser grids. Port of the BCUS98247 EBOOT:
//
// - The gameplay tags (schema FUN_0043eb68, setups FUN_003a1828 / 1ba8 / 20a4 -> FUN_003a1a84 / 200c / 233c):
//   Sly_LaserGroup (ActivationTrigger, StartEnabled, NavObstacle) at a point instance; Sly_LaserFixed / Sly_LaserSpline /
//   Sly_LaserAnchor (FUN_003a1dc4 -> FUN_003a1bfc: a laser, 0x150 bytes, up to 256) at a point instance whose parent
//   point is its group (FUN_003a187c makes the group on first use, up to 32); Sly_LaserField (FUN_003a20f8: a field,
//   0x170 bytes, up to 16) at a point instance with a spline child (the floor outline).
// - A laser is a beam between two end points (+0x30 / +0x90, 0x60 bytes each: a frame, its spline / object, the
//   spline parameter, the speed and the move type). Setup: Fixed (FUN_0039b5a0): MoveableSpline (else the point's spline
//   child) at u = 0 and u = 1, else MoveableObj1 / MoveableObj2; Spline (FUN_0039a2b8): each end on MoveableSpline<i>
//   (else the point's i-th spline child) at SplineStartOffset<i> + a random +-SplineStartOffsetVariance<i> (end 2 may
//   reuse end 1's draw: UseSplineStartOffsetVariance1), clamped to [0, 1], SplineMoveType<i> (Fixed / Loop / PingPong),
//   SplineMoveSpeed<i> + a random +-variance (a negative one runs backwards), SplineSpeedType<i> (PercentPerSec;
//   MeterPerSec / the spline's length; TimeFromAtoB: 1 / the time); Anchor (FUN_0039ad48): the point's position and one
//   moving end. Then the beam's geometry (FUN_0039a110: a copy of the LaserGeomDef instance, default
//   Entity.Laser.DefaultGeom Static_LaserA; its half length the geometry's box max y), the ends' directors
//   (FUN_00399da8: Point1/2DirScript, default Entity.Laser.DefaultDirScriptPt1/2 LaserAPoint, "This" at the end's frame),
//   InitType (None / Flicker), LaserDamageType (Fire / Electric; Entity.Gadget.Laser.ForceElectricDamage: Electric),
//   LaserDamageAmount (10), AlwaysShowEndPoints, LaserSound.
// - The beam's matrix (FUN_00399ab0): y along the beam (end 1 -> end 2), x = y x up (UnitY; UnitX when the beam is
//   vertical), z = x x y, at the middle, scaled (1, length / (2 x the half length), 1).
// - Every frame (FUN_003a0470): a group with an ActivationTrigger is on while something is in it (FUN_00399758); each
//   laser (FUN_0039c1c8): the flicker (InitType Flicker: Entity.Laser.FlickerDelayTimeMax, then for FlickerTimeMax the
//   beam toggles every FlickerMinToggleTime .. FlickerMaxToggleTime, then it settles on its state), the ends move (an
//   object: its matrix; a spline: u += dt x speed, Loop wraps, PingPong bounces) and the beam and the end directors
//   follow. The players (FUN_003a11a8 -> FUN_003a09c0): each player's cylinder (Entity.Laser.PlayerCylinderScale x his
//   radius / height) against the beams of the groups that are on: a hit is the player's laser reaction (vf 0x158: the
//   damage and its type).
// - Enable (FUN_003992ac; the group's FUN_00399758 for each of its lasers): the beam on / off with its end directors
//   (shown with AlwaysShowEndPoints) and its sound; with Flicker the change flickers in. The director action EnableLaser
//   (FUN_00073078: LaserGroup / Laser h_abb2a7f3 / LaserField h_6e6a93d5, Enable, Reset, h_9c564761 = at once).
// - A field (FUN_0039f3d8): the outline = its spline's control points; the floor polygon triangulated (FUN_004a7250)
//   for the damage phantom (FUN_0039e6f8: the triangles, LaserField_DamagePhantom on DamagePhantomLayer OnlyPlayer /
//   AllCharacters) and the drawing (FUN_003a13c8 -> FUN_0039f840: three material layers, Material1..3 with up to 15
//   child materials, MaterialName1..3, default Entity.LaserField.DefaultMaterial1..3 Mat_LaserAField /
//   Mat_LaserAGrid(01..15) / Mat_LaserAPulse; UV = x / z over MaterialUDist / VDist1..3 metres (defaults 0 / 1 / 0; 0:
//   the polygon's box); a layer of several materials draws the one its base material's UV animation picks (u translation
//   x (count - 1)), a single one with its base material's UV transform; the vertex colour VertexColorR..A, default
//   Entity.LaserField.DefaultVertColor); along the outline the OutlineGeomDef beams (default Static_LaserA) and at its
//   corners the JointEntityDef entities (default FloorLaserA, Entity.LaserField.DefaultJointYOffset below the point;
//   their lifetime StartOn, StartOff with Flicker). Enable (FUN_0039d32c): on -> FUN_0039d054 (with Flicker: the joints
//   TurnOn and the flicker in), off -> the joints TurnOff (InstantTurnOff when it was off), with Flicker a flicker out;
//   the field's shown state (FUN_0039d1d4) shows / hides the outline, the surface and the phantom. A field with an
//   ActivationTrigger is on while something is in it.
// - Not ported yet (none of them is used in Paris): LaserSound (the hook is there, no player in the host), the fields'
//   LifetimeScript / TriggerFXDirScript, NavObstacle (the AI's nav blockers), Entity.Laser.VehicleCylinderScale, the
//   frustum cull bit; the field's damage phantom is the floor polygon tested against the player's feet (no Havok phantom).
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../../ape-common/spline.h"
#include "../../ape-common/world/world.h"

namespace ape {
class XmblDocument;
class Director;
}
namespace agl { struct Level; }

namespace cane::sly4 {

class Lasers {
public:
    struct Host {
        world::World* world = nullptr;
        // a director started on its own (the end points' LaserAPoint), kept until Stop
        std::function<ape::Director*(const std::string& script)> start;
        std::function<void(ape::Director*)> stop;
        // the entity's lifetime state (the field joints' FloorLaserA_Lifetime)
        std::function<void(int entity, const char* state)> lifetime;
        // something is in the trigger
        std::function<bool(const std::string& trigger)> occupied;
        // the game's generator, [0, 1)
        std::function<float()> unit;
        // each player in the world, active and not hidden: feet, cylinder radius and height; hurt: the laser's damage
        struct Body {
            float feet[3]{};
            float radius = 0, height = 0;
            std::function<void(float damage, bool electric, const float from[3])> hurt;
        };
        std::function<std::vector<Body>()> players;
        std::function<uint32_t(const std::string& sound, const float at[3])> playSound;
        std::function<void(uint32_t)> stopSound;
        std::function<void(const std::string&)> trace;
        // Entity.Laser.* / Entity.LaserField.* (the data's Tuning.xml)
        std::string defaultGeom = "Static_LaserA", defaultPoint1 = "LaserAPoint", defaultPoint2 = "LaserAPoint";
        std::string fieldOutline = "Static_LaserA", fieldJoint = "FloorLaserA";
        float fieldJointY = -0.65f;
        std::array<std::array<std::string, 16>, 3> fieldMaterials{};   // [layer][0 = base, 1..15 children]
        uint8_t fieldColour[4]{255, 255, 255, 255};
        float flickerDelay = 0.67f, flickerTime = 2.0f, flickerMinToggle = 0.2f, flickerMaxToggle = 0.5f;
        float cylinderRadius = 0.65f, cylinderHeight = 1.0f;   // Entity.Laser.PlayerCylinderScale
        bool forceElectric = true;                              // Entity.Gadget.Laser.ForceElectricDamage
    };
    Lasers();
    ~Lasers();
    void SetHost(Host h);
    void Clear();
    size_t Load(const std::vector<const ape::XmblDocument*>& gameplayDocs, const hp::Level& scene);
    void Update(float dt);
    // EnableLaser: a group, a laser or a field by name; false when there is none of that name
    bool EnableGroup(const std::string& name, bool on, bool reset);
    bool EnableLaser(const std::string& name, bool on, bool reset);
    bool EnableField(const std::string& name, bool on, bool instant);
    // the fields' surfaces (queued for the next DrawLevel)
    void Draw(const hp::Level& scene);
    size_t Count() const;
    // (developers) a laser's / field's state for the traces
    std::string Describe() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
