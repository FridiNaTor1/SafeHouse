#pragma once
#include "pose.h"

// Explicit Test World extension to behavior.2 Vehicle. Refuse registration
// on older hosts. A free object never enters the native driving/garage path.
namespace slyforge::behavior {
inline constexpr unsigned SupportsObject = 4096, DefineObject = 4096;
inline constexpr auto ObjectControl = static_cast<Phase>(23);
enum ObjectMode : unsigned { ObjectAir = 1, ObjectWater = 2 };
enum ObjectButton : unsigned {
    ObjectCross = 1, ObjectSquare = 2, ObjectL1 = 4, ObjectR1 = 8,
    ObjectL2 = 16, ObjectR2 = 32, ObjectTriangle = 64
};

inline bool supportsObject(const VehicleFrame& in) {
    return in.header.kind == Vehicle && in.header.phase == Register
        && in.testWorld && (in.health & SupportsObject);
}

// Read this 60-byte request first. A size mismatch leaves the 76-byte
// VehicleFrame available for Register, ModelLayout or ModelPose.
// Sticks range from -1 to 1, right/up positive. Circle pauses the test.
// Position is in metres relative to the test pad, +Y up, +Z initial forward.
struct ObjectFrame {
    Header header;
    unsigned mode, held, pressed;
    float leftX, leftY, rightX, rightY;
    PoseVector position;
    float yaw, pitch, roll;
};

// Horizontal velocity follows the heading, up is vertical, all in m/s.
// Limits are +/-50 horizontally, +/-25 vertically (water requires zero).
// Yaw rate is degrees/sec to the right, +/-180. Pitch (nose up) and roll
// (right side down) are absolute degrees, +/-75 in air, +/-20 on water.
struct ObjectResult {
    Header header;
    float forward, right, up, yawRate, pitch, roll;
};
static_assert(sizeof(ObjectFrame) == 60 && sizeof(ObjectResult) == 32);

// Optional walkable water test. Negotiate once at Register. A legacy host
// keeps receiving ObjectResult. DeckResult is never valid for flight or road.
inline constexpr unsigned SupportsDeck = 8192, DefineDeck = 8192;
inline bool supportsDeck(const VehicleFrame& in) {
    return supportsObject(in) && (in.health & SupportsDeck);
}

// These state bits occur in ObjectFrame.held, never in pressed. Use pressed
// for single actions. Return to the wheel from anywhere with TakeHelm.
enum DeckState : unsigned {
    OnDeck = 1u << 16, AtPort = 1u << 17, AtStarboard = 1u << 18,
    StationReady = 1u << 19, ReturningToHelm = 1u << 20
};
enum DeckAction : unsigned { Stay = 0, LeaveHelm, TakeHelm, UseStation };
struct DeckResult {
    ObjectResult motion;
    unsigned action;
    float walkRight, walkForward; // -1..1 in ship space, analog input
};
static_assert(sizeof(DeckResult) == 44);
}
