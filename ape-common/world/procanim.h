#pragma once
// The ProcAnim chains (tails, scarves, ears): the entity_procanim SPU job (EBOOT 0xa92f00, its solver at 0xb78; the
// PPU build of the same code is 0x20a180) and its setup (0x1e6a50 the records, 0x20b628 per frame).
// notes/HACKPACK_SPU.md section 6, Bentley-Release/notes/WORLD.md.
#include <array>
#include <string>
#include <vector>

#include "agl/agl.h"

namespace world {

using agl::Mat4;
using Vec3 = std::array<float, 3>;

// a ProcAnim component (Entities.xmb <components><ProcAnim>, read by 0x209678): a chain of bones (tails, scarves, ears)
// simulated by the entity_procanim SPU job (0xa92f00; the same solver on the PPU at 0x20a180): each
// segment's end a point mass pulled straight behind the segment before it, damped, under gravity, its bend limited
struct ProcAnimDef {
    std::string name;
    std::vector<std::string> segments;      // <segment boneName>, root first
    Vec3 tip{0, 0, 0};                      // h_34bf0b12: a one-segment chain's end in its bone's space
    Vec3 gravity{0, -9.81f, 0};
    float spring = 0.05f, dampingWorld = 0.1f, dampingLocal = 0.1f, angleMax = 30;   // (the constructor's defaults)
    int iterate = 2;                        // substeps (8 bits)
    bool negX = false;                      // NegX: the bones point down -x
    bool children = false;                  // h_724f4dda: the chain's other children follow (no data sets it)
};
// a ProcAnim chain (the component's 0xc0-byte segment records, 0x1e6a50): per segment its bone, its model
// transform when the chain was made, its end in its bone's space and its length, the end's simulated world
// position and velocity; the chain's last root and the model transforms the solver made this frame
struct ProcAnimChain {
    const ProcAnimDef* def = nullptr;
    std::vector<int> bones;
    int parent = -1;                    // the first bone's parent (component +0x62)
    Mat4 rootLocal;                     // the first bone's local transform when made (record +0x40)
    std::vector<Mat4> made;             // record +0x00 (empty until the first update)
    std::vector<Vec3> tip, x, v;        // record +0x80, +0x90, +0xa0
    std::vector<float> length;          // record +0xb0
    Vec3 lastRoot{0, 0, 0};             // component +0x70
    bool cut = true;                    // component +0x60 bit 15 (made, or moved faster than CutSpeed)
    bool gravitySet = false;            // (Sly 4) h_df50133e set the component's gravity (Carmelita's tail in the aim)
    Vec3 gravity{0, 0, 0};
    std::vector<Mat4> out;              // the bones' model transforms from the solver
    bool solved = false;                // this frame's (else the animation's stand)
};

// the rotation's axes normalized, the translation kept (0x4375a8)
Mat4 ProcAnimAxesNormalized(Mat4 m);
// the segment records from the bones' model transforms (the chain's first update) and the first bone's local transform
void ProcAnimMake(const ProcAnimDef& d, ProcAnimChain& c, const std::vector<Mat4>& model, const Mat4& rootLocal);
// the job's simulation for one frame: root = the first bone's origin (world), aim = the point the chain's first
// segment points away from, vel = the entity's velocity (resets), E = the instance matrix (axes normalized)
void ProcAnimStep(const ProcAnimDef& d, ProcAnimChain& c, const Vec3& root, const Vec3& aim, const Vec3& vel, float dt, const Mat4& E);
// the bones' model transforms (c.out) from the simulated ends; parentModel = the first bone's parent, animated
void ProcAnimBones(const ProcAnimDef& d, ProcAnimChain& c, const Mat4& parentModel, const Mat4& E);

} // namespace world
