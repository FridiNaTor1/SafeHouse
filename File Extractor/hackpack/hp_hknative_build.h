#pragma once
// Bentley's Hackpack: the installer's side of the native Havok form (ape-common/havok_native.h): an original Havok file (the
// big-endian packfile or the tagfile) -> one HKN1 blob, through our generic reader (hk::read). Also the physics records
// from a hk::Doc (the dev tools' path into bphys) and the checks (the native samples against hk::SplineAnimation's).
#include <functional>

#include "../../ape-common/havok_native.h"
#include "hp_anim.h"

namespace hp::hkn {

// ---------------------------------------------------------------- physics records from the generic reader
namespace detail {
inline const hk::Object* st(const hk::Object& o, std::string_view n) {
    const hk::Value* v = o.get(n);
    return v && v->k == hk::Value::Struct ? v->st.get() : nullptr;
}
inline void v3(const hk::Object& o, std::string_view n, float out[3]) {
    const auto* v = o.vec(n);
    for (int i = 0; i < 3; ++i) out[i] = v && v->size() >= 3 ? (*v)[size_t(i)] : 0.0f;
}
inline uint32_t valueAt(const hk::Value* v, size_t k) {
    if (v->k == hk::Value::Ints) return k < v->ints.size() ? uint32_t(v->ints[k]) : 0;
    if (v->k == hk::Value::Bytes_) return k < v->bytes.size() ? v->bytes[k] : 0;
    return 0;
}
}  // namespace detail

struct PhysExtract {
    const hk::Doc& d;
    PhysRecords r;
    std::map<const hk::Object*, int32_t> shapeIds;

