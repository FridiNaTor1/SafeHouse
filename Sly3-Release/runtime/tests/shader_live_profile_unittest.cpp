// Standalone preference and graph regression checks. No device or profile I/O.
#include "../../shader_live_profile.h"
#include <iostream>

namespace {
using namespace slyforge::live;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    "line " + std::to_string(__LINE__) + ": " #expr); } while (false)

template<class F> void mustReject(F action) {
    try { action(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected std::invalid_argument");
}

void malformed() {
    for (auto raw : {
        "", "{", "{}", "[]", "false", R"({"v":0})", R"({"v":1.0})", R"({"v":"1"})",
        R"({"v":1,"intensity":101})", R"({"v":1,"rough":4})", R"({"v":1,"metal":-1})",
        R"({"v":1,"parallax":201})", R"({"v":1,"pbr":false})", R"({"v":1,"bounces":3})",
        R"({"v":1,"key":4294967296})", R"({"v":1,"mode":"unknown"})", R"({"v":1,"mode":0})",
        R"({"v":1,"passes":{"look":1}})", R"({"v":1,"passes":{"other":true}})",
        R"({"v":1,"inspection":1})", R"({"v":1,"v":1})", R"({"v":1,"unknown":0})",
        R"({"v":1,"passes":{"look":false,"look":true}})",
        R"({"v":1,"values":{"aaMode":2,"aaMode":3}})",
        R"({"v":1,"values":false})", R"({"v":1,"values":{"bad":1}})",
        R"({"v":1,"values":{"aaMode":1.5}})", R"({"v":1,"values":{"aaMode":4}})",
        R"({"v":1,"values":{"gradeExposure":-3.1}})", R"({"v":1,"values":{"aaMode":"2"}})",
        R"({"v":1,"values":{"gradeExposure":1e999}})", "{\"v\":1}\n"
    }) {
        if (Tuning::decode(raw)) throw std::runtime_error(string("Accepted invalid profile: ") + raw);
    }
    CHECK(!Tuning::decode(string(R"({"v":1})") + '\0' + "trailing"));
    CHECK(!Tuning::decode(string(8192, ' ') + R"({"v":1})"));
    Tuning t;
    mustReject([&]{ t.set(parameterCount, 0); });
    mustReject([&]{ t.set(0, std::numeric_limits<double>::quiet_NaN()); });
    mustReject([&]{ t.set(0, std::numeric_limits<double>::infinity()); });
    CHECK(t == Tuning{});
}

void roundTrip() {
    Tuning t;
    CHECK(Tuning::decode(t.encode()) == t);
    t.intensity = 0; t.parallax = 200; t.pbr = 0; t.bounces = 2;
    t.roughness = 5; t.metallic = 100; t.keyLight = 400;
    t.technique = int(findRow(catalog::techniques, "hybrid"));
    for (size_t i = 0; i < parameterCount; ++i) {
        const auto& p = contract::parameters[i];
        t.set(i, i % 2 ? p.low : p.high);
    }
    t.set(findRow(catalog::controls, "gradeExposure"), -0.123456789012345);
    for (size_t i = 0; i < t.passes.size(); ++i) t.passes[i] = i % 2 == 0;
    const auto raw = t.encode();
    const auto saved = Tuning::decode(raw);
    CHECK(saved && *saved == t && saved->encode() == raw);
    t.inspection = int(findRow(catalog::debug, "depth"));
    CHECK(t.encode() == raw && saved->inspection == Tuning::off);
}

void graph() {
    Pipeline base;
    mustReject([&]{ Tuning{}.derive(base, true); });
    base.passes = {"look"};
    Tuning t;
    t.passes.at(findRow(catalog::passes, "look")) = false;
    mustReject([&]{ t.derive(base, true); });
    CHECK(base.has("look"));
    base.passes = {"grade", "look", "bloom"};
    base.libraries.emplace();
    base.points.push_back({1, 4, 0, 0, 0, 50, 80, 90, 100, 120});
    const auto before = base;
    t.passes.at(findRow(catalog::passes, "lights")) = true;
    t.set(findRow(catalog::controls, "gradeExposure"), -0.375);
    auto expected = before;
    expected.passes = {"lights", "grade", "bloom"}; // Preserve authored grade-before-bloom order.
    expected.values.at(findRow(catalog::controls, "gradeExposure")) = -0.375f;
    CHECK(t.derive(base, true) == expected);
    CHECK(Tuning{}.derive(base, true) == before && base == before);
}

void prerequisites() {
    using N=Tuning::Needs;
    Pipeline p;
    p.technique="screen";
    p.passes={"atmosphere","lights","water","resolve","world"};
    Tuning t;
    const auto set=[&](string_view id, double value) { t.set(findRow(catalog::controls,id),value); };
    const auto needs=[&](string_view id) { return t.prerequisite(p,id); };
    for(int mode=0;mode<4;++mode) {
        set("aaMode",mode);
        CHECK(needs("aaEdge")==((mode==1 || mode==2)?N::None:N::EdgeAA));
        for(auto id:{"aaJitter","aaMotion","aaWeight"})
            CHECK(needs(id)==(mode==3?N::None:N::TemporalAA));
        CHECK(needs("aaDenoise")==N::None);
    }
    t.passes.at(findRow(catalog::passes,"atmosphere"))=false;
    CHECK(needs("aaDenoise")==N::Lighting);
    for(auto id:{"airKey","airRain","airPenumbra","airRainSpeed","lightOcclusion","lightSource","waterWorld"})
        CHECK(needs(id)==N::Geometry);
    t.technique=int(findRow(catalog::techniques,"hybrid"));
    CHECK(needs("aaDenoise")==N::None && needs("waterWorld")==N::None);
    t.passes.at(findRow(catalog::passes,"atmosphere"))=true;
    set("airElevation",0); set("airKey",0); set("airRain",0);
    CHECK(needs("airKey")==N::AboveHorizon && needs("airPenumbra")==N::AboveHorizon);
    set("airElevation",24);
    CHECK(needs("airPenumbra")==N::KeyLight && needs("airKey")==N::None);
    set("airKey",.5);
    CHECK(needs("airPenumbra")==N::None && needs("airRainSpeed")==N::Rain);
    set("airRain",.7); set("lightOcclusion",0);
    CHECK(needs("airRainSpeed")==N::None && needs("lightSource")==N::LampShadows);
    set("lightOcclusion",.5);
    CHECK(needs("lightSource")==N::None);
    set("airShafts",0);
    CHECK(needs("airRayBlue")==N::Shafts && needs("airRayleigh")==N::None);
    set("airLocal",0);
    CHECK(needs("airLamp")==N::LocalFog);
    set("airLocal",1); set("scatter",.1);
    CHECK(needs("airLamp")==N::NoScatter);
    set("scatter",0);
    CHECK(needs("airLamp")==N::None);
    t.passes.at(findRow(catalog::passes,"lights"))=false;
    CHECK(needs("airLamp")==N::Lights);
    const auto saved=t.encode();
    CHECK(Tuning::decode(saved)==t);
}

void inspect() {
    Pipeline p;
    p.passes = {"world", "resolve", "bloom"};
    const auto view = [](string_view id) { return findRow(catalog::debug, id); };
    const auto aa = findRow(catalog::controls, "aaMode");
    Tuning t;
    CHECK(t.inspectable(p, view("wide"), true));
    CHECK(!t.inspectable(p, view("aoRaw"), true));
    CHECK(!t.inspectable(p, view("missing"), true));
    t.inspection = int(view("worldDiffuse"));
    for (auto mode : {"raster", "screen", "hybrid", "software"}) {
        t.technique = int(findRow(catalog::techniques, mode));
        const auto out = t.derive(p, true);
        CHECK(out.technique == mode);
        const bool world = out.technique == "hybrid" || out.technique == "software";
        CHECK(out.debug == (world ? "worldDiffuse" : "final"));
    }
    t.set(aa, 3);
    t.inspection = int(view("history"));
    CHECK(t.inspectable(p, view("motion"), true));
    CHECK(t.derive(p, true).debug == "history");
    CHECK(t.derive(p, false).debug == "final");
    t.set(aa, 2);
    CHECK(t.derive(p, true).debug == "final");
    CHECK(t.inspectable(p, view("edges"), true));
    t.passes.at(findRow(catalog::passes, "resolve")) = false;
    CHECK(!t.inspectable(p, view("edges"), true));
    CHECK(p.debug == "final" && p.technique == "raster" && p.has("resolve"));

    // A reloaded profile can override AA without an explicit inspector view.
    p.technique = "screen";
    p.debug = "history";
    p.values.at(aa) = 3;
    CHECK(Tuning{}.derive(p, true).debug == "history");
    CHECK(Tuning{}.derive(p, false).debug == "final");
    Tuning changed;
    changed.set(aa, 2);
    const auto restored = Tuning::decode(changed.encode());
    CHECK(restored && restored->inspection == Tuning::off);
    CHECK(restored->derive(p, true).debug == "final" && p.debug == "history");
}
} // namespace

int main() {
    try {
        malformed();
        roundTrip();
        graph();
        inspect();
        prerequisites();
        std::cout << "Shader Studio profile checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Shader Studio profile test failed: " << e.what() << '\n';
        return 1;
    }
}
