#pragma once
#ifdef __wasm32__
#include "commands.h"
#endif

// Game-thread commands. Poll command::getResult on a later update. Each
// successful render or water change replaces the lease for that layer.
namespace sly::render {
using Lease = unsigned long long;
struct Color { float r, g, b; }; // normalized RGB
enum Effect : unsigned { Tint = 1, Vignette = 2 };
struct EffectSettings {
    Color color{0, 0, 0};
    float strength = .35f; // 0..0.8
};
struct EffectRequest { unsigned effect; EffectSettings settings; };

enum Weather : unsigned { Clear, Rain, Mist, Storm };
struct WeatherRequest { unsigned profile; float seconds; }; // 0..60 s

struct Environment {
    Color zenith{.12f, .32f, .66f}, horizon{.76f, .87f, .98f}, sun{1, .9f, .75f};
    float ambient = .28f, sunlight = .7f, reflection = .65f; // 0..1
    float opacity = 1.f, rotation = 0.f, exposure = 1.f; // 0..1, +/-360 deg, 0..2
};
struct Fog {
    Color color{.7f, .8f, .9f};
    float nearCm = 800, farCm = 9000, density = .7f;
};
static_assert(sizeof(EffectRequest)==20 && sizeof(WeatherRequest)==8);
static_assert(sizeof(Environment)==60 && sizeof(Fog)==24 && sizeof(Lease)==8);

#ifdef __wasm32__
inline int setEffect(Effect effect, const EffectSettings& settings, command::Ticket& ticket) {
    EffectRequest req{effect, settings};
    return command::request(260, &req, sizeof req, ticket);
}
inline int setWeather(Weather profile, float seconds, command::Ticket& ticket) {
    WeatherRequest req{profile, seconds};
    return command::request(261, &req, sizeof req, ticket);
}
inline int setEnvironment(const Environment& profile, command::Ticket& ticket) {
    return command::request(262, &profile, sizeof profile, ticket);
}
inline int setTime(float hours, command::Ticket& ticket) {
    return command::request(263, &hours, sizeof hours, ticket);
}
inline int setFog(const Fog& profile, command::Ticket& ticket) {
    return command::request(264, &profile, sizeof profile, ticket);
}
// A loaded package PNG, equirectangular 2:1, up to 1024 x 512.
inline int setSky(sly_handle_t image, command::Ticket& ticket) {
    return command::request(265, &image, sizeof image, ticket);
}
inline int releaseLayer(Lease lease, command::Ticket& ticket) {
    return command::request(270, &lease, sizeof lease, ticket);
}
#endif
}

namespace sly::water {
// One horizontal, visual surface per owned scene entity, centered on its
// origin in cm. Does not change collision, getDepth or swimming.
struct Parameters {
    render::Color color{.02f, .32f, .42f};
    float width = 800, length = 800, amplitude = 10, wavelength = 250, speed = 80;
    float reflection = .6f, foam = .5f, opacity = .8f, height = 0;
};
struct WaterRequest { unsigned long long surface; Parameters settings; };
static_assert(sizeof(Parameters)==48 && sizeof(WaterRequest)==56);
#ifdef __wasm32__
inline int setParameters(sly_handle_t surface, const Parameters& settings, command::Ticket& ticket) {
    WaterRequest req{surface, settings};
    return command::request(266, &req, sizeof req, ticket);
}
#endif
}

namespace sly::vfx {
using Handle = unsigned long long;
#ifdef __wasm32__
using Position = sly_vec3_t;
#else
struct Position { float x, y, z; };
#endif
enum Effect : unsigned { Sparks = 1, Smoke, Fireflies };
inline constexpr unsigned MaxPerMod=4, MaxPerWorld=16, MaxParticles=48;
struct Parameters {
    Position position{}; // world cm, Z up
    render::Color color{1, .75f, .35f};
    float radius = 30, size = 8, speed = 80, lifetime = 1, opacity = .9f;
    unsigned count = 24, seed = 1;
};
struct Spawn { unsigned effect; Parameters settings; };
struct Change { Handle emitter; Parameters settings; unsigned reserved; };
static_assert(sizeof(Parameters)==52 && sizeof(Spawn)==56 && sizeof(Change)==64);
#ifdef __wasm32__
// The successful spawn ticket is the emitter handle. Updates keep this handle.
inline int spawn(Effect effect, const Parameters& pose, command::Ticket& ticket) {
    Spawn req{effect, pose};
    return command::request(267, &req, sizeof req, ticket);
}
inline int update(Handle emitter, const Parameters& settings, command::Ticket& ticket) {
    Change req{emitter, settings, 0};
    return command::request(268, &req, sizeof req, ticket);
}
inline int stop(Handle emitter, command::Ticket& ticket) {
    return command::request(269, &emitter, sizeof emitter, ticket);
}
#endif
}
