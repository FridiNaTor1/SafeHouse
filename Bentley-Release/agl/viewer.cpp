// Agl viewer mode: a level's static scene (and its placed characters) drawn with the game's shader families, from a
// camera of the level or one taken from the original (a reference run's view-projection), for comparing the look
// with RPCS3 before gameplay exists. RENDER.md "Viewer".
//
//   Bentley-Release --view-level SystemCrackerA [--install DIR] [--camera Camera_001 | --viewproj FILE]
//                   [--size 1280x720] [--shot OUT.png] [--frames N] [--hidden] [--entity-owned] [--geom NAME]
//                   [--no-post] [--lighting N] [--list-cameras]
#include "agl/agl_internal.h"
#include "agl/bentley_agl.h"
#include "image_png.h"

#include <GLFW/glfw3.h>
#include "glfw_platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "hackpack/hp_install.h"
#include "hackpack/hp_xmb.h"

namespace agl {

namespace {
namespace fs = std::filesystem;
fs::path defaultInstall() {
    if (const char* e = std::getenv("BENTLEY_INSTALL"); e && *e) return e;
    if (const char* h = std::getenv("XDG_DATA_HOME"); h && *h) return fs::path(h) / "SafeHouse" / "installations" / "hackpack";
    if (const char* h = std::getenv("HOME"); h && *h) return fs::path(h) / ".local" / "share" / "SafeHouse" / "installations" / "hackpack";
    return "installations/hackpack";
}

// the cooked level of a stage / level name (Levels/<Game>/<Name>/All_Combined.san.cooked, Levels/UI/FrontEnd)
const hp::FileRec* findLevel(const hp::Installed& inst, const std::string& name) {
    const std::string want = hp::lower("/" + name + "/All_Combined.san.cooked");
    for (const auto& f : inst.index.files) {
        const std::string p = hp::lower(inst.index.str(f.path));
        if (p.size() >= want.size() && p.compare(p.size() - want.size(), want.size(), want) == 0) return &f;
    }
    return inst.find(name);
}

// Levels.xmb <Level Name=...> -> LevelSettings (the LevelData.Level.* callbacks' attributes; names are hashed
// case-insensitively, so "Enable" and "enable" are one)
float xmbFloat(const hp::XmbNode& n, const char* name, float def) {
    const hp::XmbValue* v = n.attr(name);
    if (!v) return def;
    switch (v->type) {
        case hp::XmbType::Float: case hp::XmbType::Vec2: case hp::XmbType::Vec3: return v->f[0];
        case hp::XmbType::Int: return float(v->i);
        case hp::XmbType::String: return v->str.empty() ? def : float(std::atof(v->str.c_str()));
        default: return def;
    }
}
void xmbColour(const hp::XmbNode& n, const char* name, float* rgb) {
    const hp::XmbValue* v = n.attr(name);
    if (!v) return;
    uint32_t c = uint32_t(v->i);
    if (v->type == hp::XmbType::String && v->str.size() >= 7 && v->str[0] == '#') c = uint32_t(std::strtoul(v->str.c_str() + 1, nullptr, 16));
    for (int k = 0; k < 3; ++k) rgb[k] = float((c >> (24 - 8 * k)) & 0xff) / 255.0f;
}
bool readLevelSettings(const hp::Installed& inst, const std::string& levelName, LevelSettings& out) {
    const uint32_t want = hp::xmbHash(levelName);
    for (const auto& f : inst.index.files) {
        const std::string p = hp::lower(inst.index.str(f.path));
        if (p.size() < 11 || p.compare(p.size() - 11, 11, "/levels.xmb") != 0 || p.find("scripts/levels/") == std::string::npos) continue;
        hp::XmbDoc doc;
        try {
            doc = hp::XmbDoc::parse(inst.rebuild(f));
        } catch (const std::exception&) {
            continue;
        }
        for (const auto& root : doc.roots)
            for (const auto& lv : root.children) {
                const hp::XmbValue* name = lv.attr("Name");
                if (!name || hp::xmbHash(name->str) != want) continue;
                auto on = [](const hp::XmbNode& n) { return xmbFloat(n, "Enable", 0) != 0; };
                for (const auto& e : lv.children) {
                    const std::string& tag = hp::hackpackXmbNames().name(e.name);
                    if (tag == "Bloom") {
                        out.bloom.enable = on(e), out.bloom.intensity = xmbFloat(e, "intensity", 1);
                        xmbColour(e, "threshold", out.bloom.threshold);
                    } else if (tag == "Dof") {
                        out.dof.enable = on(e), out.dof.passes = int(xmbFloat(e, "numberOfPasses", 4)), out.dof.start = xmbFloat(e, "startingDistance", 30);
                        out.dof.range = xmbFloat(e, "range", out.dof.range), out.dof.intensity = xmbFloat(e, "intensity", out.dof.intensity);
                    } else if (tag == "Desaturation") {
                        out.desaturation.enable = on(e), out.desaturation.intensity = xmbFloat(e, "intensity", 0);
                        xmbColour(e, "tint", out.desaturation.tint);
                    } else if (tag == "RadialBlur") {
                        out.radialBlur.enable = on(e), out.radialBlur.times = int(xmbFloat(e, "Times", 3));
                        out.radialBlur.alphaStart = xmbFloat(e, "alphaStart", 0.9f), out.radialBlur.uvIncrement = xmbFloat(e, "UVIncrement", 0.01f);
                    } else if (tag == "Blur") {
                        out.blur.enable = on(e), out.blur.passes = int(xmbFloat(e, "numberOfPasses", 4)), out.blur.intensity = xmbFloat(e, "intensity", 1);
                    } else if (tag == "WarpScreen") {
                        auto& w = out.warp;
                        w.enable = on(e), w.gridX = int(xmbFloat(e, "gridDimX", 8)), w.gridY = int(xmbFloat(e, "gridDimY", 8));
                        w.ampX = xmbFloat(e, "amplitudeX", 0.03f), w.ampY = xmbFloat(e, "amplitudeY", 0.03f);
                        w.freqX = xmbFloat(e, "frequencyX", 0.8f), w.freqY = xmbFloat(e, "frequencyY", 0.8f);
                        xmbColour(e, "tint", w.tint);
                    } else if (tag == "Shadow") {
                        // (LevelData_Level_Shadow_cb 0x3b8f60: present = on; algorithm "ZFail" 1, "ZPass" 0)
                        auto& sh = out.shadow;
                        sh.enable = true, sh.farZCull = xmbFloat(e, "farZCull", 10);
                        sh.angleDeviation = xmbFloat(e, "angle_deviation", 0);
                        if (const hp::XmbValue* a = e.attr("algorithm")) sh.algorithm = hp::lower(a->str) == "zpass" ? 0 : 1;
                        if (const hp::XmbValue* v = e.attr("vector"); v && v->type != hp::XmbType::String)
                            for (int k = 0; k < 3; ++k) sh.vector[k] = v->f[k];
                        if (std::getenv("BENTLEY_AGL_SHADOW_DEBUG"))
                            for (const auto& [h, v] : e.attrs)
                                std::printf("viewer: Shadow %s = '%s' %g %g %g (type %d)\n", hp::hackpackXmbNames().name(h).c_str(), v.str.c_str(), v.f[0], v.f[1], v.f[2], int(v.type));
                    } else if (tag == "Camera") {
                        out.hasCamera = true, out.fov = xmbFloat(e, "fov", 55), out.nearZ = xmbFloat(e, "nearz", 1), out.farZ = xmbFloat(e, "farz", 1000);
                        xmbColour(e, "color", out.clear);   // (the frame's clear colour)
                    } else if (tag == "Texture") {
                        out.textureGamma = xmbFloat(e, "Gamma", 2.0f);
                    }
                }
                return true;
            }
    }
    return false;
}

// a view from the original's view-projection (rows, as the RSX constants hold it; GL clip space): the camera's
// rotation from its rows, its position from the rows' null space (RENDER.md "Camera")
View viewFromViewProj(const std::array<float, 16>& rows, float aspect) {
    Mat4 vp;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) vp.at(r, c) = rows[size_t(r * 4 + c)];
    auto len3 = [&](int r) { return std::sqrt(vp.at(r, 0) * vp.at(r, 0) + vp.at(r, 1) * vp.at(r, 1) + vp.at(r, 2) * vp.at(r, 2)); };
    // position: rows 0, 1, 3 vanish there
    const float a[3][3] = {{vp.at(0, 0), vp.at(0, 1), vp.at(0, 2)}, {vp.at(1, 0), vp.at(1, 1), vp.at(1, 2)}, {vp.at(3, 0), vp.at(3, 1), vp.at(3, 2)}};
    const float b[3] = {-vp.at(0, 3), -vp.at(1, 3), -vp.at(3, 3)};
    const float det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    float c[3]{};
    for (int k = 0; k < 3; ++k) {
        float m[3][3];
        std::memcpy(m, a, sizeof m);
        for (int r = 0; r < 3; ++r) m[r][k] = b[r];
        c[k] = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])) / det;
    }
    View v;
    const float l0 = len3(0), l1 = len3(1), l3 = len3(3);
    Mat4 view;
    for (int k = 0; k < 3; ++k) view.at(0, k) = vp.at(0, k) / l0, view.at(1, k) = vp.at(1, k) / l1, view.at(2, k) = -vp.at(3, k) / l3;
    for (int r = 0; r < 3; ++r) view.at(r, 3) = -(view.at(r, 0) * c[0] + view.at(r, 1) * c[1] + view.at(r, 2) * c[2]);
    v.view = view;
    v.projection = vp * view.inverse();
    // another picture shape than the original's 16:9: the same vertical field, the horizontal one widened (Hor+)
    if (const float sx = v.projection.at(0, 0), sy = v.projection.at(1, 1); sx != 0 && aspect > 0)
        for (int c = 0; c < 4; ++c) v.projection.at(0, c) *= (sy / aspect) / sx;
    v.hasProjection = true;
    v.fovY = 2.0f * std::atan(1.0f / (l1 / l3)) * 180.0f / 3.14159265f;
    v.aspect = aspect;
    return v;
}

