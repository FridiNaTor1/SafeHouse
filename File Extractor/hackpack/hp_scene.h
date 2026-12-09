#pragma once

#include "../../ape-common/scene.h"
#include "hp_mesh.h"

namespace hp {

inline std::string fieldText(const FieldValue& v, const XmbNames* names = nullptr) {
    char b[160];
    switch (v.type) {
        case FT::U8: case FT::U16: case FT::U32: return std::to_string(v.u);
        case FT::S8: return std::to_string(v.i);
        case FT::Hash: {
            if (!v.u) return "0";
            std::snprintf(b, sizeof b, "%08x", v.u);
            std::string s = b;
            if (names)
                if (auto n = names->find(v.u)) s += "(" + *n + ")";
            return s;
        }
        case FT::F32: return xmbFloat(v.f[0]);
        case FT::V3: return "(" + xmbFloat(v.f[0]) + ", " + xmbFloat(v.f[1]) + ", " + xmbFloat(v.f[2]) + ")";
        case FT::V4: return "(" + xmbFloat(v.f[0]) + ", " + xmbFloat(v.f[1]) + ", " + xmbFloat(v.f[2]) + ", " + xmbFloat(v.f[3]) + ")";
        case FT::Name: return "\"" + v.s + "\"";
        case FT::Rgba: std::snprintf(b, sizeof b, "#%08x", v.u); return b;
    }
    return "?";
}
inline std::string recordText(const Record& r, const XmbNames* names = nullptr) {
    std::string s = r.tag;
    for (const auto& [k, v] : r.fields) s += " " + k + "=" + fieldText(v, names);
    if (r.used > r.size) s += " [short]";
    return s;
}

// the table of a parsed cooked level (its original bytes, as the installer has it)
inline Bytes sceneTableBuild(const Cooked& c) {
    using namespace sceneTable;
    const Level L = Level::load(c);
    const std::vector<const CookedChunk*> order = nodesOf(c);
    std::unordered_map<const CookedChunk*, uint32_t> nodeOf;
    for (uint32_t i = 0; i < order.size(); ++i) nodeOf.emplace(order[i], i);
    auto node = [&](const CookedChunk* ch) {
        if (!ch) return kNone;
        const auto it = nodeOf.find(ch);
        if (it == nodeOf.end()) throw std::runtime_error("scene table: a chunk outside the tree");
        return it->second;
    };
    std::string strings;
    std::map<std::string, uint32_t> strAt;
    auto str = [&](const std::string& v) {
        auto [it, fresh] = strAt.emplace(v, uint32_t(strings.size()));
        if (fresh) strings.append(v), strings.push_back('\0');
        return it->second;
    };
    // the header record's own chunk: the item's first child (instances, definitions), found by its offset
    std::unordered_map<uint32_t, const CookedChunk*> byOffset;
    for (const CookedChunk* ch : order) byOffset.emplace(ch->payloadOffset(), ch);
    std::vector<TexRec> tex;
    std::vector<MatRec> mats;
    std::vector<MeshRec> meshes;
    std::vector<GeomRec> geoms;
    std::vector<LodRec> lods;
    std::vector<BoneRec> bones;
    std::vector<uint32_t> locs, pvs, words, mtlcs, empcs;
    std::vector<DefRec> defs;
    std::vector<float> floats;
    std::vector<InstRec> insts;
    for (const auto& [h, t] : L.textures) tex.push_back({t.nameHash, str(t.name), t.width, t.height, node(t.tgtf)});
    // (materials, definitions: the item's chunks, found again by the hash they were stored under)
    std::map<uint32_t, std::vector<const CookedChunk*>> mtlcOf;
    std::map<uint32_t, std::vector<const CookedChunk*>> empcOf;   // (appended per EMIT item, as load() does)
    std::map<std::pair<uint32_t, uint32_t>, const CookedChunk*> defHeader;   // (kind, key): the last one wins, as in load()
    for (const auto& [prof, it] : c.items()) {
        const std::string_view t = it->name();
        if (t == "MATL") {
            const CookedChunk* h = nullptr;
            std::vector<const CookedChunk*> a;
            for (const auto& k : it->children) {
                if (k.name() == "MTLH" && !h) h = &k;
                if (k.name() == "MTLC") a.push_back(&k);
            }
            if (!h) continue;
            if (auto m = MaterialHeader::parse(h->inlinePayload(c.raw))) mtlcOf[m->nameHash] = a;
        } else if ((t == "LITB" || t == "EMIT" || t == "CAMC" || t == "PNDC" || t == "SPDS") && !it->children.empty()) {
            const Record r = readHeaderRecord(c.raw, it->children[0]);
            const uint32_t kind = t == "LITB" ? 0 : t == "EMIT" ? 1 : t == "CAMC" ? 2 : t == "PNDC" ? 3 : 4;
            defHeader[{kind, Level::defNameHash(r)}] = &it->children[0];
            if (t == "EMIT")
                for (const auto& k : it->children)
                    if (k.name() == "EMPC")
                        for (const auto& e : k.children) empcOf[Level::defNameHash(r)].push_back(&e);
        }
    }
    for (const auto& [h, m] : L.materials) {
        MatRec r{};
        r.nameHash = m.nameHash, r.name = str(m.name), r.diffuseHash = m.diffuseHash, r.envMapHash = m.envMapHash, r.normalMapHash = m.normalMapHash;
        r.specularMapHash = m.specularMapHash, r.decalMapHash = m.decalMapHash, r.shaderTypeHash = m.shaderTypeHash;
        r.version = m.version, r.blendMode = m.blendMode, r.cullMode = m.cullMode, r.flags = m.flags, r.clampModeU = m.clampModeU, r.clampModeV = m.clampModeV;
        r.sortLayer = m.sortLayer, r.envMapType = m.envMapType, r.envMapBlendMode = m.envMapBlendMode;
        std::memcpy(r.diffuseColor, m.diffuseColor.data(), 4), std::memcpy(r.specColor, m.specColor.data(), 4);
        r.specPower = m.specPower;
        r.extraFirst = uint32_t(words.size()), r.extraCount = uint32_t(m.extra.size());
        words.insert(words.end(), m.extra.begin(), m.extra.end());
        r.mtlcFirst = uint32_t(mtlcs.size()), r.mtlcCount = 0;
        if (const auto a = mtlcOf.find(h); a != mtlcOf.end())
            for (const CookedChunk* ch : a->second) mtlcs.push_back(node(ch)), ++r.mtlcCount;
        if (r.mtlcCount != m.anims.size()) throw std::runtime_error("scene table: a material's MTLC");
        mats.push_back(r);
    }
    for (const auto& [h, ch] : L.meshes) meshes.push_back({h, node(ch)});
    for (const auto& [h, g] : L.geoms) {
        GeomRec r{};
        r.nameHash = g.nameHash, r.name = str(g.name), r.headerNode = kNone;
        for (int k = 0; k < 3; ++k) r.bboxMin[k] = g.bboxMin[size_t(k)], r.bboxMax[k] = g.bboxMax[size_t(k)];
        r.animHash = g.animHash, r.lightGroup = g.lightGroup, r.collisionHash = g.collisionHash;
        r.nearZFadeRange = g.nearZFadeRange, r.nearZFadeDist = g.nearZFadeDist, r.shadowZCullDist = g.shadowZCullDist, r.minNearFadeAlpha = g.minNearFadeAlpha;
        r.shadowType = g.shadowType, r.shadowExtrusionLength = g.shadowExtrusionLength, r.shadowLOD = g.shadowLOD;
        r.lodFirst = uint32_t(lods.size()), r.lodCount = uint32_t(g.lods.size());
        for (const auto& [mh, d] : g.lods) lods.push_back({mh, d});
        r.boneFirst = uint32_t(bones.size()), r.boneCount = uint32_t(g.bones.size());
        for (const auto& b : g.bones) {
            BoneRec br{};
            br.nameHash = b.nameHash, br.parentNameHash = b.parentNameHash, br.name = str(b.name);
            for (int k = 0; k < 3; ++k) br.x[k] = b.xBasis[size_t(k)], br.z[k] = b.zBasis[size_t(k)], br.p[k] = b.position[size_t(k)];
            bones.push_back(br);
        }
        geoms.push_back(r);
    }
    // the GEOB items once more for their GEOH and locator chunks (load() keeps the records, not the chunks)
    for (const auto& [prof, it] : c.items()) {
        if (it->name() != "GEOB") continue;
        uint32_t nh = 0;
        const CookedChunk* geoh = nullptr;
        std::vector<uint32_t> lc;
        for (const auto& k : it->children) {
            if (k.name() == "GEOH") geoh = &k, nh = readHeaderRecord(c.raw, k).u("nameHash");
            else if (k.name() == "LOCA")
                for (const auto& sub : k.children)
                    if (sub.name() == "LCRD") lc.push_back(node(&sub));
        }
        for (auto& r : geoms)
            if (r.nameHash == nh) {   // (the last GEOB of a name wins, as in load())
                r.headerNode = node(geoh);
                r.locFirst = uint32_t(locs.size()), r.locCount = uint32_t(lc.size());
                locs.insert(locs.end(), lc.begin(), lc.end());
            }
    }
    auto addDefs = [&](uint32_t kind, const std::map<uint32_t, Record>& m) {
        for (const auto& [key, r] : m) {
            const auto h = defHeader.find({kind, key});
            if (h == defHeader.end()) throw std::runtime_error("scene table: a definition's header");
            DefRec d{kind, key, node(h->second), uint32_t(floats.size() / 9), 0, uint32_t(empcs.size()), 0};
            if (kind == 1)
                if (auto p = empcOf.find(key); p != empcOf.end()) {
                    for (const CookedChunk* ch : p->second) empcs.push_back(node(ch));
                    d.paramCount = uint32_t(p->second.size());
                }
            if (kind == 4)
                if (auto p = L.splinePoints.find(key); p != L.splinePoints.end()) {
                    for (const auto& v : p->second) floats.insert(floats.end(), v.begin(), v.end());
                    d.pointCount = uint32_t(p->second.size());
                    if (p->second.empty()) d.pointFirst = kNone;   // (an SPDP without a whole point: the entry, empty)
                }
            defs.push_back(d);
        }
    };
    addDefs(0, L.lights), addDefs(1, L.emitters), addDefs(2, L.cameras), addDefs(3, L.points), addDefs(4, L.splines);
    // PVS regions: the PVSR chunks in load()'s order
    for (const auto& [prof, it] : c.items())
        if (it->name() == "PVS " || it->name() == "PVS")
            for (const auto& k : it->children)
                if (k.name() == "PVSR") pvs.push_back(node(&k));
    for (const auto& in : L.instances) {
        InstRec r{};
        std::memcpy(r.kind, in.kind.data(), std::min<size_t>(4, in.kind.size()));
        r.nameHash = in.nameHash, r.defHash = in.defHash, r.parentHash = in.parentHash, r.flags = in.flags, r.animHash = in.animHash;
        r.parentPartHash = in.parentPartHash, r.pvsHash = in.pvsHash, r.lightGroup = in.lightGroup;
        r.sortOffset = in.sortOffset, r.fogGroup = in.fogGroup, r.renderPass = in.renderPass;
        for (int k = 0; k < 3; ++k)
            r.local[k] = in.local.x[size_t(k)], r.local[3 + k] = in.local.y[size_t(k)], r.local[6 + k] = in.local.z[size_t(k)], r.local[9 + k] = in.local.p[size_t(k)];
        r.parent = in.parent, r.name = str(in.name), r.itemNode = node(in.chunk);
        insts.push_back(r);
    }
    // write
    Bytes out(16 + 8 * kSections, 0);
    std::memcpy(out.data(), "HSCN", 4);
    auto put = [&](size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) out[at + size_t(k)] = uint8_t(v >> (8 * k));
    };
    put(4, kVersion), put(8, uint32_t(order.size())), put(12, kSections);
    auto section = [&](Section s, const void* p, size_t bytes, size_t count) {
        while (out.size() % 4) out.push_back(0);
        put(16 + 8 * s, uint32_t(out.size())), put(20 + 8 * s, uint32_t(count));
        out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + bytes);
    };
    section(Strings, strings.data(), strings.size(), strings.size());
    section(Textures, tex.data(), tex.size() * sizeof(TexRec), tex.size());
    section(Materials, mats.data(), mats.size() * sizeof(MatRec), mats.size());
    section(Meshes, meshes.data(), meshes.size() * sizeof(MeshRec), meshes.size());
    section(Geoms, geoms.data(), geoms.size() * sizeof(GeomRec), geoms.size());
    section(Lods, lods.data(), lods.size() * sizeof(LodRec), lods.size());
    section(Bones, bones.data(), bones.size() * sizeof(BoneRec), bones.size());
    section(Locators, locs.data(), locs.size() * 4, locs.size());
    section(Defs, defs.data(), defs.size() * sizeof(DefRec), defs.size());
    section(Floats, floats.data(), floats.size() * 4, floats.size());
    section(Instances, insts.data(), insts.size() * sizeof(InstRec), insts.size());
    section(Words, words.data(), words.size() * 4, words.size());
    section(Pvs, pvs.data(), pvs.size() * 4, pvs.size());
    section(Mtlc, mtlcs.data(), mtlcs.size() * 4, mtlcs.size());
    section(Empc, empcs.data(), empcs.size() * 4, empcs.size());
    while (out.size() % 4) out.push_back(0);
    return out;
}

