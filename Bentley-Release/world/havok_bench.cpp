// --bench-havok LEVEL OUT (developers): what a level's Havok data costs at load and per frame, and the decoded results
// for comparisons between builds / install formats (notes/FORMATS.md "Native Havok (codec 7)", measurements):
//   - the level's cooked bytes (agl::CookedBytes: every leaf read and decoded from the install) and its chunk parse,
//     with the decode time per install codec;
//   - AnimLib: the index, every animation decoded (time, the worst single one, the heap it keeps), the skeletons;
//   - the physics files (HVKD) loaded into bphys bodies;
//   - sampling: every clip at 64 times (the per-call cost a frame pays per animated entity);
//   - OUT.poses.bin (every sample's bits), OUT.skel.txt, OUT.phys.txt: compared with `cmp` between two runs.
#include "agl/bentley_agl.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

#include "ape/apefs.h"
#include "ape/leveldef.h"
#include "agl/agl.h"
#include "../../ape-common/world/anim.h"
#include "hackpack/hp_gltf.h"
#include "hackpack/hp_install.h"
#if BENTLEY_PHYSICS
#if __has_include("bphys_native.h")
#include "bphys_native.h"
#define BENCH_NATIVE_PHYSICS 1
#else
#include "bphys_hkx.h"
#endif
#endif

namespace world {

namespace {
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
size_t heapUsed() {
#if defined(__GLIBC__)
    return mallinfo2().uordblks;
#else
    return 0;
#endif
}
uint32_t fnv(const void* p, size_t n, uint32_t h = 2166136261u) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
    return h;
}
#if BENTLEY_PHYSICS
void dumpShape(FILE* f, const bphys::Shape* s, int depth) {
    std::fprintf(f, "%*sshape", depth * 2, "");
    if (!s) return (void)std::fprintf(f, " none\n");
    std::fprintf(f, " type %d radius %a", int(s->type), s->radius);
    switch (s->type) {
    case bphys::ShapeType::Box: {
        auto* b = static_cast<const bphys::BoxShape*>(s);
        std::fprintf(f, " half %a %a %a\n", b->half.x, b->half.y, b->half.z);
        break;
    }
    case bphys::ShapeType::Capsule: {
        auto* c = static_cast<const bphys::CapsuleShape*>(s);
        std::fprintf(f, " a %a %a %a b %a %a %a\n", c->a.x, c->a.y, c->a.z, c->b.x, c->b.y, c->b.z);
        break;
    }
    case bphys::ShapeType::Cylinder: {
        auto* c = static_cast<const bphys::CylinderShape*>(s);
        std::fprintf(f, " a %a %a %a b %a %a %a r %a\n", c->a.x, c->a.y, c->a.z, c->b.x, c->b.y, c->b.z, c->cylRadius);
        break;
    }
    case bphys::ShapeType::ConvexVertices: {
        auto* c = static_cast<const bphys::ConvexVerticesShape*>(s);
        std::fprintf(f, " verts %zu %08x planes %zu %08x\n", c->verts.size(), fnv(c->verts.data(), c->verts.size() * sizeof(bphys::Vec3)), c->planes.size(),
                     fnv(c->planes.data(), c->planes.size() * 4));
        break;
    }
    case bphys::ShapeType::ConvexTranslate:
    case bphys::ShapeType::ConvexTransform: {
        auto* c = static_cast<const bphys::ConvexTransformShape*>(s);
        std::fprintf(f, " t %a %a %a r %a %a %a %a s %a %a %a\n", c->xf.t.x, c->xf.t.y, c->xf.t.z, c->xf.r.x, c->xf.r.y, c->xf.r.z, c->xf.r.w, c->scale.x,
                     c->scale.y, c->scale.z);
        dumpShape(f, c->child.get(), depth + 1);
        break;
    }
    case bphys::ShapeType::Mesh: {
        auto* m = static_cast<const bphys::MeshShape*>(s);
        std::fprintf(f, " verts %zu %08x tris %zu %08x mats %zu %08x %08x weld %u %zu %08x nodes %zu %08x order %08x neighbour %08x\n", m->verts.size(),
                     fnv(m->verts.data(), m->verts.size() * sizeof(bphys::Vec3)), m->tris.size(), fnv(m->tris.data(), m->tris.size() * 4),
                     m->materials.size(), fnv(m->materials.data(), m->materials.size() * sizeof(bphys::MeshMaterial)),
                     fnv(m->triMaterial.data(), m->triMaterial.size() * 2), unsigned(m->weldingType), m->weldingInfo.size(),
                     fnv(m->weldingInfo.data(), m->weldingInfo.size() * 2), m->nodes.size(), fnv(m->nodes.data(), m->nodes.size() * sizeof(m->nodes[0])),
                     fnv(m->order.data(), m->order.size() * 4), fnv(m->neighbour.data(), m->neighbour.size() * 4));
        break;
    }
    default: std::fprintf(f, "\n");
    }
}
#endif
}  // namespace