// a level camera (CAMH: x basis, z basis, position; the camera looks down its z axis: RENDER.md "Camera")
View viewFromCamera(const CameraState& c, float aspect) {
    View v;
    const Mat4& w = c.world;
    std::array<float, 3> x{w.at(0, 0), w.at(1, 0), w.at(2, 0)}, y{w.at(0, 1), w.at(1, 1), w.at(2, 1)}, z{w.at(0, 2), w.at(1, 2), w.at(2, 2)},
        p{w.at(0, 3), w.at(1, 3), w.at(2, 3)};
    // GL camera: right = x, up = y (z x x), back = z: the camera looks down -z (camera_001 of SystemCrackerA sits at
    // (0, 50, 40) with z = (0, 0.87, 0.5), i.e. it looks down onto the arena)
    Mat4 view;
    for (int k = 0; k < 3; ++k) view.at(0, k) = x[size_t(k)], view.at(1, k) = y[size_t(k)], view.at(2, k) = z[size_t(k)];
    for (int r = 0; r < 3; ++r) view.at(r, 3) = -(view.at(r, 0) * p[0] + view.at(r, 1) * p[1] + view.at(r, 2) * p[2]);
    v.view = view;
    v.fovY = c.fovY > 1 ? c.fovY : 45.0f;
    v.nearZ = 0.2f, v.farZ = 2000.0f;
    v.aspect = aspect;
    return v;
}
}  // namespace

