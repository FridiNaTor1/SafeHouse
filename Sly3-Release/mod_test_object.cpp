#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_object.h"
#include "mod_test_water.h"
#include "guest_package.h"
#include "alo.h"
#include "hud.h"
#include "joy.h"
#include "player3.h"
#include "region.h"
#include "render.h"
#include "rigid_mod_model.h"
#include "rigid_pose.h"
#include "screenrt.h"
#include "so.h"
#include "step.h"
#include "sw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <glm/gtc/matrix_transform.hpp>
#include <stdexcept>

void InvalidateSceneLookups();
extern int g_iframeMain;

namespace slyforge {
namespace {
constexpr const char* modelPath = "assets/models/vehicles/body.glb";

const char* modeName(unsigned mode)
{
    return mode == behavior::ObjectAir ? "air" : "water";
}

bool trace()
{
    static const bool enabled = std::getenv("SLY3_OBJECT_TRACE") != nullptr;
    return enabled;
}

std::shared_ptr<sly3::MODRIGIDMODEL> readLocalPreview(const std::filesystem::path& path)
{
    SafeGuestPath(path);
#ifdef _WIN32
    // Keep an ordinary local file pinned against writes and replacements while
    // the bounded GLB loader opens it. A reparse point is never a preview.
    struct Pinned {
        HANDLE file;
        ~Pinned() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
    } pin{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                      FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (pin.file == INVALID_HANDLE_VALUE || GetFileType(pin.file) != FILE_TYPE_DISK
        || !GetFileInformationByHandle(pin.file, &info) || info.nNumberOfLinks != 1
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        throw "invalid local object preview";
#endif
    if (!std::filesystem::is_regular_file(path) || std::filesystem::hard_link_count(path) != 1
        || std::filesystem::file_size(path) > 32u * 1024 * 1024) throw "invalid local object preview";
    return sly3::ReadTestObjectPreview(path, requestedGroundPreview);
}

// Gameplay coordinates are cm, +X forward, +Y camera left, +Z up.
glm::vec3 position(const behavior::ObjectFrame& frame)
{
    const auto p = frame.position;
    return glm::vec3(p.z, -p.x, p.y) * 100.f;
}

glm::mat4 attitude(const behavior::ObjectFrame& frame)
{
    auto m = glm::rotate(glm::mat4(1), glm::radians(-frame.yaw), glm::vec3(0,0,1));
    m = glm::rotate(m, glm::radians(-frame.pitch), glm::vec3(0,1,0));
    return glm::rotate(m, glm::radians(frame.roll), glm::vec3(1,0,0));
}

unsigned buttons(unsigned held)
{
    using namespace behavior;
    unsigned result = 0;
    if (held & BTN_Cross) result |= ObjectCross;
    if (held & BTN_Square) result |= ObjectSquare;
    if (held & BTN_L1) result |= ObjectL1;
    if (held & BTN_R1) result |= ObjectR1;
    if (held & BTN_L2) result |= ObjectL2;
    if (held & BTN_R2) result |= ObjectR2;
    if (held & BTN_Triangle) result |= ObjectTriangle;
    return result;
}

float stick(float value)
{
    if (!std::isfinite(value) || std::abs(value) < .1f) return 0.f;
    return std::clamp(value, -1.f, 1.f);
}

}

#include "mod_test_deck.inc"

std::shared_ptr<sly3::MODRIGIDMODEL> readLocalObjectPreview()
{
    try {
        if (requestedObjectPreview.empty()) throw "missing local object preview";
        return readLocalPreview(requestedObjectPreview);
    } catch (const char* error) {
        throw std::runtime_error(error);
    }
}

std::shared_ptr<TestObject> TestObject::load(const std::filesystem::path& home, const std::string& id,
                                             const behavior::PartLayout* parts, unsigned worldSerial, bool enableDeck)
{
    try {
        using json = nlohmann::json;
        const auto definition = GuestJson(ReadGuestFile(home / "vehicles.json", 4096));
        const auto mode = requestedObjectMode;
        if (enableDeck && mode != behavior::ObjectWater) throw "deck requires water test mode";
        const json expected{{"schemaVersion",1}, {"vehicles",json::array()},
                            {"object",{{"id",id},{"mode",modeName(mode)},{"model",modelPath}}}};
        if ((mode != behavior::ObjectAir && mode != behavior::ObjectWater) || definition != expected
            || !definition.at("schemaVersion").is_number_integer()) throw "test mode or asset contract mismatch";
        const auto path = home / modelPath;
        SafeGuestPath(path);
        if (!std::filesystem::is_regular_file(path) || std::filesystem::hard_link_count(path) != 1
            || std::filesystem::file_size(path) > 1024 * 1024) throw "invalid test object GLB";
        auto object = std::make_shared<TestObject>();
        object->model = sly3::ReadTestObjectModel(path);
        object->key = id;
        object->serial = worldSerial;
        if (parts) {
            if (!behavior::valid({behavior::Vehicle, behavior::ModelLayout}, *parts)) throw "invalid object node layout";
            object->layout = std::make_shared<const sly3::RigidPose>(*object->model, std::span(parts->nodes, parts->count));
        }
        if (!requestedObjectPreview.empty()) {
            // Validate the package and its layout above even in preview mode.
            // Its node indices never apply to a different, local mesh.
            object->layout.reset();
            object->model = readLocalObjectPreview();
        }
        glm::vec3 low(1001.f), high(-1001.f);
        for (const auto& g : object->model->geometry->aglob)
            for (const auto& v : g.avtx) {
                low = glm::min(low, v.pos);
                high = glm::max(high, v.pos);
            }
        object->center = (low + high) * .5f;
        object->halfSize = (high - low) * .5f;
        if (!requestedObjectPreview.empty()) {
            const auto span = (high - low) * .01f;
            std::printf("sly-runtime: guest object preview %s batches=%zu images=%zu size=%.3f,%.3f,%.3f pose=off\n",
                        id.c_str(), object->model->geometry->aglob.size(), object->model->bitmaps.size(),
                        span.y, span.z, span.x);
        }
        object->frame.header = {behavior::Vehicle, behavior::ObjectControl};
        object->frame.mode = mode;
        object->frame.position = {0, mode == behavior::ObjectAir ? std::max(3.f, -.01f * low.z) : 0.f, 12.f};
        if (mode == behavior::ObjectWater) {
            object->waterline = low.z + .14f * (high.z - low.z);
            if (enableDeck) {
                object->deck = std::make_shared<TestDeck>(*object);
                sly3::AppendTestDeckEffects(*object->model->geometry);
            }
            sly3::AppendTestWake(*object->model->geometry, object->halfSize.x, object->halfSize.y);
        }
        std::printf("sly-runtime: guest object %s mode=%s ready, %zu meshes, %zu triangles\n",
                    id.c_str(), modeName(mode), object->model->parts.size(), object->model->triangles);
        return object;
    } catch (const char* reason) {
        std::fprintf(stderr, "sly-runtime: rejected guest object %s: %s\n", id.c_str(), reason);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "sly-runtime: rejected guest object %s: %s\n", id.c_str(), error.what());
    }
    return {};
}

bool TestObject::sample(bool available)
{
    ready = available && !(g_joy.grfbtn & BTN_Start);
    if (ready && (g_joy.grfbtnPressed & BTN_Circle)) {
        paused = !paused;
        std::printf("guest object: %s %s\n", key.c_str(), paused ? "paused" : "resumed");
    }
    if (!ready || paused) {
        frame.held = frame.pressed = 0;
        return available;
    }
    const auto held = g_joy.grfbtn;
    frame.held = buttons(held) | (deck ? deck->flags() : 0u);
    frame.pressed |= buttons(g_joy.grfbtnPressed);
    frame.leftX = (held & (BTN_Right | BTN_Left)) ? float(bool(held & BTN_Right) - bool(held & BTN_Left)) : stick(g_joy.xLeft);
    frame.leftY = (held & (BTN_Up | BTN_Down)) ? float(bool(held & BTN_Up) - bool(held & BTN_Down)) : stick(g_joy.yLeft);
    frame.rightX = stick(g_joy.xRight);
    frame.rightY = stick(g_joy.yRight);
    return true;
}

void TestObject::advance(const behavior::DeckResult& reply, float dt, unsigned long long tick)
{
    const auto& out = reply.motion;
    // The guest supplies velocities, never world transforms or actor handles.
    const float heading = glm::radians(frame.yaw + .5f * out.yawRate * dt);
    frame.yaw = std::remainder(frame.yaw + out.yawRate * dt, 360.f);
    frame.pitch = out.pitch;
    frame.roll = out.roll;
    auto& p = frame.position;
    const auto previous = p;
    p.x = std::clamp(p.x + dt * (std::sin(heading) * out.forward + std::cos(heading) * out.right), -200.f, 200.f);
    p.z = std::clamp(p.z + dt * (std::cos(heading) * out.forward - std::sin(heading) * out.right), -200.f, 200.f);
    if (frame.mode == behavior::ObjectWater) {
        sly3::AdvanceTestSea(dt);
        if (deck) {
            deck->advance(reply, dt);
            if (trace())
                std::printf("guest deck: frame=%llu key=%s state=%s xyz=%.2f,%.2f,%.2f flags=%u action=%u cooldown=%.3f uses=%u\n",
                            tick, key.c_str(), deck->returning ? "return" : deck->onFoot ? "walk" : "helm",
                            deck->point.x, deck->point.y, deck->point.z, deck->flags(), reply.action,
                            deck->cooldown, deck->uses);
        }
        const float dx = p.x - previous.x, dz = p.z - previous.z;
        wakeSpeed = std::hypot(dx, dz) / dt;
        if (wakeSpeed > .1f) wakeHeading = -std::atan2(dx, dz);
    } else {
        // Project the whole tilted AABB onto the floor normal.
        const auto m = attitude(frame);
        const glm::vec3 normal(m[0].z, m[1].z, m[2].z);
        const float clearance = glm::dot(glm::abs(normal), halfSize) - glm::dot(normal, center);
        p.y = std::clamp(p.y + dt * out.up, std::max(0.f, .01f * clearance), 75.f);
    }
    if (trace())
        std::printf("guest object: frame=%llu key=%s mode=%s left=%.3f,%.3f right=%.3f,%.3f held=%u xyz=%.4f,%.4f,%.4f yaw=%.3f pitch=%.3f roll=%.3f\n",
                    tick, key.c_str(), modeName(frame.mode), frame.leftX, frame.leftY, frame.rightX, frame.rightY,
                    frame.held, p.x, p.y, p.z, frame.yaw, frame.pitch, frame.roll);
}

void TestObject::camera(CAMERA& view) const
{
    const float yaw = glm::radians(-frame.yaw);
    const glm::vec3 up(0,0,1), ahead(std::cos(yaw),std::sin(yaw),0);
    const float distance = std::max(400.f, model->geometry->sRadius * 2.45f);
    auto target = position(frame) + up * (center.z - waterline);
    view.pos = target - ahead * distance + up * (.45f * distance);
    if (deck && deck->focus > 0.f) {
        const float u = deck->focus, blend = u*u*(3.f - 2.f*u);
        const auto feet = position(frame) + glm::mat3(attitude(frame)) * deck->point;
        const auto focus = feet + up * (deck->beam * .10f);
        // Look over the starboard quarter instead of straight through the
        // rear mast. The chase camera remains unchanged while steering.
        const auto right = glm::cross(ahead, up);
        const auto eye = focus + deck->beam * (1.72f*up - ahead + .51f*right);
        target = glm::mix(target, focus, blend);
        view.pos = glm::mix(view.pos, eye, blend);
    }
    const auto forward = glm::normalize(target - view.pos);
    const auto left = glm::normalize(glm::cross(up, forward));
    view.mat = glm::mat3(forward, left, glm::cross(forward, left));
    view.fovY = 50.f;
    view.yaw = deck && deck->focus > 0.f ? glm::degrees(std::atan2(forward.y, forward.x)) : -frame.yaw;
    view.pitch = glm::degrees(std::asin(forward.z));
    view.fMat = true;
}

void TestObject::drawHint() const
{
    if (!deck || !ready || paused) return;
    const auto* font = PfontHud();
    const auto* icons = PfontHudIcons();
    if (!font || !icons) return;
    const bool nl = LangText() == LANG_Dutch;
    const auto state = deck->flags();
    std::string text;
    if (!deck->onFoot) text = nl ? "&2L&. Ga aan dek" : "&2L&. Walk on deck";
    else if (deck->returning) text = nl ? "Terug naar het roer" : "Returning to the wheel";
    else {
        text = nl ? "&2L&. Naar het roer" : "&2L&. Take the wheel";
        if (state & behavior::StationReady) text += nl ? "     &2X&. Golf maken" : "     &2X&. Make a wave";
        else if (state & (behavior::AtPort | behavior::AtStarboard)) text += nl ? "     Even wachten" : "     Recharging";
        else text += nl ? "     Loop naar een ring" : "     Walk to a ring";
    }
    constexpr float z = 16750000.f;
    const float x = deck->onFoot ? 0.f : 196.f;
    const float half = !deck->onFoot ? 78.f : deck->returning ? 113.f : 189.f;
    const float size = deck->onFoot ? 15.f : 13.f;
    g_hud.FillScreenRect(320+x-half, deck->onFoot ? 357.f : 361.f, 320+x+half, 388,
                         glm::vec4(13, 30, 48, deck->onFoot ? 176.f : 105.f), z / 16777216.f);
    if (deck->cooldown > 0.f && deck->onFoot && !deck->returning)
        g_hud.FillScreenRect(320-half, 385, 320+half-2*half*deck->cooldown/TestDeck::interval, 388,
                             glm::vec4(92, 228, 220, 233), (z+32) / 16777216.f);
    g_hud.DrawTextBox(*font, icons, text, x, ((deck->onFoot ? 364.f : 367.f)-224.f)*1.1f, size, 1, 1, 0, 0, 1, 0,
                      glm::vec4(243, 244, 224, 0), glm::vec4(1), glm::vec4(0), z+100, false);
}

TestObjectDrawScope::TestObjectDrawScope(SCENE& scene, SW* world, const std::vector<ALO*>& actors) : scene(scene)
{
    const auto* object = currentTestObject(world);
    if (!object) return;
    const auto& frame = object->frame;
    const auto origin = position(frame);
    const auto hull = glm::translate(glm::mat4(1), origin) * attitude(frame);
    const auto base = glm::translate(hull, glm::vec3(0,0,-object->waterline));
    SCENEGLOBSET draw;
    draw.pglobset = object->model->geometry;
    const auto& globs = draw.pglobset->aglob;
    draw.fTransform = draw.fBounds = true;
    draw.posBounds = glm::vec3(base[3]);
    draw.sBoundsRadius = draw.pglobset->sRadius;
    draw.fPosLight = true;
    draw.posLight = draw.posBounds;
    draw.sRadiusLight = draw.sBoundsRadius;
    draw.apglInst.resize(globs.size());
    draw.afVisible.assign(globs.size(), 1);
    draw.amatGlob.assign(globs.size(), base);
    if (object->layout)
        if (const auto* snapshot = currentPose(behavior::Vehicle, object->key))
            object->layout->Apply(draw, object->key, *snapshot);
    if (frame.mode == behavior::ObjectWater) {
        if (object->deck) object->deck->effects(draw, hull);
        const auto wake = glm::rotate(glm::translate(glm::mat4(1), origin + glm::vec3(0,0,1)), object->wakeHeading, glm::vec3(0,0,1));
        const float stretch = std::clamp(object->wakeSpeed * .10f, .33f, 1.35f);
        draw.afVisible.back() = object->wakeSpeed > .1f;
        draw.amatGlob.back() = glm::scale(wake, glm::vec3(stretch, .78f + .22f * stretch, 1));
        draw.sBoundsRadius = std::max(draw.sBoundsRadius, globs.back().sRadius * 1.8f + std::abs(object->waterline) + 1.f);
    }
    if (!globs.front().pgl) {
        SCENE upload;
        upload.aglobset.push_back(draw);
        BuildSceneGpu(upload);
    }
    if (!globs.front().pgl) return;
    if (object->deck) player = std::make_unique<DeckDrawing>(scene, world, actors, *object, hull);
    if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
    scene.aglobset.push_back(std::move(draw));
    appended = true;
    if (trace() && g_iframeMain % 30 == 0)
        std::printf("guest object draw: frame=%d key=%s batches=%zu wake=%d\n", g_iframeMain,
                    object->key.c_str(), globs.size(), int(object->wakeSpeed > .1f));
}

TestObjectDrawScope::~TestObjectDrawScope()
{
    if (appended) scene.aglobset.pop_back();
}
}
#endif
