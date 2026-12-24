#pragma once

#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/spatial.h"
#include "../crv.h"
#include "../game/sly3.h"
#include "../nav.h"
#include "../so.h"
#include "../sw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <type_traits>
#include <vector>

namespace slyforge::spatialApi {
using namespace ::sly::spatial;

inline glm::vec3 vec(Point p) { return {p.x, p.y, p.z}; }
inline Point point(glm::vec3 p) { return {p.x, p.y, p.z}; }
inline bool finite(glm::vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool valid(Point p) {
    return finite(vec(p)) && glm::all(glm::lessThanEqual(glm::abs(vec(p)), glm::vec3(MaxCoordinate)));
}
inline glm::vec3 unit(glm::vec3 v) {
    const float length = glm::length(v);
    return length > 0.f && std::isfinite(length) ? v / length : glm::vec3(0.f);
}
inline glm::vec3 center(const SOE& entry) {
    return entry.pxf ? glm::vec3(entry.pxf->matWorld[3]) : glm::vec3(0.f);
}

// Read the same attachments as the engine's static + dynamic queries. Never
// flush dirty lists or update a live transform from an untrusted guest call.
// The sphere narrow phase uses temporary marks, so give it private geometry.
template<class Visit>
Status entries(glm::vec3 a, glm::vec3 b, float radius, bool water, Visit visit) {
    if (g_physw.apoxa.size() > 32768) return Status::Limit;
    const glm::vec3 low = glm::min(a, b) - radius, high = glm::max(a, b) + radius;
    size_t remaining = 32768, geometry = 131072;
    for (const OXA* box : g_physw.apoxa) {
        if (!box || !box->pso || !box->pso->fInWorld || (box->grf & 4)) continue;
        if (!(box->grf & 1) && (glm::any(glm::lessThan(box->posMax, low)) ||
                                glm::any(glm::greaterThan(box->posMin, high)))) continue;
        if (box->apsoe.size() > remaining) return Status::Limit;
        remaining -= box->apsoe.size();
        for (const SOE* entry : box->apsoe) {
            if (!entry || entry->f50 || !entry->palo || !entry->palo->fInWorld) continue;
            if (water ? !FCidDerivedFrom(entry->palo->Cid(), S3CID(0x59)) : entry->f48) continue;
            if (entry->bsp.abspn.empty()) {
                if (!entry->f49 || !(entry->sRadius > 0.f)) continue;
                if (!finite(center(*entry)) || !std::isfinite(entry->sRadius)) return Status::NotReady;
                if (auto result = visit(*entry); result != Status::Ok) return result;
                continue;
            }
            const auto& g = entry->geomWorld;
            const size_t cost = entry->bsp.abspn.size() + g.asurf.size() + g.apos.size() + g.aedge.size();
            if (cost > geometry) return Status::Limit;
            geometry -= cost;
            if (g.asurf.empty()) return Status::NotReady;
            const bool dirty = entry->pxf && entry->nStampWorld != entry->pxf->nStamp;
            SOE scratch;
            if (dirty || radius > 0.f) {
                scratch.palo = entry->palo;
                scratch.bsp = entry->bsp;
                scratch.geomWorld = g;
                if (dirty) TransformGeom(entry->pxf->matWorld, entry->geomLocal, &scratch.geomWorld);
                entry = &scratch;
            }
            if (auto result = visit(*entry); result != Status::Ok) return result;
        }
    }
    return Status::Ok;
}

inline void nearest(Hit& out, const SOE& entry, glm::vec3 origin, glm::vec3 delta,
                    float t, glm::vec3 normal) {
    const float distance = glm::length(delta) * t;
    if (!(t >= 0.f && t <= 1.f) || (out.hit && distance >= out.distance)) return;
    out = {1, distance, point(origin + delta * t), point(unit(normal)), entry.palo->oid, entry.palo->Cid()};
}

inline Status rayExcept(const Ray& req, Hit& out, const ALO* ignore) {
    if (!valid(req.origin) || !valid(req.direction) || !(req.distance > 0.f && req.distance <= MaxDistance))
        return Status::Invalid;
    const auto a = vec(req.origin), direction = unit(vec(req.direction));
    const auto b = a + direction * req.distance;
    if (a == b) return Status::Invalid;
    return entries(a, b, 0.f, false, [&](const SOE& entry) {
        if (ignore && entry.palo == ignore) return Status::Ok;
        LSG clip;
        if (ClipSegmentEntry(&entry, a, b, 1, &clip))
            nearest(out, entry, a, b - a, clip.t0, glm::vec3(clip.plane0));
        return Status::Ok;
    });
}

inline Status raycast(const Ray& req, Hit& out) {
    return rayExcept(req,out,nullptr);
}

inline bool contact(const SOE& entry, glm::vec3 p, float radius, Contact& out) {
    glm::vec3 normal, position;
    if (entry.bsp.abspn.empty()) {
        const auto d = p - center(entry);
        if (glm::length(d) > entry.sRadius + radius) return false;
        normal = unit(d);
        position = p - normal * radius;
    } else {
        std::vector<glm::vec3> positions;
        std::vector<glm::vec4> planes;
        std::vector<int> kinds;
        std::vector<const void*> tags;
        if (!CsbiSphereEntry(p, &entry, nullptr, 1, radius, &positions, &planes, &kinds, &tags)) return false;
        normal = unit(glm::vec3(planes[0]));
        position = kinds[0] && finite(positions[0]) ? positions[0] : p;
    }
    out = {point(position), point(normal), entry.palo->oid, entry.palo->Cid()};
    return true;
}

inline Status overlap(const Sphere& req, Contacts& out) {
    if (!valid(req.center) || !(req.radius > 0.f && req.radius <= MaxRadius)) return Status::Invalid;
    const auto p = vec(req.center);
    return entries(p, p, req.radius, false, [&](const SOE& entry) {
        Contact item;
        if (!out.truncated && contact(entry, p, req.radius, item)) {
            if (out.count == MaxContacts) out.truncated = 1;
            else out.items[out.count++] = item;
        }
        return Status::Ok;
    });
}

// First intersection of a moving point with a ball at the origin. Project
// onto the plane perpendicular to an edge to test its cylindrical part too.
inline double firstTime(glm::dvec3 offset, glm::dvec3 delta, double radius) {
    const double c = glm::dot(offset, offset) - radius * radius;
    if (c <= 0.) return 0.;
    const double b = glm::dot(offset, delta);
    const double disc = b * b - glm::dot(delta, delta) * c;
    if (b >= 0. || disc < 0.) return 2.;
    return c / (-b + std::sqrt(disc));
}

inline Status sweepExcept(const SweepRequest& req, Hit& out, const ALO* ignore) {
    if (!valid(req.from) || !valid(req.to) || !(req.radius > 0.f && req.radius <= MaxRadius))
        return Status::Invalid;
    const auto a = vec(req.from), b = vec(req.to), d = b - a;
    if (a == b || glm::length(d) > MaxDistance) return Status::Invalid;
    const glm::dvec3 start(a), delta(d);
    size_t work = 1048576;
    return entries(a, b, req.radius, false, [&](const SOE& entry) {
        if (ignore && entry.palo == ignore) return Status::Ok;
        Contact initial;
        if (contact(entry, a, req.radius, initial)) {
            nearest(out, entry, a, d, 0.f, vec(initial.normal));
            return Status::Ok;
        }
        auto ball = [&](glm::vec3 c, double r) {
            const auto offset = start - glm::dvec3(c);
            const double t = firstTime(offset, delta, r);
            if (t <= 1.) nearest(out, entry, a, d, float(t), glm::vec3(offset + delta * t));
        };
        if (entry.bsp.abspn.empty()) {
            ball(center(entry), double(req.radius) + entry.sRadius);
            return Status::Ok;
        }
        // A first touch is on a face, an edge or a vertex. The offset trace
        // clips against the actual BSP, including holes and concave pieces.
        const auto& g = entry.geomWorld;
        for (const auto& face : g.asurf) {
            const auto n = face.normal;
            if (glm::dot(n, d) >= 0.f || glm::dot(n, a) - face.gDot < req.radius ||
                glm::dot(n, b) - face.gDot > req.radius) continue;
            if (entry.bsp.abspn.size() > work) return Status::Limit;
            work -= entry.bsp.abspn.size();
            const auto offset = n * req.radius;
            LSG clip;
            if (ClipSegmentEntry(&entry, a - offset, b - offset, 1, &clip))
                nearest(out, entry, a, d, clip.t0, glm::vec3(clip.plane0));
        }
        for (const auto& edge : g.aedge) {
            if (edge.ipos0 >= g.apos.size() || edge.ipos1 >= g.apos.size()) return Status::NotReady;
            const glm::dvec3 p(g.apos[edge.ipos0]), axis = glm::dvec3(g.apos[edge.ipos1]) - p;
            const double length2 = glm::dot(axis, axis);
            if (!(length2 > 0.)) continue;
            const double u = glm::dot(start - p, axis) / length2, v = glm::dot(delta, axis) / length2;
            const auto offset = start - p - axis * u, velocity = delta - axis * v;
            const double t = firstTime(offset, velocity, req.radius);
            if (t <= 1. && u + t*v >= 0. && u + t*v <= 1.)
                nearest(out, entry, a, d, float(t), glm::vec3(offset + velocity * t));
        }
        for (auto v : g.apos) ball(v, req.radius);
        return Status::Ok;
    });
}

inline Status sweep(const SweepRequest& req, Hit& out) {
    return sweepExcept(req,out,nullptr);
}

inline Status depth(const Point& req, Depth& out) {
    if (!valid(req)) return Status::Invalid;
    const auto a = vec(req), b = a + glm::vec3(0.f, 0.f, MaxDistance);
    std::array<LSG, 65> clips{};
    int count = 0;
    auto result = entries(a, b, 0.f, true, [&](const SOE& entry) {
        count += ClipSegmentEntry(&entry, a, b, int(clips.size()) - count, clips.data() + count);
        return count == int(clips.size()) ? Status::Limit : Status::Ok;
    });
    if (result != Status::Ok) return result;
    // Merge only the continuous column containing the point. A separate
    // pool above the point must not increase the reported depth.
    std::sort(clips.begin(), clips.begin() + count, [](const LSG& l, const LSG& r) { return l.t0 < r.t0; });
    float t = 0.f;
    for (int i = 0; i < count && clips[i].t0 <= t; ++i) t = std::max(t, clips[i].t1);
    if (t >= 1.f) return Status::Limit;
    out = {unsigned(t > 0.f), t * MaxDistance};
    return Status::Ok;
}

inline Status zone(const ZoneRequest& req, Zone& out) {
    // Host::checkWorld validates req.world against this module before dispatch.
    if (!req.world || req.reserved || !valid(req.position)) return Status::Invalid;
    constexpr int base = S3CID(0x0F);
    size_t remaining = 65536;
    for (int cid = base; cid < g_acls[base].cidLast && cid < CID_Max; ++cid) {
        for (LO* lo : g_psw->mpcidaplo[cid]) {
            if (!remaining) return Status::Limit;
            --remaining;
            if (!lo || !lo->fInWorld) continue;
            const auto* z = static_cast<const LOXGEOM*>(lo);
            if (z->bsp.abspn.empty()) continue;
            if (z->bsp.abspn.size() > remaining) return Status::Limit;
            remaining -= z->bsp.abspn.size();
            const glm::vec3 local(glm::inverse(MatWorldLox(z)) * glm::vec4(vec(req.position), 1.f));
            if (finite(local) && IbspFindPoint(BSPREF(z->bsp, z->geom), 0, int(z->bsp.abspn.size()), local) != IBSP_NONE) {
                out = {1, z->oid, z->Cid()};
                return Status::Ok;
            }
        }
    }
    return Status::Ok;
}

inline Status path(const PathRequest& req, Path& out) {
    if (!valid(req.start) || !valid(req.goal)) return Status::Invalid;
    if (req.agent != 0) return Status::Unsupported;
    if (!g_psw->fNavReady) return Status::NotReady;
    const auto* region = PregionAt(vec(req.start), false);
    if (!region || !region->pmesh || !region->pmesh->fInWorld || region != PregionAt(vec(req.goal), false))
        return Status::Ok;
    if (region->avtx.size() > 4096 || region->anode.size() > 16384 || region->apoly.size() > 128)
        return Status::Limit;
    glm::vec3 a, b;
    if (!FNavPoint(region, vec(req.start), &a) || !FNavPoint(region, vec(req.goal), &b)) return Status::Ok;
    if (!finite(a) || !finite(b)) return Status::NotReady;
    auto clear = [&](glm::vec3 from, glm::vec3 to) {
        return !FNavBlocked(region, from, to, 0) && !PpolyOnSegment(region, from, to);
    };
    if (clear(a, b)) {
        out.points[0] = point(a);
        out.points[1] = point(b);
        out.count = 2;
        return Status::Ok;
    }
    // CposNavPath merges steps within 50 cm and may truncate the path before
    // merging. Give it room for the entire graph, then verify every segment
    // through the actual goal. Never expose the follower's fallback stub.
    std::vector<glm::vec4> route(region->avtx.size() + 3);
    const int count = CposNavPath(region, a, b, int(route.size()), route.data());
    if (!count) return Status::Ok;
    if (count > int(MaxWaypoints)) return Status::Limit;
    Path verified{};
    verified.points[verified.count++] = point(a);
    glm::vec3 prev = a;
    for (int i = 1; i <= count; ++i) {
        const auto next = i < count ? glm::vec3(route[i]) : b;
        if (!finite(next)) return Status::NotReady;
        if (next == prev) continue;
        if (!clear(prev, next)) return Status::Ok;
        if (verified.count == MaxWaypoints) return Status::Limit;
        verified.points[verified.count++] = point(next);
        prev = next;
    }
    out = verified;
    return Status::Ok;
}

template<class Request, class Reply>
int32_t invoke(const void* input, uint32_t inputSize, void* output, uint32_t outputSize,
               Status (*query)(const Request&, Reply&)) {
    static_assert(std::is_trivially_copyable_v<Request> && std::is_trivially_copyable_v<Reply>);
    static_assert(sizeof(Request) <= 1024 && sizeof(Reply) <= 1024 && alignof(Request) <= 8 && alignof(Reply) <= 8);
    if (!input || inputSize != sizeof(Request) || !output || outputSize != sizeof(Reply))
        return int32_t(Status::Invalid);
    if (!g_psw) return int32_t(Status::NotReady);
    Request req;
    Reply reply{};
    std::memcpy(&req, input, sizeof(req));
    const auto result = query(req, reply);
    if (result == Status::Ok) std::memcpy(output, &reply, sizeof(reply));
    return int32_t(result);
}
} // namespace slyforge::spatialApi

namespace slyforge {
inline int32_t spatialQuery(uint32_t opcode, const void* input, uint32_t inputSize, void* output, uint32_t outputSize) {
    using namespace spatialApi;
    switch (opcode) {
    case Raycast: return invoke(input, inputSize, output, outputSize, raycast);
    case Overlap: return invoke(input, inputSize, output, outputSize, overlap);
    case Sweep: return invoke(input, inputSize, output, outputSize, sweep);
    case GetDepth: return invoke(input, inputSize, output, outputSize, depth);
    case GetZone: return invoke(input, inputSize, output, outputSize, zone);
    case FindPath: return invoke(input, inputSize, output, outputSize, path);
    default: return int32_t(Status::Unsupported);
    }
}
} // namespace slyforge