int ViewerMain(int argc, char** argv) {
    std::string levelName, cameraName, shot, viewprojFile, geom;
    std::string install = defaultInstall().string();
    int width = 1280, height = 720, frames = 0, lighting = -1;
    bool hidden = false, entityOwned = false, post = true, listCameras = false, shadows = true, particles = true;
    AntiAlias aa = AntiAlias::Morphological;
    float shadowIntensity = -1;   // (tests) the shadow colour's alpha instead of the level's
    float outlineWidth = 0;   // (tests) the placed models' outline width
    std::string forcePost;   // (tests) bloom,blur,dof,desat,radial,warp: turned on whatever the level says
    std::string dumpInstances;
    std::vector<std::string> places;   // GEOM@x,y,z,yaw: a model placed (characters the scripts would place)
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--view-level") levelName = next();
        else if (a == "--install") install = next();
        else if (a == "--camera") cameraName = next();
        else if (a == "--viewproj") viewprojFile = next();
        else if (a == "--shot") shot = next();
        else if (a == "--frames") frames = std::atoi(next().c_str());
        else if (a == "--hidden") hidden = true;
        else if (a == "--entity-owned") entityOwned = true;
        else if (a == "--geom") geom = next();
        else if (a == "--no-post") post = false;
        else if (a == "--aa") aa = next() == "off" ? AntiAlias::Off : AntiAlias::Morphological;
        else if (a == "--no-shadows") shadows = false;
        else if (a == "--no-particles") particles = false;
        else if (a == "--outline") outlineWidth = float(std::atof(next().c_str()));   // (tests: the placed models' outline)
        else if (a == "--shadow-intensity") shadowIntensity = float(std::atof(next().c_str()));
        else if (a == "--force-post") forcePost = next();
        else if (a == "--lighting") lighting = std::atoi(next().c_str());
        else if (a == "--list-cameras") listCameras = true;
        else if (a == "--dump-instances") dumpInstances = next();
        else if (a == "--place") places.push_back(next());
        // (the display options, RENDER.md "Internal resolution, upscaling, MSAA"; shots: build/qol-shots/hp-aa)
        else if (a == "--msaa" || a == "--internal-res" || a == "--fsr" || a == "--sharpness") {
            DisplayOptions d = GetDisplayOptions();
            const std::string v = next();
            if (a == "--msaa") d.msaa = std::atoi(v.c_str());
            else if (a == "--internal-res") d.internalHeight = std::atoi(v.c_str());
            else if (a == "--sharpness") d.upscaleSharpness = std::atoi(v.c_str());
            else d.upscale = v != "off", d.upscalePreset = v == "off" ? d.upscalePreset : std::atoi(v.c_str());
            SetDisplayOptions(d);
        }
        else if (a == "--size") {
            const std::string v = next();
            std::sscanf(v.c_str(), "%dx%d", &width, &height);
        }
    }
    if (levelName.empty()) {
        std::fprintf(stderr, "usage: Bentley-Release --view-level NAME [--install DIR] [--camera NAME | --viewproj FILE] [--shot OUT.png]\n");
        return 2;
    }
    std::vector<uint8_t> cooked;
    LevelSettings settings;
    bool haveSettings = false;
    try {
        hp::Installed inst(install);
        haveSettings = readLevelSettings(inst, levelName, settings);
        // (the shadow-map light draws in the hub only: RENDER.md "Shadows")
        settings.shadow.map = hp::lower(levelName) == "frontend";
        const hp::FileRec* f = findLevel(inst, levelName);
        if (!f) {
            std::fprintf(stderr, "viewer: no level %s in %s\n", levelName.c_str(), install.c_str());
            return 1;
        }
        cooked = inst.rebuild(*f);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "viewer: %s: %s\n", install.c_str(), e.what());
        return 1;
    }
    // (headless, BENTLEY_HEADLESS=1 / --headless: main set up GLFW's null platform and lavapipe; never a visible window)
    if (const char* hl = std::getenv("BENTLEY_HEADLESS"); hl && *hl && std::strcmp(hl, "0") != 0) hidden = true;
    if (!cane::initGlfw()) return 1;
    if (shot.size() && !frames) frames = 3;
    GLFWwindow* window = OpenWindow(width, height, !hidden, "Bentley's Hackpack (viewer)");
    if (!window || !Init()) {
        std::fprintf(stderr, "viewer: no renderer\n");
        return 1;
    }
    std::printf("viewer: renderer %s\n", BackendName());
    LoadOptions lo;
    // (entity-owned models are loaded for --place, and shown only with --entity-owned)
    lo.entityOwned = entityOwned || !places.empty(), lo.onlyGeom = geom;
    std::string error;
    auto level = LoadLevel(cooked, lo, &error);
    if (!level) {
        std::fprintf(stderr, "viewer: %s\n", error.c_str());
        return 1;
    }
    level->name = levelName;
    if (!entityOwned)
        for (auto& in : level->instances)
            if (in.flags & 0x400) in.visible = false;
    for (const auto& pl : places) {
        const size_t at = pl.find('@');
        float x = 0, y = 0, z = 0, yaw = 0;
        int shade = 127;
        if (at == std::string::npos || std::sscanf(pl.c_str() + at + 1, "%f,%f,%f,%f,%d", &x, &y, &z, &yaw, &shade) < 3) continue;
        if (!PlaceModel(*level, pl.substr(0, at), x, y, z, yaw, shade))
            std::fprintf(stderr, "viewer: no model %s\n", pl.substr(0, at).c_str());
        else if (outlineWidth > 0) {
            const float red[4] = {1, 0, 0, 1};
            SetOutline(*level, int(level->instances.size()) - 1, red, outlineWidth);
        }
        if (false) std::fprintf(stderr, "viewer: no model %s\n", pl.substr(0, at).c_str());
    }
    std::printf("viewer: %s: %zu instances, %zu prims, %zu materials, %zu textures, %zu lights, %zu cameras\n", levelName.c_str(),
                level->instances.size(), level->prims.size(), level->materials.size(), level->textures.size(), level->lights.size(),
                level->cameras.size());
    if (forcePost.find("bloom") != std::string::npos) settings.bloom.enable = true;
    if (forcePost.find("blur") != std::string::npos) settings.blur.enable = true, settings.blur.intensity = 0.5f;
    if (forcePost.find("dof") != std::string::npos) settings.dof.enable = true, settings.dof.start = 8;
    if (forcePost.find("desat") != std::string::npos) settings.desaturation.enable = true;
    if (forcePost.find("radial") != std::string::npos) settings.radialBlur.enable = true;
    if (forcePost.find("warp") != std::string::npos) settings.warp.enable = true;
    if (shadowIntensity >= 0) settings.shadow.intensity = shadowIntensity;
    if (entityOwned)
        for (auto& e : level->emitters) e.visible = true;
    SetLevelSettings(*level, settings);
    {
        size_t casters = 0, shown = 0;
        for (const auto& in : level->instances)
            if (in.model >= 0 && level->models[size_t(in.model)].shadowLod >= 0) ++casters, shown += in.visible;
        std::printf("viewer: shadow casters: %zu (%zu visible), shadow map %d\n", casters, shown, int(settings.shadow.map));
        size_t st = 0, mv = 0;
        for (const auto& e : level->emitters) st += e.visible && !e.moving, mv += e.visible && e.moving;
        std::printf("viewer: emitters: %zu (%zu static, %zu moving shown)\n", level->emitters.size(), st, mv);
    }
    std::printf("viewer: Levels.xmb %s: bloom %d, dof %d, desaturation %d, radial blur %d, blur %d, warp %d, shadow %d (%s %.2f; vector %.2f %.2f %.2f)\n",
                haveSettings ? "found" : "not found", settings.bloom.enable, settings.dof.enable, settings.desaturation.enable, settings.radialBlur.enable,
                settings.blur.enable, settings.warp.enable, settings.shadow.enable, settings.shadow.algorithm ? "ZFail" : "ZPass", settings.shadow.intensity, settings.shadow.vector[0],
                settings.shadow.vector[1], settings.shadow.vector[2]);
    if (level->env.found) {
        const auto& e = level->env;
        std::printf("viewer: EnvProps: fov %.1f, fog 0 %d %.1f..%.1f, fog 1 %d %.1f..%.1f max %.2f, cube", e.cameraFov, e.fog[0].enable, e.fog[0].start,
                    e.fog[0].end, e.fog[1].enable, e.fog[1].start, e.fog[1].end, e.fog[1].colour[3]);
        for (const auto& c : e.ambCube) std::printf(" (%.3f %.3f %.3f)", c[0], c[1], c[2]);
        std::printf(", shadow colour %s(%.3f %.3f %.3f %.3f)\n", e.hasShadowColour ? "" : "default ", e.shadowColour[0], e.shadowColour[1], e.shadowColour[2],
                    e.shadowColour[3]);
    }
    if (!dumpInstances.empty()) {
        // name, flags and world transform (row-major 3x4) of every geometry instance: for matching the original's
        // per-draw matrices (tools/hackpack/hp_render_ref.py)
        std::ofstream o(dumpInstances);
        for (const auto& in : level->instances) {
            o << in.name << ' ' << in.flags;
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) o << ' ' << in.world.at(r, c);
            o << '\n';
        }
    }
    if (listCameras)
        for (const auto& c : level->cameras) std::printf("  camera %s fov %.1f\n", c.name.c_str(), c.fovY);
    const float aspect = float(width) / float(height);
    View view;
    if (!viewprojFile.empty()) {
        std::ifstream in(viewprojFile);
        std::array<float, 16> rows{};
        for (auto& r : rows) in >> r;
        view = viewFromViewProj(rows, aspect);
    } else if (!geom.empty() && cameraName.empty()) {
        // one model: framed from its front (+z), its bounding box's centre at the middle of the picture
        float lo[3]{1e30f, 1e30f, 1e30f}, hi[3]{-1e30f, -1e30f, -1e30f};
        for (const auto& in : level->instances)
            for (int pi : level->models[size_t(in.model)].prims) {
                const auto& pr = level->prims[size_t(pi)];
                for (int k = 0; k < 3; ++k)
                    lo[k] = std::min(lo[k], pr.sphere[size_t(k)] - pr.sphere[3]), hi[k] = std::max(hi[k], pr.sphere[size_t(k)] + pr.sphere[3]);
            }
        const float cx = 0.5f * (lo[0] + hi[0]), cy = 0.5f * (lo[1] + hi[1]), cz = 0.5f * (lo[2] + hi[2]);
        const float h = std::max(hi[1] - lo[1], (hi[0] - lo[0]) / aspect) * 0.6f;
        CameraState c;
        c.fovY = 30;
        c.world.at(0, 3) = cx, c.world.at(1, 3) = cy, c.world.at(2, 3) = cz + h / std::tan(15.0f * 3.14159265f / 180.0f);
        view = viewFromCamera(c, aspect);
    } else if (const CameraState* c = level->camera(cameraName.empty() ? std::string("Camera_001") : cameraName)) {
        view = viewFromCamera(*c, aspect);
    } else if (!level->cameras.empty()) {
        view = viewFromCamera(level->cameras.front(), aspect);
    }
    if (level->env.found && !view.hasProjection) view.nearZ = 0.1f, view.farZ = 5000.0f;   // as World::Load (the level start)
    FrameOptions fo;
    fo.keepPicture = true;   // (ReadPixels for --shot)
    fo.post = post, fo.lightingMode = lighting, fo.antiAlias = aa, fo.shadows = shadows, fo.particles = particles;
    for (int n = 0; !glfwWindowShouldClose(window) && (frames == 0 || n < frames); ++n) {
        glfwPollEvents();
        BeginFrame(width, height, fo);
        DrawLevel(*level, view);
        EndFrame(window, true);
        Advance(*level, 1.0f / 60);
    }
    if (!shot.empty()) {
        hp::Image im;
        int w = 0, h = 0;
        if (ReadPixels(im.rgba, w, h)) {
            im.w = uint32_t(w), im.h = uint32_t(h);
            for (size_t i = 3; i < im.rgba.size(); i += 4) im.rgba[i] = 255;
            const hp::Bytes png = hp::encodePng(im);
            std::ofstream(shot, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
            std::printf("viewer: wrote %s\n", shot.c_str());
        }
    }
    level.reset();
    Shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

}  // namespace agl