// the table's Level against the chunk walk's (the installer's check; ctest): "" when they agree, else the first difference
inline std::string sceneTableCheck(const Cooked& c, const Bytes& table) {
    const Level a = Level::load(c);
    Level fromTable;
    try {
        fromTable = Level::fromTable(c, table);
    } catch (const std::exception& e) {
        return e.what();
    }
    const Level& b = fromTable;
    auto eqRec = [](const Record& x, const Record& y) {
        if (x.fields.size() != y.fields.size() || x.tag != y.tag) return false;
        for (size_t i = 0; i < x.fields.size(); ++i) {
            const auto &p = x.fields[i].second, &q = y.fields[i].second;
            if (x.fields[i].first != y.fields[i].first || p.u != q.u || p.i != q.i || p.s != q.s || std::memcmp(p.f.data(), q.f.data(), 16) != 0) return false;
        }
        return true;
    };
    auto bits = [](const void* p, const void* q, size_t n) { return std::memcmp(p, q, n) == 0; };
    if (a.textures.size() != b.textures.size()) return "textures";
    for (auto i = a.textures.begin(), j = b.textures.begin(); i != a.textures.end(); ++i, ++j)
        if (i->first != j->first || i->second.name != j->second.name || i->second.width != j->second.width || i->second.height != j->second.height ||
            i->second.tgtf != j->second.tgtf)
            return "texture " + i->second.name;
    if (a.materials.size() != b.materials.size()) return "materials";
    for (auto i = a.materials.begin(), j = b.materials.begin(); i != a.materials.end(); ++i, ++j) {
        const Material &x = i->second, &y = j->second;
        if (i->first != j->first || x.name != y.name || x.version != y.version || x.blendMode != y.blendMode || x.cullMode != y.cullMode || x.flags != y.flags ||
            x.clampModeU != y.clampModeU || x.clampModeV != y.clampModeV || x.sortLayer != y.sortLayer || x.envMapType != y.envMapType ||
            x.envMapBlendMode != y.envMapBlendMode || x.diffuseHash != y.diffuseHash || x.envMapHash != y.envMapHash || x.normalMapHash != y.normalMapHash ||
            x.specularMapHash != y.specularMapHash || x.decalMapHash != y.decalMapHash || x.nameHash != y.nameHash || x.shaderTypeHash != y.shaderTypeHash ||
            x.diffuseColor != y.diffuseColor || x.specColor != y.specColor || !bits(&x.specPower, &y.specPower, 4) || x.extra != y.extra ||
            x.anim.has_value() != y.anim.has_value() || (x.anim && !eqRec(*x.anim, *y.anim)) || x.anims.size() != y.anims.size())
            return "material " + x.name;
        for (size_t k = 0; k < x.anims.size(); ++k)
            if (!eqRec(x.anims[k], y.anims[k])) return "material " + x.name;
    }
    if (a.meshes != b.meshes) return "meshes";
    if (a.geoms.size() != b.geoms.size()) return "geoms";
    for (auto i = a.geoms.begin(), j = b.geoms.begin(); i != a.geoms.end(); ++i, ++j) {
        const GeomDef &x = i->second, &y = j->second;
        bool same = i->first == j->first && x.name == y.name && x.nameHash == y.nameHash && bits(x.bboxMin.data(), y.bboxMin.data(), 12) &&
                    bits(x.bboxMax.data(), y.bboxMax.data(), 12) && x.animHash == y.animHash && x.lightGroup == y.lightGroup && x.collisionHash == y.collisionHash &&
                    bits(&x.nearZFadeRange, &y.nearZFadeRange, 4) && bits(&x.nearZFadeDist, &y.nearZFadeDist, 4) && bits(&x.shadowZCullDist, &y.shadowZCullDist, 4) &&
                    bits(&x.minNearFadeAlpha, &y.minNearFadeAlpha, 4) && x.shadowType == y.shadowType && x.shadowExtrusionLength == y.shadowExtrusionLength &&
                    x.shadowLOD == y.shadowLOD && x.lods.size() == y.lods.size() && x.bones.size() == y.bones.size() && x.locators.size() == y.locators.size();
        for (size_t k = 0; same && k < x.lods.size(); ++k) same = x.lods[k].first == y.lods[k].first && bits(&x.lods[k].second, &y.lods[k].second, 4);
        for (size_t k = 0; same && k < x.bones.size(); ++k)
            same = x.bones[k].nameHash == y.bones[k].nameHash && x.bones[k].parentNameHash == y.bones[k].parentNameHash && x.bones[k].name == y.bones[k].name &&
                   bits(x.bones[k].xBasis.data(), y.bones[k].xBasis.data(), 12) && bits(x.bones[k].zBasis.data(), y.bones[k].zBasis.data(), 12) &&
                   bits(x.bones[k].position.data(), y.bones[k].position.data(), 12);
        for (size_t k = 0; same && k < x.locators.size(); ++k) same = eqRec(x.locators[k], y.locators[k]);
        if (!same) return "geom " + x.name;
    }
    auto eqDefs = [&](const std::map<uint32_t, Record>& x, const std::map<uint32_t, Record>& y) {
        if (x.size() != y.size()) return false;
        for (auto i = x.begin(), j = y.begin(); i != x.end(); ++i, ++j)
            if (i->first != j->first || !eqRec(i->second, j->second)) return false;
        return true;
    };
    if (!eqDefs(a.lights, b.lights) || !eqDefs(a.emitters, b.emitters) || !eqDefs(a.cameras, b.cameras) || !eqDefs(a.points, b.points) || !eqDefs(a.splines, b.splines))
        return "definitions";
    if (a.emitterParams.size() != b.emitterParams.size()) return "emitter parameters";
    for (auto i = a.emitterParams.begin(), j = b.emitterParams.begin(); i != a.emitterParams.end(); ++i, ++j) {
        if (i->first != j->first || i->second.size() != j->second.size()) return "emitter parameters";
        for (size_t k = 0; k < i->second.size(); ++k)
            if (!eqRec(i->second[k], j->second[k])) return "emitter parameters";
    }
    if (a.splinePoints.size() != b.splinePoints.size()) return "spline points";
    for (auto i = a.splinePoints.begin(), j = b.splinePoints.begin(); i != a.splinePoints.end(); ++i, ++j)
        if (i->first != j->first || i->second.size() != j->second.size() || (!i->second.empty() && !bits(i->second.data(), j->second.data(), i->second.size() * 36)))
            return "spline points";
    if (a.pvsRegions.size() != b.pvsRegions.size()) return "pvs";
    for (size_t k = 0; k < a.pvsRegions.size(); ++k)
        if (!eqRec(a.pvsRegions[k], b.pvsRegions[k])) return "pvs";
    if (a.instances.size() != b.instances.size()) return "instances";
    for (size_t k = 0; k < a.instances.size(); ++k) {
        const Instance &x = a.instances[k], &y = b.instances[k];
        if (x.kind != y.kind || x.nameHash != y.nameHash || x.defHash != y.defHash || x.parentHash != y.parentHash || x.flags != y.flags ||
            x.animHash != y.animHash || x.parentPartHash != y.parentPartHash || x.pvsHash != y.pvsHash || x.lightGroup != y.lightGroup ||
            x.sortOffset != y.sortOffset || x.fogGroup != y.fogGroup || x.renderPass != y.renderPass || x.name != y.name || x.chunk != y.chunk ||
            x.parent != y.parent || !bits(&x.local, &y.local, sizeof x.local))
            return "instance " + x.name;
    }
    if (a.instanceByName != b.instanceByName) return "instance names";
    return "";
}

}  // namespace hp