int Dev_BenchHavok(const std::string& level, const std::string& out) {
    ape::ApeLevelDef_LoadLevelList("Scripts/Sly4HackPackLevels.xml");
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(level));
    if (!def) return std::fprintf(stderr, "no level %s\n", level.c_str()), 2;
    ape::ApeLevelDef_LoadLevelXml(*def);
    ape::ApeLevel lv;
    auto t0 = Clock::now();
    if (!ape::ApeLevel_Load(*def, lv) || lv.packs.empty()) return std::fprintf(stderr, "level %s did not load\n", level.c_str()), 2;
    auto t1 = Clock::now();
    std::printf("level %s: open %.2f ms\n", level.c_str(), ms(t0, t1));

    // the cooked bytes, as agl::LoadLevel builds them (3 times: the first reads the packs from disk / cache)
    std::vector<uint8_t> bytes;
    double best = 1e30;
    for (int i = 0; i < 3; ++i) {
        t0 = Clock::now();
        bytes = agl::CookedBytes(*lv.packs.front());
        t1 = Clock::now();
        std::printf("  CookedBytes run %d: %.2f ms (%zu bytes)\n", i, ms(t0, t1), bytes.size());
        best = std::min(best, ms(t0, t1));
    }
    // per codec: read and decode times of the leaves
    {
        const ape::CookedTree& tree = *lv.packs.front();
        double readMs[8]{}, decodeMs[8]{};
        size_t count[8]{}, stored[8]{};
        for (size_t i = 0; i < tree.NodeCount(); ++i) {
            if (tree.Node(i).blob == 0xFFFFFFFF) continue;
            const unsigned c = std::min(7u, unsigned(tree.LeafCodec(i)));
            auto a = Clock::now();
            const hp::Bytes s = tree.LeafData(i);
            auto b = Clock::now();
            const hp::Bytes d = c == 7 ? s : hp::decode(hp::Codec(c), s);   // (codec 7 stays as stored: CookedBytes)
            auto e = Clock::now();
            readMs[c] += ms(a, b), decodeMs[c] += ms(b, e), ++count[c], stored[c] += s.size();
        }
        for (unsigned c = 0; c < 8; ++c)
            if (count[c])
                std::printf("  codec %u %-14s %6zu leaves %10zu bytes: read %8.2f ms, decode %8.2f ms\n", c, hp::codecName(uint16_t(c)), count[c], stored[c],
                            readMs[c], decodeMs[c]);
    }
    t0 = Clock::now();
    const hp::Cooked cooked = hp::Cooked::parse(bytes);
    t1 = Clock::now();
    std::printf("  Cooked::parse %.2f ms\n", ms(t0, t1));
    {   // the render layer's CPU side of the load (agl::LoadLevel before the GPU uploads): scene records + meshes
        t0 = Clock::now();
        const hp::LevelDraw draw = hp::LevelDraw::build(cooked, true);
        t1 = Clock::now();
        std::printf("  LevelDraw::build %.2f ms (%zu models)\n", ms(t0, t1), draw.models.size());
    }

    AnimLib lib;
    t0 = Clock::now();
    lib.Index(cooked);
    t1 = Clock::now();
    std::printf("  AnimLib::Index %.3f ms, %zu animations\n", ms(t0, t1), lib.Count());
    std::vector<std::string> names = lib.Names();
    std::sort(names.begin(), names.end());
    const size_t heap0 = heapUsed();
    double total = 0, worst = 0;
    std::string worstName;
    std::vector<const AnimClip*> clips;
    size_t ok = 0;
    for (const auto& n : names) {
        auto a = Clock::now();
        const AnimClip* c = lib.Find(n);
        auto b = Clock::now();
        total += ms(a, b);
        if (ms(a, b) > worst) worst = ms(a, b), worstName = n;
        clips.push_back(c);
        ok += c != nullptr;
    }
    const size_t heap1 = heapUsed();
    std::printf("  animations decoded: %zu of %zu in %.2f ms (worst %.3f ms: %s), heap kept %.1f KiB\n", ok, names.size(), total, worst, worstName.c_str(),
                double(heap1 - heap0) / 1024.0);
    // skeletons: every clip's skeleton name (the first call reads them all)
    std::vector<std::string> skelNames;
    for (const AnimClip* c : clips)
        if (c && std::find(skelNames.begin(), skelNames.end(), c->skeletonName) == skelNames.end()) skelNames.push_back(c->skeletonName);
    std::sort(skelNames.begin(), skelNames.end());
    t0 = Clock::now();
    const hp::hk::Skeleton* any = lib.Skeleton(skelNames.empty() ? std::string("none") : skelNames.front());
    t1 = Clock::now();
    (void)any;
    std::printf("  skeletons read: %.2f ms, heap now %.1f KiB above the start\n", ms(t0, t1), double(heapUsed() - heap0) / 1024.0);
    if (FILE* f = std::fopen((out + ".skel.txt").c_str(), "w")) {
        auto dump = [&](const char* what, const std::string& n, const hp::hk::Skeleton* s) {
            if (!s) return (void)std::fprintf(f, "%s %s: none\n", what, n.c_str());
            std::fprintf(f, "%s %s: %s bones %zu floats %zu slots %zu\n", what, n.c_str(), s->name.c_str(), s->bones.size(), s->referenceFloats.size(),
                         s->floatSlots.size());
            for (size_t i = 0; i < s->bones.size(); ++i) {
                const auto& q = s->reference[i];
                std::fprintf(f, "  %s %d t %a %a %a r %a %a %a %a s %a %a %a\n", s->bones[i].c_str(), s->parents[i], q.t[0], q.t[1], q.t[2], q.r[0], q.r[1], q.r[2],
                             q.r[3], q.s[0], q.s[1], q.s[2]);
            }
            for (float x : s->referenceFloats) std::fprintf(f, "  float %a\n", x);
            for (const auto& x : s->floatSlots) std::fprintf(f, "  slot %s\n", x.c_str());
        };
        for (const auto& n : skelNames) dump("skeleton", n, lib.Skeleton(n));
        for (size_t i = 0; i < clips.size(); ++i)
            if (clips[i] && clips[i]->skeleton) dump("clip skeleton", names[i], clips[i]->skeleton.get());
        std::fclose(f);
    }

    // sampling: every clip at 64 times
    if (FILE* f = std::fopen((out + ".poses.bin").c_str(), "wb")) {
        std::vector<hp::hk::Qs> tracks;
        std::vector<float> floats;
        size_t calls = 0, trackCount = 0;
        double sampleMs = 0;
        for (size_t i = 0; i < clips.size(); ++i) {
            const AnimClip* c = clips[i];
            if (!c) continue;
            std::fwrite(names[i].c_str(), 1, names[i].size() + 1, f);
            for (int k = 0; k <= 63; ++k) {
                const float t = c->duration * float(k) / 63.0f;
                auto a = Clock::now();
                c->Sample(t, tracks, &floats);
                auto b = Clock::now();
                sampleMs += ms(a, b), ++calls, trackCount += tracks.size();
                std::fwrite(tracks.data(), sizeof(hp::hk::Qs), tracks.size(), f);
                std::fwrite(floats.data(), 4, floats.size(), f);
                const auto m = c->Motion(t);
                std::fwrite(m.data(), 4, 4, f);
            }
            std::fprintf(f, "%zu %zu %zu", c->trackNames.size(), c->trackToBone.size(), c->floatSlots.size());
            for (const auto& n : c->trackNames) std::fprintf(f, " %s", n.c_str());
            for (int b : c->trackToBone) std::fprintf(f, " %d", b);
            for (const auto& n : c->floatSlots) std::fprintf(f, " %s", n.c_str());
            std::fprintf(f, " %s %a\n", c->skeletonName.c_str(), c->duration);
        }
        std::fclose(f);
        // the same again, timed only (no output): the steady per-call cost
        auto a = Clock::now();
        size_t calls2 = 0;
        for (int rep = 0; rep < 4; ++rep)
            for (const AnimClip* c : clips)
                if (c)
                    for (int k = 0; k <= 63; ++k) c->Sample(c->duration * float(k) / 63.0f, tracks, &floats), ++calls2;
        auto b = Clock::now();
        std::printf("  sampling: %zu calls, %.2f tracks per call; first pass %.3f us per call, steady %.3f us per call (%.1f ns per track)\n", calls,
                    calls ? double(trackCount) / double(calls) : 0.0, calls ? sampleMs * 1000.0 / double(calls) : 0.0,
                    calls2 ? ms(a, b) * 1000.0 / double(calls2) : 0.0, calls2 && trackCount ? ms(a, b) * 1e6 / double(calls2) / (double(trackCount) / double(calls)) : 0.0);
    }

    // the per-frame track -> bone mapping World::Update does for an animated entity: by name over the skeleton (the
    // string search it did every frame), and the clip's cached map (AnimClip::BoneMap, computed once per skeleton)
    {
        size_t pairs = 0, frames = 0;
        double searchMs = 0, mapMs = 0;
        std::vector<int> bones;
        for (const AnimClip* c : clips) {
            const hp::hk::Skeleton* sk = c ? lib.Skeleton(c->skeletonName) : nullptr;
            if (!sk) continue;
            ++pairs;
            auto a = Clock::now();
            for (int rep = 0; rep < 16; ++rep) {
                bones.assign(c->trackNames.size() > c->trackToBone.size() ? c->trackNames.size() : c->trackToBone.size(), -1);
                for (size_t t = 0; t < bones.size(); ++t) {
                    if (t < c->trackNames.size() && !c->trackNames[t].empty()) {
                        for (size_t k = 0; k < sk->bones.size(); ++k)
                            if (sk->bones[k] == c->trackNames[t]) {
                                bones[t] = int(k);
                                break;
                            }
                    } else if (t < c->trackToBone.size())
                        bones[t] = c->trackToBone[t];
                }
                ++frames;
            }
            auto b = Clock::now();
            searchMs += ms(a, b);
#if __has_include("../../ape-common/havok_native.h")
            a = Clock::now();
            size_t sum = 0;
            for (int rep = 0; rep < 16; ++rep) sum += c->BoneMap(*sk).size();
            b = Clock::now();
            mapMs += ms(a, b);
            (void)sum;
#endif
        }
        std::printf("  bone mapping (%zu clip / skeleton pairs): name search %.3f us per entity frame, cached map %.3f us\n", pairs,
                    frames ? searchMs * 1000.0 / double(frames) : 0.0, frames ? mapMs * 1000.0 / double(frames) : 0.0);
    }

