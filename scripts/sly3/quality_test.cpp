// Run against the same settings reader and atmosphere code as the game.
#include "../../Sly3-Release/mod_shader_options.h"
#include "quality_limits_test.h"

#include <cstdio>

namespace q = sly3::quality;
namespace st = cane::settings;
using Mode = q::Mode;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "quality:%d: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    CHECK(q::test::ProbeChecks());
    CHECK(q::read(st::sly3FromIni("")) == Mode::Custom);
    CHECK(q::read(st::sly3FromIni("[Sly 3 Quality]\nPreset=UltraPlus\n")) == Mode::Custom);
    CHECK(q::cycle(Mode::Ultra, {}) == Mode::Custom);
    CHECK(q::cycle(Mode::Ultra, {true, 4}) == Mode::Cinematic);
    CHECK(q::resolve(Mode::Cinematic, {true, 3}) == Mode::Ultra);
    CHECK(q::resolve(Mode::Cinematic, {true, 4, 800, true, 799}) == Mode::Ultra);
    CHECK(q::resolve(Mode::Cinematic, {true, 4, 800, true, 800}) == Mode::Cinematic);
    CHECK(q::resolve(Mode::High, {false}) == Mode::High);

    auto s = st::sly3FromIni("[Sly 3 Quality]\nUnrelated=keep\n[Other]\nFuture=keep\n");
    s.system.internalResolutionHeight = 900;
    s.system.msaaSamples = 8;
    s.system.msaaEnabled = 1;
    s.system.drawDistance = 3.f;
    s.upscale.preset = st::UpscalePreset_Performance;
    s.upscale.sharpness = 30;
    const auto custom = q::Display::capture(s.system, s.upscale);
    CHECK(custom.with(Mode::Custom).height == 900);
    CHECK(custom.with(Mode::Low).fsr == st::UpscalePreset_Balanced);
    CHECK(custom.with(Mode::Medium).fsr == st::UpscalePreset_UltraQuality);
    CHECK(custom.with(Mode::High).samples == 2);
    CHECK(custom.with(Mode::Ultra).samples == 4);
    CHECK(custom.with(Mode::Ultra, 2).samples == 2);
    CHECK(!custom.with(Mode::Ultra, 1).aaEnabled);

    for (int i = 0; i < int(q::names.size()); ++i) {
        const auto mode = Mode(i);
        s.unknown.set(q::section, q::key, q::names[i]);
        const auto copy = st::sly3FromIni(st::sly3ToIni(s));
        CHECK(q::read(copy) == mode);
        CHECK(copy.unknown.find("Other", "Future") && *copy.unknown.find("Other", "Future") == "keep");
        CHECK(copy.unknown.find(q::section, "Unrelated") && *copy.unknown.find(q::section, "Unrelated") == "keep");
        const auto level = custom.with(mode);
        level.apply(s.system, s.upscale);
        CHECK(s.upscale.sharpness == 30);
        custom.apply(s.system, s.upscale);
        CHECK(s.system.internalResolutionHeight == 900 && s.system.msaaSamples == 8);
        CHECK(s.system.drawDistance == 3.f && s.upscale.preset == st::UpscalePreset_Performance);
        CHECK(q::policy(mode).mesh == (i ? i - 1 : 2));
    }

    slyforge::Atmosphere source;
    source.water = source.fog = source.clouds = true;
    source.waterReflection = source.fogDensity = source.foam = source.cloudDensity = .5f;
    source.post.warmth = .1f;
    const auto before = slyforge::shaderOptions;
    q::select(Mode::Low);
    auto adjusted = slyforge::applyShaderOptions(source);
    CHECK(!adjusted.sky && !adjusted.moon && adjusted.water && adjusted.foam == 0.f);
    CHECK(adjusted.waterReflection == 0.f && adjusted.fogDensity == .25f && adjusted.cloudDensity == .125f);
    CHECK(adjusted.post.warmth == source.post.warmth && slyforge::shaderOptions == before);
    q::select(Mode::Medium);
    CHECK(slyforge::applyShaderOptions(source).waterReflection == .25f);
    q::select(Mode::High);
    CHECK(slyforge::applyShaderOptions(source).waterReflection == .375f);
    slyforge::shaderOptions.reflections = 150;
    q::select(Mode::Ultra);
    CHECK(slyforge::applyShaderOptions(source).waterReflection == .75f);
    q::select(Mode::Custom);
    CHECK(slyforge::applyShaderOptions(source).waterReflection == .75f);
    slyforge::shaderOptions.reflections = 25;
    CHECK(slyforge::applyShaderOptions(source).waterReflection == .125f);
    slyforge::shaderOptions.enabled = 0;
    CHECK(!slyforge::applyShaderOptions(source).enabled());
    std::puts("Sly 3 graphics quality, INI round trip, disabled effects and mesh limits passed.");
    return 0;
}
