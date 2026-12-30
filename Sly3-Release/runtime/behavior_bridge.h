#pragma once

#include "../../tools/SlyForgeSDK/guest/include/sly/panel.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/menu.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/style.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/garage.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/motion.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/object.h"
#include <cmath>
#include <string>
#include <string_view>

namespace slyforge {
// Valid only for the current host call. Never cache across a slot swap.
const behavior::PoseResult* currentPose(behavior::Kind kind, std::string_view key);
const behavior::MotionResult* currentMotion(behavior::Kind kind, std::string_view key);
}

namespace slyforge::behavior {
// A trusted host selects the exact installed mod key and grants the matching
// behavior only for this simulation scope. Nothing is bound by default.
using Dispatch = bool(*)(void*, float, const void*, unsigned, void*, unsigned);

class Scope {
    inline static thread_local Scope* head{};
    inline static thread_local bool running{};
    Scope* previous;
    Kind kind;
    bool v2, menu;
    std::string key;
    Dispatch dispatch;
    void* context;
public:
    Scope(Kind kind, std::string_view key, Dispatch fn, void* context, bool extendedPolicy = false, bool menuGranted = false)
        : previous(head), kind(kind), v2(extendedPolicy), menu(menuGranted), key(key), dispatch(fn), context(context) { head = this; }
    ~Scope() {
        // Hosts can revoke an outer grant before an inner grant expires.
        auto** entry = &head;
        while (*entry && *entry != this) entry = &(*entry)->previous;
        if (*entry) *entry = previous;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    // A matched grant must never silently run a legacy implementation after
    // a rejected call, even between quarantine and end-of-frame detachment.
    static bool owns(Kind kind, std::string_view key) {
        for (Scope* binding = head; binding; binding = binding->previous)
            if (binding->kind == kind && binding->key == key) return true;
        return false;
    }

    static bool extended(Kind kind, std::string_view key) {
        for (Scope* binding = head; binding; binding = binding->previous)
            if (binding->kind == kind && binding->key == key) return binding->v2;
        return false;
    }

    static bool menuEnabled(Kind kind, std::string_view key) {
        for (Scope* binding = head; binding; binding = binding->previous)
            if (binding->kind == kind && binding->key == key) return binding->menu;
        return false;
    }

    template<class Input, class Output>
    static bool call(std::string_view key, float dt, const Input& in, Output& out) {
        if (running || key.empty() || !std::isfinite(dt) || dt < 0) return false;
        for (Scope* binding = head; binding; binding = binding->previous) {
            if (binding->kind != in.header.kind || key != binding->key || !binding->dispatch) continue;
            struct Reset { ~Reset() { running = false; } } reset;
            running = true;
            return binding->dispatch(binding->context, dt, &in, sizeof in, &out, sizeof out)
                && out.header.kind == in.header.kind && out.header.phase == in.header.phase;
        }
        return false;
    }
};

// Only publish a complete, validated display list. Coordinates are checked
// before arithmetic. Ignore all unused fields, including bytes after a NUL.
inline bool valid(const Header& in, const PanelResult& panel) {
    if (in.phase != Presentation || (in.kind != Ability && in.kind != Vehicle)
        || panel.header.kind != in.kind || panel.header.phase != Presentation || panel.count > 12) return false;
    unsigned labels = 0, buttons = 0;
    for (unsigned i = 0; i < panel.count; ++i) {
        const auto& item = panel.items[i];
        if (item.x < 12 || item.x >= 628 || item.y < 12 || item.y >= 436 || !(item.rgba & 255)) return false;
        int w = item.width, h = item.height;
        switch (item.op) {
        case Bar:
            if (item.value < 0 || item.value > 100) return false;
            [[fallthrough]];
        case Rect:
            if (w < 1 || w > 256 || h < 1 || h > 72) return false;
            break;
        case Label: {
            if (++labels > 4 || h < 9 || h > 20) return false;
            unsigned n = 0;
            while (n < sizeof item.text && item.text[n]) {
                if (item.text[n] < 32 || item.text[n] > 126) return false;
                ++n;
            }
            if (!n || n == sizeof item.text) return false;
            w = int(n) * h;
            h += 3;
            break;
        }
        case Button:
            if (in.kind != Ability || ++buttons > 1) return false;
            w = 24;
            h = 16;
            break;
        default: return false;
        }
        if (item.x + w > 628 || item.y + h > 436) return false;
    }
    return true;
}

template<unsigned N>
inline bool plainText(const char (&text)[N]) {
    for (unsigned i = 0; i < N;) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (!first) return true;
        if (first < 32 || first == '&' || first == 127) return false;
        if (first < 128) continue;
        if (first < 0xc2 || first > 0xf4) return false;
        const unsigned n = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (i + n > N) return false;
        unsigned cp = first & (63 >> n);
        for (unsigned j = 0; j < n; ++j) {
            auto tail = static_cast<unsigned char>(text[i++]);
            if ((tail & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (tail & 63);
        }
        if (cp < 160 || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000)
            || (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff
            || (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069)) return false;
    }
    return false;
}

inline bool valid(const VehicleFrame& in, const MenuResult& out) {
    if (in.header.kind != Vehicle || in.header.phase != MenuLayout
        || out.header.kind != Vehicle || out.header.phase != MenuLayout
        || out.count > 2 || (out.count && (in.flags & Driving))
        || out.doorButton > InteractSquare || !plainText(out.title)
        || !plainText(out.prompt) || !plainText(out.notice)) return false;
    for (unsigned i = 0; i < out.count; ++i) {
        const auto& row = out.rows[i];
        if ((row.action != Place && !(row.action == Remove && (in.flags & Parked)))
            || (i && out.rows[0].action == row.action) || !plainText(row.label)) return false;
    }
    return true;
}

inline bool validIcon(const IconLayer (&layers)[20], unsigned count) {
    if (count > 20) return false;
    for (unsigned i = 0; i < count; ++i) {
        const auto& layer = layers[i];
        if (layer.count < 3 || layer.count > 7 || !(layer.rgba & 255)) return false;
        for (unsigned j = 0; j < layer.count; ++j)
            if (std::abs(layer.corners[j].x) > 36 || std::abs(layer.corners[j].y) > 34) return false;
    }
    return true;
}

inline bool valid(const VehicleFrame& in, const GarageResult& card) {
    const auto label = [](const auto& text) {
        return plainText(text) && text[0] && text[0] != ' ' && text[std::char_traits<char>::length(text)-1] != ' ';
    };
    return in.header.kind == Vehicle && in.header.phase == GarageProfile
        && card.header.kind == Vehicle && card.header.phase == GarageProfile
        && (card.accent & 255) && label(card.category) && label(card.name)
        && card.count && validIcon(card.layers, card.count);
}

inline bool valid(const AbilityFrame& in, const StyleResult& style) {
    if (in.header.kind != Ability || in.header.phase != Appearance || style.header.kind != Ability
        || style.header.phase != Appearance || !validIcon(style.layers, style.count)) return false;
    const auto& t = style.trail;
    return t.lifeSeconds == 0.f ||
        (t.lifeSeconds >= .01f && t.lifeSeconds <= 1.f && t.startSize >= 0.f && t.startSize <= 40.f
        && t.growth >= 0.f && t.growth <= 40.f && t.stretch >= 0.f && t.stretch <= 1.f
        && std::abs(t.forwardSpeed) <= 1000.f && std::abs(t.spreadSpeed) <= 1000.f
        && std::abs(t.verticalSpeed) <= 1000.f && std::abs(t.verticalAcceleration) <= 3000.f
        && t.inheritVelocity >= 0.f && t.inheritVelocity <= 1.f);
}

inline bool valid(const Header& in, const PartLayout& layout) {
    if (in.phase != ModelLayout || (in.kind != Ability && in.kind != Vehicle)
        || layout.header.kind != in.kind || layout.header.phase != in.phase
        || !layout.count || layout.count > MaxPosedParts) return false;
    PartLayout seen{};
    for (unsigned i = 0; i < layout.count; ++i) if (!seen.add(layout.nodes[i])) return false;
    return true;
}

inline bool validPose(const Header& in, const PartLayout& layout, const PoseResult& pose) {
    if (in.phase != ModelPose || (in.kind != Ability && in.kind != Vehicle)
        || layout.header.kind != in.kind || layout.header.phase != ModelLayout
        || pose.header.kind != in.kind || pose.header.phase != in.phase
        || !layout.count || layout.count > MaxPosedParts || pose.count > layout.count) return false;
    const auto bounded = [](PoseVector p, float limit) {
        return std::abs(p.x) <= limit && std::abs(p.y) <= limit && std::abs(p.z) <= limit;
    };
    unsigned seen = 0;
    for (unsigned i = 0; i < pose.count; ++i) {
        const auto& t = pose.parts[i];
        unsigned slot = 0;
        while (slot < layout.count && layout.nodes[slot] != t.node) ++slot;
        if (slot == layout.count || (seen & (1u << slot))) return false;
        seen |= 1u << slot;
        if (!bounded(t.pivot, 1000.f) || !bounded(t.offset, 100.f) || !bounded(t.axis, 1000.f)
            || !(std::abs(t.degrees) <= 3600.f)) return false;
        const auto a = t.axis;
        if (t.degrees != 0.f && a.x*a.x + a.y*a.y + a.z*a.z < 1e-10f) return false;
    }
    return true;
}

inline bool valid(const Header& in, const MotionResult& motion) {
    if (in.phase != MotionProfile || motion.header.kind != in.kind || motion.header.phase != in.phase) return false;
    if (in.kind == Ability)
        return motion.lowerCm >= -250 && motion.lowerCm <= 0 && motion.upperCm >= 0 && motion.upperCm <= 350
            && motion.followSeconds >= .04f && motion.followSeconds <= .8f
            && !motion.pitchDeltaDegrees && !motion.distanceMultiplier && !motion.openSeconds && !motion.closeSeconds && !motion.swing;
    return in.kind == Vehicle && !motion.lowerCm && !motion.upperCm && !motion.followSeconds
        && std::abs(motion.pitchDeltaDegrees) <= 30 && motion.distanceMultiplier >= .75f && motion.distanceMultiplier <= 1.5f
        && motion.openSeconds >= .15f && motion.openSeconds <= 1.5f
        && motion.closeSeconds >= .15f && motion.closeSeconds <= 1.5f && motion.swing >= .25f && motion.swing <= 1;
}

inline bool valid(const AbilityFrame& in, const AbilityResult& staged) {
    if (in.header.kind != Ability || staged.header.kind != Ability || staged.header.phase != in.header.phase) return false;
    if (in.header.phase == Register) {
        const auto slot = staged.actions & ~(DefineStyle | DefineMotion | DefineParts);
        if ((staged.actions & DefineParts) && (!supportsParts(in) || !slot)) return false;
        if ((staged.actions & DefineMotion) && (!supportsMotion(in) || !slot)) return false;
        if ((staged.actions & DefineStyle) && (!(in.context & SupportsStyle) || !slot)) return false;
        return slot <= (in.testWorld ? EquipR2 : AddToMenu);
    }
    if (in.header.phase == Reservoir) {
        if (!(staged.fuel >= 0 && staged.fuel <= in.capacity && staged.heat >= 0 && staged.heat <= 100
              && staged.overheated <= 1)) return false;
    } else if (in.header.phase == Eligibility) {
        return staged.actions == 0 || staged.actions == GadgetAllow;
    } else if (in.header.phase == Activate) {
        constexpr unsigned mask = GadgetAllow | GadgetBeginJump | GadgetStartSound | GadgetFollowCamera;
        return !staged.actions || ((staged.actions & GadgetAllow) && !(staged.actions & ~mask));
    } else if (in.header.phase == Deactivate) {
        return !staged.actions || staged.actions == GadgetStopSound || staged.actions == GadgetOverheatSound;
    } else if (in.header.phase == Thrust || in.header.phase == Propulsion) {
        if (in.header.phase == Propulsion && (staged.actions & ~GadgetExhaust)) return false;
        if (in.header.phase == Propulsion && (staged.actions & GadgetExhaust)
            && !(std::abs(staged.emitterBackCm) <= 300 && staged.emitterHalfSpanCm >= 0
                 && staged.emitterHalfSpanCm <= 150)) return false;
        if (!std::isfinite(staged.velocityZ) || staged.velocityZ > in.maxRiseSpeed
            || staged.velocityZ < (in.velocityZ < in.maxRiseSpeed ? in.velocityZ : in.maxRiseSpeed)) return false;
    } else return false;
    return true;
}

inline bool valid(const ObjectFrame& in, const ObjectResult& out) {
    if (in.header.kind != Vehicle || in.header.phase != ObjectControl
        || out.header.kind != Vehicle || out.header.phase != ObjectControl
        || (in.mode != ObjectAir && in.mode != ObjectWater)) return false;
    const float limit = in.mode == ObjectAir ? 75.f : 20.f;
    return std::abs(out.forward) <= 50.f && std::abs(out.right) <= 50.f
        && std::abs(out.up) <= (in.mode == ObjectAir ? 25.f : 0.f)
        && std::abs(out.yawRate) <= 180.f && std::abs(out.pitch) <= limit && std::abs(out.roll) <= limit;
}

inline bool valid(const ObjectFrame& in, const DeckResult& out) {
    if (in.mode != ObjectWater || !valid(in, out.motion) ||
        !(std::abs(out.walkRight) <= 1.f && std::abs(out.walkForward) <= 1.f)) return false;
    const bool walking = in.held & OnDeck;
    if ((!walking || (in.held & ReturningToHelm)) && (out.walkRight != 0 || out.walkForward != 0)) return false;
    if (in.held & ReturningToHelm) return out.action == Stay;
    switch (out.action) {
    case Stay: return true;
    case LeaveHelm: return !walking;
    case TakeHelm: return walking;
    case UseStation: return walking && (in.held & (AtPort | AtStarboard)) && (in.held & StationReady);
    default: return false;
    }
}

inline bool valid(const VehicleFrame& in, const VehicleResult& staged) {
    if (in.header.kind != Vehicle || staged.header.kind != Vehicle || staged.header.phase != in.header.phase) return false;
    switch (in.header.phase) {
    case Control:
        if (!(staged.drive >= -in.reverseSpeed && staged.drive <= in.maxSpeed
              && std::abs(staged.steerGoal) <= in.steerMax)) return false;
        break;
    case Traction:
        if (!(std::abs(staged.correctionX) <= 6000.f)) return false;
        break;
    case Register:
        if (supportsObject(in))
            return !staged.action || (unsigned(staged.action) & ~(DefineParts | DefineDeck)) == (AddToMenu | DefineObject)
                && (!(staged.action & DefineDeck) || supportsDeck(in))
                && (!(staged.action & DefineParts) || supportsParts(in));
        return !staged.action || ((unsigned(staged.action) & ~(DefineMotion | DefineGarage | DefineParts)) == AddToMenu
            && (!(staged.action & DefineParts) || supportsParts(in))
            && (!(staged.action & DefineMotion) || supportsMotion(in))
            && (!(staged.action & DefineGarage) || supportsGarage(in)));
    case Placement:
        return !(staged.action & ~(Ahead | LeftSide | RightSide))
            && (!staged.action || (staged.clearanceCm >= 75 && staged.clearanceCm <= 600));
    case Interaction:
        if (staged.action & ~(AllowMenu | AllowDoor | DefineApproach)) return false;
        if (staged.action & DefineApproach) {
            if (!(in.interactionFeatures & SupportsApproach) || !(in.flags & Parked)
                || (in.flags & Driving) || !(staged.action & AllowDoor)
                || !(staged.handleReachCm >= 5.f && staged.handleReachCm <= 150.f
                     && staged.approachSpeed >= .1f && staged.approachSpeed <= 1.f
                     && staged.approachSeconds >= .2f && staged.approachSeconds <= 5.f)) return false;
        }
        if ((staged.action & AllowMenu) && (in.flags & Driving)) return false;
        if ((staged.action & AllowDoor) && !(in.flags & Driving))
            return (in.flags & Parked) && in.doorDistanceCm >= 0 && in.doorDistanceCm <= 300
                && in.doorHeightCm >= 0 && in.doorHeightCm <= 300;
        break;
    case WaterContact:
        if (!staged.action) return true;
        if (staged.action != 1 && !(staged.action == 2 && (in.flags & Driving) && (in.flags & FatalEnabled))) return false;
        return (in.flags & SinkEnabled) && std::isfinite(in.depthCm) && in.depthCm >= in.thresholdCm
            && staged.sinkSeconds >= .1f && staged.sinkSeconds <= 5.f
            && staged.sinkSpeedCm >= 1.f && staged.sinkSpeedCm <= 500.f;
    case GuardImpact:
    case Impact:
        if (!(staged.damage >= 0 && staged.damage <= in.health
              && staged.recovery >= 0 && staged.recovery <= 1.f)) return false;
        break;
    default: return false;
    }
    return true;
}

inline bool run(std::string_view key, float dt, const AbilityFrame& in, AbilityResult& out) {
    AbilityResult staged{};
    if (in.header.kind != Ability || (in.header.phase != Reservoir && in.header.phase != Thrust
        && (!Scope::extended(Ability, key) || in.header.phase < Eligibility || in.header.phase > Propulsion))
        || !Scope::call(key, dt, in, staged) || !valid(in, staged)) return false;
    out = staged;
    return true;
}

inline bool run(std::string_view key, float dt, const VehicleFrame& in, VehicleResult& out) {
    VehicleResult staged{};
    if (in.header.kind != Vehicle || in.header.phase < Control || in.header.phase > (Scope::extended(Vehicle, key) ? Placement : Impact)
        || !Scope::call(key, dt, in, staged) || !valid(in, staged)) return false;
    out = staged;
    return true;
}
}