#if BENTLEY_PHYSICS
    // physics: every pack's HVKH / HVKD pair
    if (FILE* f = std::fopen((out + ".phys.txt").c_str(), "w")) {
        double physMs = 0;
        size_t files = 0, bodies = 0;
        const size_t ph0 = heapUsed();
        std::vector<bphys::HkxPhysics> keep;
        for (const auto& pack : lv.packs) {
            if (!pack) continue;
            for (size_t i = 0; i + 1 < pack->NodeCount(); ++i) {
                const ape::CookedNode& h = pack->Node(i);
                const ape::CookedNode& d = pack->Node(i + 1);
                if (std::memcmp(h.tag, "HVKH", 4) != 0 || std::memcmp(d.tag, "HVKD", 4) != 0 || d.blob == 0xFFFFFFFF) continue;
                const ape::Bytes data = pack->LeafData(i + 1);
                bphys::HkxPhysics p;
                std::string err;
                auto a = Clock::now();
#if BENCH_NATIVE_PHYSICS
                const bool okp = bphys::loadNativePhysics(data.data(), data.size(), p, &err);
#else
                const bool okp = bphys::loadHkxPhysics(data.data(), data.size(), p, &err);
#endif
                auto b = Clock::now();
                physMs += ms(a, b), ++files;
                std::fprintf(f, "file %zu: %s %s systems %zu bodies %zu\n", i, okp ? "ok" : "failed", err.c_str(), p.systems.size(), p.bodies.size());
                for (const auto& s : p.systems) std::fprintf(f, "  system %s\n", s.c_str());
                if (p.hasWorldCinfo)
                    std::fprintf(f, "  world %a %a %a %a %a %a %d %d %a %d sim %d\n", p.world.gravity.x, p.world.gravity.y, p.world.gravity.z,
                                 p.world.collisionTolerance, p.world.solverTau, p.world.solverDamp, p.world.solverIterations, p.world.solverMicrosteps,
                                 p.world.contactRestingVelocity, int(p.world.enableDeactivation), p.simulationType);
                for (size_t k = 0; k < p.bodies.size(); ++k) {
                    const bphys::BodyCinfo& c = p.bodies[k];
                    std::fprintf(f, "  body %s sys %zu motion %d quality %d pos %a %a %a rot %a %a %a %a com %a %a %a mass %a inv %a %a %a lv %a %a %a av %a %a %a "
                                    "damp %a %a maxv %a %a grav %a deact %d mat %a %a %a %d filter %08x pen %a trig %d\n",
                                 c.name.c_str(), p.bodySystem[k], int(c.motion), int(c.quality), c.position.x, c.position.y, c.position.z, c.rotation.x,
                                 c.rotation.y, c.rotation.z, c.rotation.w, c.centerOfMassLocal.x, c.centerOfMassLocal.y, c.centerOfMassLocal.z, c.mass,
                                 c.inertiaInvLocal.x, c.inertiaInvLocal.y, c.inertiaInvLocal.z, c.linearVelocity.x, c.linearVelocity.y, c.linearVelocity.z,
                                 c.angularVelocity.x, c.angularVelocity.y, c.angularVelocity.z, c.linearDamping, c.angularDamping, c.maxLinearVelocity,
                                 c.maxAngularVelocity, c.gravityFactor, int(c.deactivationClass), c.material.friction, c.material.restitution,
                                 c.material.rollingFrictionMultiplier, int(c.material.responseType), c.collisionFilterInfo, c.allowedPenetrationDepth,
                                 int(c.trigger));
                    dumpShape(f, c.shape.get(), 2);
                }
                bodies += p.bodies.size();
                keep.push_back(std::move(p));
            }
        }
        std::fclose(f);
        std::printf("  physics: %zu files, %zu bodies in %.2f ms, heap kept %.1f KiB\n", files, bodies, physMs, double(heapUsed() - ph0) / 1024.0);
    }
#endif
    std::printf("  CookedBytes best of 3: %.2f ms\n", best);
    return 0;
}

}  // namespace world
