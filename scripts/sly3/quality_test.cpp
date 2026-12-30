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

    // The disabled value is Sly 3-specific. Check both schema parsers.
    auto off = st::sly3FromIni("[Graphics]\nOutline Thickness=0\n");
    CHECK(st::sly3FromIni(st::sly3ToIni(off)).outlineThickness == 0);
    CHECK(st::sly2FromIni("[Graphics]\nOutline Thickness=0\n").outlineThickness == 100);
    CHECK(st::sly3FromIni("[Graphics]\nOutline Thickness=1\n").outlineThickness == 100);
    CHECK(st::sly3FromIni("[Graphics]\nOutline Thickness=25\n").outlineThickness == 25);
    CHECK(st::sly3FromIni("[Graphics]\nOutline Thickness=300\n").outlineThickness == 300);

    // The sample above deliberately exercises an arbitrary in-memory
    // resolution. A saved profile must use a supported display mode.
    s.system.internalResolutionHeight = 1440;
    s.unknown.set(q::section, q::key, "Medium");
    q::rememberCustomSettings(s);
    auto edit = q::Profile::capture(s).editable({});
    CHECK(edit.mode == Mode::Custom && edit.display.upscale && !edit.display.aaEnabled);
    CHECK(edit.extra.pbr == 75 && edit.extra.parallax == 25 && edit.extra.pomRange == 800);
    edit.extra.mipBias = -3;
    edit.extra.maxMip = 0;
    edit.extra.mipFilter = 0;
    edit.display.distance = 1.75f;
    edit.apply(s);
    const auto edited = st::sly3FromIni(st::sly3ToIni(s));
    const auto round = q::Profile::capture(edited);
    CHECK(round.extra.mipBias == -3 && !round.extra.maxMip && !round.extra.mipFilter);
    CHECK(round.display.distance == 1.75f && round.display.upscale);
    CHECK(edited.unknown.find("Other", "Future") && *edited.unknown.find("Other", "Future") == "keep");
    const auto previous = q::recall(edited.unknown, q::previous);
    CHECK(previous && previous->display.samples == 8 && previous->display.distance == 3.f);
    CHECK(previous->display.height == 1440 && previous->sharpness == 30);
    s.unknown.set(q::previous, "Parallax Range", "123");
    CHECK(!q::recall(s.unknown, q::previous));
    s.unknown.set(q::section, "Max Mip Level", "999");
    CHECK(q::Profile::capture(s).extra.maxMip == 12 && q::Profile::capture(s).extra.mipBias == -3);
    int w = 1920, h = 1080;
    q::scaleScene(w, h, 75, 4);
    CHECK(w == 1440 && h == 810);
    q::scaleScene(w, h, 200, 8);
    CHECK(w == 1920 && h == 1080);
    const unsigned packed = q::materialWord(.03125f, edit.extra);
    CHECK(((packed >> 1u) & 65535u) == 2048u);
    CHECK(((packed >> 17u) & 255u) == 16u && (packed >> 25u) == 35u);
    CHECK(q::materialWord(0.f, edit.extra) == 1u);
    CHECK(q::materialWord(.03125f, q::policy(Mode::Ultra)) == 4097u);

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