    int32_t shape(const hk::Object* s) {
        using namespace detail;
        if (!s) return -1;
        if (auto it = shapeIds.find(s); it != shapeIds.end()) return it->second;
        PhysShapeRec x{};
        x.child = -1;
        x.radius = s->r("radius");
        x.className = r.addString(s->cls);
        if (s->cls == "hkpSphereShape") x.kind = ShapeSphere;
        else if (s->cls == "hkpBoxShape") x.kind = ShapeBox, v3(*s, "halfExtents", x.a);
        else if (s->cls == "hkpCapsuleShape") x.kind = ShapeCapsule, v3(*s, "vertexA", x.a), v3(*s, "vertexB", x.b);
        else if (s->cls == "hkpCylinderShape") x.kind = ShapeCylinder, v3(*s, "vertexA", x.a), v3(*s, "vertexB", x.b), x.cylRadius = s->r("cylRadius");
        else if (s->cls == "hkpConvexVerticesShape") {
            x.kind = ShapeConvexVertices;
            std::vector<float> pts;
            if (const hk::Value* rv = s->get("rotatedVertices"))  // hkFourTransposedPoints: x[4] y[4] z[4]
                for (const auto& e : rv->a)
                    if (e.st)
                        if (const auto* f = e.st->vec("vertices"); f && f->size() >= 12)
                            for (size_t k = 0; k < 4; ++k) pts.insert(pts.end(), {(*f)[k], (*f)[4 + k], (*f)[8 + k]});
            pts.resize(std::min<size_t>(pts.size() / 3, size_t(std::max<int64_t>(0, s->i("numVertices")))) * 3);
            x.points = uint32_t(r.f32.size()), x.pointCount = uint32_t(pts.size() / 3);
            r.f32.insert(r.f32.end(), pts.begin(), pts.end());
            if (const auto* p = s->vec("planeEquations")) {
                x.planes = uint32_t(r.f32.size()), x.planeCount = uint32_t(p->size());
                r.f32.insert(r.f32.end(), p->begin(), p->end());
            }
        } else if (s->cls == "hkpConvexTranslateShape" || s->cls == "hkpConvexTransformShape") {
            x.kind = s->cls == "hkpConvexTranslateShape" ? ShapeConvexTranslate : ShapeConvexTransform;
            if (x.kind == ShapeConvexTranslate) v3(*s, "translation", x.a);
            else if (const auto* q = s->vec("transform"); q && q->size() >= 12) {
                x.transformCount = 12;
                for (int k = 0; k < 12; ++k) x.transform[k] = (*q)[size_t(k)];
            }
        } else if (s->cls == "hkpMoppBvTreeShape") x.kind = ShapeMopp;
        else if (s->cls == "hkpStorageExtendedMeshShape") x.kind = ShapeMesh;
        else x.kind = ShapeUnsupported;
        // the record goes in before its children (a child's index is its own)
        const int32_t id = int32_t(r.shapes.size());
        r.shapes.push_back(x);
        shapeIds[s] = id;
        if (x.kind == ShapeConvexTranslate || x.kind == ShapeConvexTransform) {
            const hk::Object* cs = st(*s, "childShape");
            const int32_t c = shape(cs ? d.obj(cs->get("childShape")) : nullptr);
            r.shapes[size_t(id)].child = c;
        } else if (x.kind == ShapeMopp) {
            const hk::Object* cs = st(*s, "child");
            const int32_t c = shape(cs ? d.obj(cs->get("childShape")) : nullptr);
            r.shapes[size_t(id)].child = c;
        } else if (x.kind == ShapeMesh) {
            mesh(*s, r.shapes[size_t(id)]);
        }
        return id;
    }
    void mesh(const hk::Object& s, PhysShapeRec& x) {
        using namespace detail;
        x.triangleRadius = s.r("triangleRadius");
        const hk::Value* subs = s.get("trianglesSubparts");
        const hk::Value* stor = s.get("meshstorage");
        std::vector<PhysSubpartRec> out;
        for (size_t i = 0; subs && stor && i < subs->size() && i < stor->size(); ++i) {
            const hk::Object* sp = subs->a[i].st.get();
            const hk::Object* ms = d.obj(&stor->a[i]);
            if (!sp || !ms) continue;
            PhysSubpartRec p{};
            if (const auto* q = sp->vec("transform"); q && q->size() >= 12) {
                p.transformCount = 12;
                for (int k = 0; k < 12; ++k) p.transform[k] = (*q)[size_t(k)];
            }
            if (const auto* vv = ms->vec("vertices")) {
                p.vertices = uint32_t(r.f32.size()), p.vertexFloats = uint32_t(vv->size() / 4 * 4);
                r.f32.insert(r.f32.end(), vv->begin(), vv->begin() + long(p.vertexFloats));
            }
            p.materials = uint32_t(r.materials.size());
            if (const hk::Value* mats = ms->get("materials"))
                for (const auto& e : mats->a)
                    if (e.st) r.materials.push_back({e.st->r("friction"), e.st->r("restitution"), uint32_t(e.st->i("filterInfo"))});
            p.materialCount = uint32_t(r.materials.size()) - p.materials;
            const hk::Value* mi = ms->get("materialIndices");
            if (!mi || mi->size() == 0) mi = ms->get("materialIndices16");
            p.materialIndices = uint32_t(r.u32.size());
            for (size_t k = 0; mi && k < mi->size(); ++k) r.u32.push_back(valueAt(mi, k));
            p.materialIndexCount = uint32_t(r.u32.size()) - p.materialIndices;
            p.numTriangleShapes = sp->i("numTriangleShapes");
            const hk::Value* idx = ms->get("indices16");
            int per = std::max(3, int(sp->i("indexStriding")) / 2);
            if (!idx || idx->size() == 0) idx = ms->get("indices32"), per = std::max(3, int(sp->i("indexStriding")) / 4);
            if (!idx || idx->size() == 0) idx = ms->get("indices8"), per = std::max(3, int(sp->i("indexStriding")));
            p.per = per;
            p.indices = uint32_t(r.u32.size());
            for (size_t k = 0; idx && k < idx->size(); ++k) r.u32.push_back(valueAt(idx, k));
            p.indexCount = uint32_t(r.u32.size()) - p.indices;
            p.flip = sp->i("flipAlternateTriangles") != 0;
            out.push_back(p);
        }
        x.subparts = uint32_t(r.subparts.size()), x.subpartCount = uint32_t(out.size());
        r.subparts.insert(r.subparts.end(), out.begin(), out.end());
        if (const hk::Value* ss = s.get("shapesSubparts"); ss && ss->size() > 0) x.hasShapeSubparts = 1;
        x.weldingType = int32_t(s.i("weldingType"));
        if (const hk::Value* wi = s.get("weldingInfo"); wi && wi->k == hk::Value::Ints) {
            x.hasWeldingInfo = 1, x.weldingInfo = uint32_t(r.u32.size()), x.weldingInfoCount = uint32_t(wi->ints.size());
            for (int64_t w : wi->ints) r.u32.push_back(uint16_t(w));
        }
    }
    void run() {
        using namespace detail;
        for (const hk::Object* pd : d.all("hkpPhysicsData", hk::hackpackClassLayout())) {
            PhysDataRec dr{};
            if (const hk::Object* wc = d.obj(pd->get("worldCinfo"))) {
                dr.hasWorld = 1;
                v3(*wc, "gravity", dr.gravity);
                dr.collisionTolerance = wc->r("collisionTolerance");
                dr.solverTau = wc->r("solverTau"), dr.solverDamp = wc->r("solverDamp");
                dr.solverIterations = int32_t(wc->i("solverIterations")), dr.solverMicrosteps = int32_t(wc->i("solverMicrosteps"));
                dr.contactRestingVelocity = wc->r("contactRestingVelocity");
                dr.enableDeactivation = wc->i("enableDeactivation") != 0;
                dr.simulationType = int32_t(wc->i("simulationType"));
            }
            dr.systemFirst = uint32_t(r.systems.size());
            const hk::Value* systems = pd->get("systems");
            for (size_t si = 0; systems && si < systems->size(); ++si) {
                const hk::Object* sys = d.obj(&systems->a[si]);
                if (!sys) continue;
                PhysSystemRec sr{r.addString(sys->s("name")), uint32_t(r.bodies.size()), 0};
                const hk::Value* bodies = sys->get("rigidBodies");
                for (size_t bi = 0; bodies && bi < bodies->size(); ++bi) {
                    const hk::Object* b = d.obj(&bodies->a[bi]);
                    if (!b) continue;
                    const hk::Object* coll = st(*b, "collidable");
                    const hk::Object* mat = st(*b, "material");
                    const hk::Object* mot = st(*b, "motion");
                    const hk::Object* ms = mot ? st(*mot, "motionState") : nullptr;
                    const hk::Object* bp = coll ? st(*coll, "broadPhaseHandle") : nullptr;
                    PhysBodyRec c{};
                    c.name = r.addString(b->s("name"));
                    c.shape = shape(coll ? d.obj(coll->get("shape")) : nullptr);
                    c.motionType = mot ? int32_t(mot->i("type")) : 5;
                    c.quality = bp ? int8_t(bp->i("objectQualityType")) : 0;
                    if (mot) c.flags |= BodyMotion;
                    if (ms) {
                        c.flags |= BodyMotionState;
                        if (const auto* t = ms->vec("transform")) {
                            c.flags |= BodyTransform;
                            c.transformCount = uint32_t(std::min<size_t>(t->size(), 16));
                            for (uint32_t k = 0; k < c.transformCount; ++k) c.transform[k] = (*t)[k];
                        }
                        if (const hk::Object* sw = st(*ms, "sweptTransform")) c.flags |= BodySwept, v3(*sw, "centerOfMassLocal", c.centerOfMassLocal);
                        c.linearDamping = ms->r("linearDamping"), c.angularDamping = ms->r("angularDamping");
                        c.maxLinearVelocity = int32_t(ms->i("maxLinearVelocity")), c.maxAngularVelocity = int32_t(ms->i("maxAngularVelocity"));
                        c.deactivationClass = int32_t(ms->i("deactivationClass"));
                    }
                    if (mot) {
                        if (const auto* im = mot->vec("inertiaAndMassInv"); im && im->size() >= 4) {
                            c.flags |= BodyInertia;
                            for (int k = 0; k < 4; ++k) c.inertiaAndMassInv[k] = (*im)[size_t(k)];
                        }
                        v3(*mot, "linearVelocity", c.linearVelocity), v3(*mot, "angularVelocity", c.angularVelocity);
                        c.gravityFactor = mot->r("gravityFactor", 1);
                    }
                    if (mat) {
                        c.flags |= BodyMaterial;
                        c.friction = mat->r("friction"), c.restitution = mat->r("restitution");
                        c.rollingFrictionMultiplier = mat->r("rollingFrictionMultiplier");
                        c.responseType = int32_t(mat->i("responseType"));
                    }
                    if (bp) c.flags |= BodyBroadPhase, c.collisionFilterInfo = uint32_t(bp->i("collisionFilterInfo"));
                    if (coll) c.flags |= BodyCollidable, c.allowedPenetrationDepth = coll->r("allowedPenetrationDepth");
                    r.bodies.push_back(c);
                }
                sr.bodyCount = uint32_t(r.bodies.size()) - sr.bodyFirst;
                r.systems.push_back(sr);
            }
            dr.systemCount = uint32_t(r.systems.size()) - dr.systemFirst;
            r.data.push_back(dr);
        }
    }
};
// the physics records of a document (empty `data` when it has no hkpPhysicsData)
inline PhysRecords physicsRecords(const hk::Doc& d) {
    PhysExtract x{d, {}, {}};
    x.run();
    return std::move(x.r);
}

// ---------------------------------------------------------------- animation tables from the generic reader
struct AnimBuild {
    AnimHeader h{};
    std::vector<uint32_t> blocks;   // block starts (| kBlockNoFloats)
    std::vector<uint32_t> parts;    // part offsets in their block (static rotations: the pool index)
    std::vector<std::array<float, 4>> staticRotations;
    const Bytes* data = nullptr;
    std::vector<int32_t> bindings;
    std::vector<std::string> trackNames;
    std::vector<float> motion;
    std::string skeletonName;
};

// walks the spline stream exactly as hk::SplineAnimation::parse does, recording where each part's data is; throws
// where parse throws (an animation the runtime could not decode stays without its native table)
inline AnimBuild buildAnim(const hk::Object& binding, const hk::Object& o, const hk::Doc& doc) {
    AnimBuild a;
    a.h.duration = o.r("duration");
    const int tracks = int(o.i("numberOfTransformTracks")), floatTracks = int(o.i("numberOfFloatTracks"));
    a.h.numFrames = uint32_t(int(o.i("numFrames")));
    a.h.maxFramesPerBlock = uint32_t(int(o.i("maxFramesPerBlock")));
    a.h.blockDuration = o.r("blockDuration");
    a.h.frameDuration = o.r("frameDuration");
    const bool be = o.i("endian") != 0;
    a.h.flags = be ? AnimBigEndian : 0;
    const hk::Value* data = o.get("data");
    const hk::Value* offs = o.get("blockOffsets");
    const hk::Value* foffs = o.get("floatBlockOffsets");
    if (!data || data->k != hk::Value::Bytes_ || !offs) throw std::runtime_error("spline animation: no data");
    const int maskSize = int(o.i("maskAndQuantizationSize"));
    const int numBlocks = int(o.i("numBlocks"));
    if (tracks < 0 || floatTracks < 0 || numBlocks < 0 || size_t(numBlocks) > offs->ints.size()) throw std::runtime_error("spline animation: bad counts");
    // (the sampler reads each block's masks where they are: the walk below needs them inside the stream)
    a.h.numTracks = uint32_t(tracks), a.h.numFloatTracks = uint32_t(floatTracks), a.h.numBlocks = uint32_t(numBlocks);
    a.h.maskSize = uint32_t(maskSize);
    a.data = &data->bytes;
    const Bytes& d = data->bytes;
    std::map<std::array<uint32_t, 4>, uint32_t> staticIndex;   // (the static rotations' bits -> pool index)
    for (int b = 0; b < numBlocks; ++b) {
        hk::SplineReader r{d, size_t(offs->ints[size_t(b)]), be, nullptr};
        const size_t base = r.o;
        r.need(size_t(tracks) * 4 + size_t(floatTracks));
        std::vector<std::array<uint8_t, 4>> masks(static_cast<size_t>(tracks));
        for (auto& m : masks) m = {r.u8(), r.u8(), r.u8(), r.u8()};
        std::vector<uint8_t> ftypes(static_cast<size_t>(floatTracks));
        for (auto& f : ftypes) f = r.u8();
        r.o = base + size_t(maskSize);
        auto at = [&]() { return uint32_t(r.o - base); };
        auto knots = [&]() {
            const uint16_t n = r.u16();
            const uint8_t deg = r.u8();
            r.need(size_t(n) + size_t(deg) + 2);
            r.o += size_t(n) + size_t(deg) + 2;
            return n;
        };
        auto vec = [&](int quant, uint8_t type) -> uint32_t {
            uint32_t off = 0;
            if (type & 0xF0) {
                off = at();
                const uint16_t n = knots();
                r.align(4, base);
                int splined = 0;
                for (int c = 0; c < 3; ++c) {
                    if (type & (0x10 << c)) r.f32(), r.f32(), ++splined;
                    else if (type & (1 << c)) r.f32();
                }
                for (uint32_t i = 0; i <= n; ++i)
                    for (int c = 0; c < splined; ++c) quant ? (void)r.u16() : (void)r.u8();
                r.align(4, base);
            } else if (type & 0x0F) {
                off = at();
                for (int c = 0; c < 3; ++c)
                    if (type & (1 << c)) r.f32();
            }
            return off;
        };
        auto rot = [&](int q, uint8_t type) -> uint32_t {
            uint32_t off = 0;
            if (type & 0xF0) {
                off = at();
                const uint16_t n = knots();
                r.align(hk::SplineReader::quatAlign(q), base);
                for (uint32_t i = 0; i <= n; ++i) r.quat(q);
            } else if (type & 0x0F) {
                r.align(hk::SplineReader::quatAlign(q), base);
                const std::array<float, 4> v = r.quat(q);
                std::array<uint32_t, 4> key;
                std::memcpy(key.data(), v.data(), 16);
                const auto [it, added] = staticIndex.emplace(key, uint32_t(a.staticRotations.size()));
                if (added) a.staticRotations.push_back(v);
                off = it->second;
            }
            r.align(4, base);
            return off;
        };
        auto scalar = [&](uint8_t type, int quant) -> uint32_t {
            uint32_t off = 0;
            if (type & 0xF0) {
                off = at();
                const uint16_t n = knots();
                r.align(4, base);
                r.f32(), r.f32();
                for (uint32_t i = 0; i <= n; ++i) quant ? (void)r.u16() : (void)r.u8();
                r.align(4, base);
            } else if (type & 0x0F) {
                off = at();
                r.f32();
            }
            return off;
        };
        for (const auto& m : masks) {
            a.parts.push_back(vec(m[0] & 3, m[1]));
            a.parts.push_back(rot((m[0] >> 2) & 0xF, m[2]));
            a.parts.push_back(vec((m[0] >> 6) & 3, m[3]));
        }
        uint32_t start = uint32_t(base);
        if (floatTracks && foffs && size_t(b) < foffs->ints.size()) {
            r.o = base + size_t(foffs->ints[size_t(b)]);
            for (int f = 0; f < floatTracks; ++f) a.parts.push_back(scalar(ftypes[size_t(f)], (ftypes[size_t(f)] & 2) ? 1 : 0));
        } else {
            start |= kBlockNoFloats;
            for (int f = 0; f < floatTracks; ++f) a.parts.push_back(0);
        }
        if (base >= kBlockNoFloats) throw std::runtime_error("spline animation: too large");
        a.blocks.push_back(start);
    }
    for (uint32_t p : a.parts)
        if (p > 0xFFFF) a.h.flags |= AnimWideOffsets;
    a.skeletonName = binding.s("originalSkeletonName");
    if (const hk::Value* t = binding.get("transformTrackToBoneIndices"); t && t->k == hk::Value::Ints)
        for (auto v : t->ints) a.bindings.push_back(int32_t(v));
    if (const hk::Value* at = o.get("annotationTracks"))
        for (const auto& tr : at->a) {
            std::string n = tr.st ? tr.st->s("trackName") : std::string();
            if (const auto k = n.rfind(':'); k != std::string::npos) n = n.substr(k + 1);   // "c:b:sk:Head"
            a.trackNames.push_back(n);
        }
    if (const hk::Object* rf = doc.obj(o.get("extractedMotion")))
        if (const hk::Value* s = rf->get("referenceFrameSamples"); s && s->k == hk::Value::Reals && s->width == 4)
            a.motion.assign(s->f.begin(), s->f.begin() + long(s->size() * 4));
    return a;
}

// ---------------------------------------------------------------- the blob writer
class BlobWriter {
public:
    Bytes b;
    std::string strings;
    size_t pos() const { return b.size(); }
    void align(size_t a) {
        while (b.size() % a) b.push_back(0);
    }
    template <class T>
    uint32_t put(const T& v) {
        const uint32_t o = uint32_t(b.size());
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        b.insert(b.end(), p, p + sizeof(T));
        return o;
    }
    template <class T>
    uint32_t putArray(const std::vector<T>& v) {
        align(4);
        const uint32_t o = uint32_t(b.size());
        if (!v.empty()) {
            const auto* p = reinterpret_cast<const uint8_t*>(v.data());
            b.insert(b.end(), p, p + v.size() * sizeof(T));
        }
        return o;
    }
    uint32_t str(const std::string& s) {
        const uint32_t o = uint32_t(strings.size());
        strings += s;
        strings += '\0';
        return o;
    }
    template <class T>
    void patch(uint32_t at, const T& v) {
        std::memcpy(&b[at], &v, sizeof(T));
    }
};

struct BuildStats {
    bool anim = false, skel = false, phys = false;
    std::string animError;     // why an animation has no native table (the runtime could not decode it either)
    size_t splicedBytes = 0, nativeBytes = 0, tailBytes = 0;
};

// a Havok file's document (+ the file's bytes, for the tail) -> its HKN1 blob; nullopt when it holds nothing the
// runtime reads (keep it as it was)
inline std::optional<Bytes> buildNativeDoc(const hk::Doc& doc, const Bytes& original, BuildStats* stats = nullptr) {
    BuildStats st;
    std::optional<AnimBuild> anim;
    if (const auto bindings = doc.all("hkaAnimationBinding", hk::hackpackClassLayout()); !bindings.empty()) {
        const hk::Object* b = bindings.front();
        const hk::Object* a = doc.obj(b->get("animation"));
        if (a && a->cls == "hkaSplineCompressedAnimation") {
            try {
                anim = buildAnim(*b, *a, doc);
            } catch (const std::exception& e) {
                st.animError = e.what();
            }
        }
    }
    std::optional<hk::Skeleton> skel;
    for (const hk::Object* s : doc.all("hkaSkeleton", hk::hackpackClassLayout())) {
        skel = hk::readSkeleton(*s);
        break;
    }
    std::optional<PhysRecords> phys;
    if (!doc.all("hkpPhysicsData", hk::hackpackClassLayout()).empty()) phys = physicsRecords(doc);
    if (!anim && !skel && !phys) return std::nullopt;

    // the tail: the codec-6 form of a big-endian packfile (exact round trip), else the file as it is
    uint32_t tailCodec = 0;
    Bytes tail = original;
    if (hk::isBigEndianPackfile(original.data(), original.size())) {
        if (auto le = hk::packfileSwapped(original); le && hk::packfileSwapped(*le) == original) tail = std::move(*le), tailCodec = 6;
    }

    BlobWriter w;
    w.b.resize(sizeof(Header));
    Header h{};
    std::memcpy(h.magic, kMagic, 4);
    h.version = kVersion;
    h.tailCodec = tailCodec;
    h.originalSize = uint32_t(original.size());
    std::vector<Splice> splices;
    if (anim) {
        st.anim = true;
        AnimBuild& a = *anim;
        w.align(16);
        h.anim = w.put(a.h);
        a.h.blocks = w.putArray(a.blocks);
        if (a.h.flags & AnimWideOffsets) a.h.parts = w.putArray(a.parts);
        else {
            std::vector<uint16_t> narrow(a.parts.begin(), a.parts.end());
            a.h.parts = w.putArray(narrow);
        }
        a.h.bindings = w.putArray(a.bindings), a.h.bindingCount = uint32_t(a.bindings.size());
        std::vector<TrackName> names;
        for (const auto& n : a.trackNames) names.push_back({nameHash(n), w.str(n)});
        a.h.trackNames = w.putArray(names), a.h.trackNameCount = uint32_t(names.size());
        a.h.motion = w.putArray(a.motion), a.h.motionCount = uint32_t(a.motion.size() / 4);
        a.h.staticRotations = w.putArray(a.staticRotations), a.h.staticRotationCount = uint32_t(a.staticRotations.size());
        a.h.skeletonName = w.str(a.skeletonName);
        w.align(16);
        a.h.data = w.putArray(*a.data), a.h.dataSize = uint32_t(a.data->size());
        w.patch(h.anim, a.h);
        splices.push_back({0, a.h.data, a.h.dataSize});
    }
    if (skel) {
        st.skel = true;
        const hk::Skeleton& k = *skel;
        w.align(16);
        SkelHeader s{};
        h.skel = w.put(s);
        s.name = w.str(k.name);
        s.boneCount = uint32_t(k.bones.size());
        std::vector<TrackName> bones;
        for (const auto& n : k.bones) bones.push_back({nameHash(n), w.str(n)});
        s.bones = w.putArray(bones);
        std::vector<int16_t> parents;
        for (int p : k.parents) parents.push_back(int16_t(p));
        s.parents = w.putArray(parents);
        std::vector<float> ref;
        for (const auto& q : k.reference) {
            ref.insert(ref.end(), q.t.begin(), q.t.end());
            ref.insert(ref.end(), q.r.begin(), q.r.end());
            ref.insert(ref.end(), q.s.begin(), q.s.end());
        }
        s.reference = w.putArray(ref);
        s.referenceFloats = w.putArray(k.referenceFloats), s.referenceFloatCount = uint32_t(k.referenceFloats.size());
        std::vector<uint32_t> slots;
        for (const auto& n : k.floatSlots) slots.push_back(w.str(n));
        s.floatSlots = w.putArray(slots), s.floatSlotCount = uint32_t(slots.size());
        w.patch(h.skel, s);
    }
    if (phys) {
        st.phys = true;
        PhysRecords& r = *phys;
        // the records' strings move into the blob's pool
        auto restring = [&](uint32_t& o) { o = w.str(r.s(o)); };
        for (auto& x : r.systems) restring(x.name);
        for (auto& x : r.bodies) restring(x.name);
        for (auto& x : r.shapes) restring(x.className);
        w.align(16);
        PhysHeader p{};
        h.phys = w.put(p);
        p.data = w.putArray(r.data), p.dataCount = uint32_t(r.data.size());
        p.systems = w.putArray(r.systems), p.systemCount = uint32_t(r.systems.size());
        p.bodies = w.putArray(r.bodies), p.bodyCount = uint32_t(r.bodies.size());
        p.shapes = w.putArray(r.shapes), p.shapeCount = uint32_t(r.shapes.size());
        w.align(8);
        p.subparts = w.putArray(r.subparts), p.subpartCount = uint32_t(r.subparts.size());
        p.materials = w.putArray(r.materials), p.materialCount = uint32_t(r.materials.size());
        p.f32 = w.putArray(r.f32), p.f32Count = uint32_t(r.f32.size());
        p.u32 = w.putArray(r.u32), p.u32Count = uint32_t(r.u32.size());
        w.patch(h.phys, p);
        // the vertex arrays are the packfile's own little-endian floats: held once (spliced out of the tail)
        for (const auto& sp : r.subparts)
            if (sp.vertexFloats * 4 >= 256) splices.push_back({0, p.f32 + sp.vertices * 4, sp.vertexFloats * 4});
    }
    // the splices: find each range in the tail (the first occurrence after the previous one; byte-identical, so any
    // occurrence rebuilds the same file) and cut it out
    std::vector<Splice> used;
    {
        std::vector<std::pair<size_t, Splice>> found;
        for (Splice s : splices) {
            if (!s.size) continue;
            const uint8_t* needle = w.b.data() + s.from;
            const auto it = std::search(tail.begin(), tail.end(), std::boyer_moore_horspool_searcher(needle, needle + s.size));
            if (it == tail.end()) continue;
            s.at = uint32_t(it - tail.begin());
            bool overlap = false;
            for (const auto& [at, f] : found)
                if (s.at < f.at + f.size && f.at < s.at + s.size) overlap = true;
            if (!overlap) found.push_back({s.at, s});
        }
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        Bytes cut;
        cut.reserve(tail.size());
        size_t t = 0;
        for (const auto& [at, s] : found) {
            cut.insert(cut.end(), tail.begin() + long(t), tail.begin() + long(at));
            t = at + s.size;
            used.push_back(s);
            st.splicedBytes += s.size;
        }
        cut.insert(cut.end(), tail.begin() + long(t), tail.end());
        tail = std::move(cut);
    }
    w.align(4);
    h.splicesOffset = uint32_t(w.pos()), h.splices = uint32_t(used.size());
    for (const auto& s : used) w.put(s);
    h.strings = uint32_t(w.pos()), h.stringsSize = uint32_t(w.strings.size());
    w.b.insert(w.b.end(), w.strings.begin(), w.strings.end());
    w.align(16);
    h.nativeSize = uint32_t(w.pos());
    h.tailSize = uint32_t(tail.size());
    w.patch(0, h);
    w.b.insert(w.b.end(), tail.begin(), tail.end());
    st.nativeBytes = h.nativeSize, st.tailBytes = tail.size();
    if (stats) *stats = st;
    return std::move(w.b);
}

inline std::optional<Bytes> buildNative(const Bytes& original, BuildStats* stats = nullptr) {
    if (!hk::isHkx(original.data(), original.size())) return std::nullopt;
    return buildNativeDoc(hk::read(original), original, stats);
}

// ---------------------------------------------------------------- checks (dev tools, tests)
struct VerifyResult {
    size_t samples = 0, mismatches = 0;   // tracks x times compared bit for bit (transforms and float tracks)
    float worst = 0;
    std::string error;
};
// the native animation sampled against hk::SplineAnimation at every frame and between frames, bit for bit
inline VerifyResult verifyAnim(const Bytes& original, const Bytes& blob) {
    VerifyResult v;
    try {
        const hk::Doc doc = hk::read(original);
        const auto bindings = doc.all("hkaAnimationBinding", hk::hackpackClassLayout());
        if (bindings.empty()) return v;
        const hk::Object* a = doc.obj(bindings.front()->get("animation"));
        if (!a || a->cls != "hkaSplineCompressedAnimation") return v;
        const hk::SplineAnimation ref = hk::SplineAnimation::parse(*a);
        const auto view = AnimView::open(blob, 0, blob.size());
        if (!view) return v.error = "no native animation", v;
        std::vector<hk::Qs> x, y;
        std::vector<float> fx, fy;
        const int steps = std::max(2, ref.numFrames) * 2;
        for (int i = 0; i <= steps; ++i) {
            const float t = ref.duration * float(i) / float(steps);
            x = ref.sample(t, &fx);
            view->sample(t, y, &fy);
            if (x.size() != y.size() || fx.size() != fy.size()) return v.error = "track counts differ", v;
            for (size_t k = 0; k < x.size(); ++k) {
                ++v.samples;
                if (std::memcmp(&x[k], &y[k], sizeof(hk::Qs)) != 0) {
                    ++v.mismatches;
                    for (int c = 0; c < 3; ++c) v.worst = std::max(v.worst, std::fabs(x[k].t[size_t(c)] - y[k].t[size_t(c)]));
                }
            }
            if (!fx.empty() && std::memcmp(fx.data(), fy.data(), fx.size() * 4) != 0) ++v.mismatches;
        }
    } catch (const std::exception& e) {
        v.error = e.what();
    }
    return v;
}

}  // namespace hp::hkn
