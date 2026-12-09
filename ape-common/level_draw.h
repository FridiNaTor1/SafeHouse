#pragma once

#include "mesh_geometry.h"
#include "scene.h"

namespace hp {

// ---------------------------------------------------------------- the level, ready to draw
// Shared by Agl, the glTF export and the software preview: decoded meshes per geometry definition (LOD 0), materials,
// textures, and the drawable instances with their world transforms.
struct LevelDraw {
    struct Prim {
        MeshGeometry geo;
        const Material* material = nullptr;
        bool shadow = false;  // shadow-volume geometry (SlyShadowMap family, or position-only Edge segments)
    };
    struct Model {
        std::vector<Prim> prims;
        const GeomDef* def = nullptr;
    };
    Level level;
    std::map<uint32_t, Model> models;  // by GeomDef name hash
    struct Item {
        int instance;
        Transform world;
        uint32_t geom;
    };
    std::vector<Item> items;
    size_t decodeFailures = 0;
    // one GeomDef's LOD 0 sub-meshes, decoded (decode false: none; the caller reads them: agl, from the install)
    static Model buildModel(const Cooked& c, const Level& L, const GeomDef& g, size_t& decodeFailures, bool decode = true) {
        Model m;
        m.def = &g;
        if (decode && !g.lods.empty())
            if (auto mi = L.meshes.find(g.lods[0].first); mi != L.meshes.end())
                if (auto item = MeshItem::parse(c.raw, *mi->second))
                    for (const auto& s : item->subMeshes) {
                        auto geo = decodeRawMesh(c.raw, s);
                        if (!geo) {
                            ++decodeFailures;
                            continue;
                        }
                        Prim p;
                        p.geo = std::move(*geo);
                        if (auto mt = L.materials.find(s.header.materialHash); mt != L.materials.end()) p.material = &mt->second;
                        p.shadow = (p.material && std::string(p.material->familyName()) == "SlyShadowMap") || (s.medg && p.geo.uv[0].empty() && p.geo.nrm.empty());
                        m.prims.push_back(std::move(p));
                    }
        return m;
    }
    // the models the level's mesh particle emitters emit (EMPH emitObjType 1: emitObjHash = a GeomDef's LOD 0 mesh),
    // which no instance places
    void addEmittedModels(const Cooked& c, bool decode = true) {
        for (const auto& [h, recs] : level.emitterParams)
            for (const Record& r : recs)
                if (r.tag == "EMPH" && r.u("emitObjType") == 1)
                    for (const auto& [gh, g] : level.geoms)
                        if (!g.lods.empty() && g.lods[0].first == r.u("emitObjHash") && !models.count(gh)) models[gh] = buildModel(c, level, g, decodeFailures, decode);
    }
    // includeEntityOwned: also the instances entities own (prefabs, menus); onlyGeom: just this geometry definition
    // (by name), once, at the origin
    // decode false: the models and items only (prims empty; the caller reads the meshes itself: agl, from the install)
    static LevelDraw build(const Cooked& c, bool includeEntityOwned, const std::string& onlyGeom = {}, bool decode = true) {
        LevelDraw D;
        D.level = c.sceneTable.empty() ? Level::load(c) : Level::fromTable(c, c.sceneTable);
        const Level& L = D.level;
        Instance single;
        if (!onlyGeom.empty()) {
            single.kind = "GINS", single.defHash = xmbHash(onlyGeom), single.name = onlyGeom;
            if (!L.geoms.count(single.defHash)) throw std::runtime_error("no geometry definition " + onlyGeom);
            D.level.instances.push_back(single);
        }
        for (int i = 0; i < int(L.instances.size()); ++i) {
            const Instance& in = L.instances[size_t(i)];
            if (!onlyGeom.empty() && i + 1 != int(L.instances.size())) continue;
            if (in.kind != "GINS" || !L.geoms.count(in.defHash)) continue;
            if (!includeEntityOwned && Level::entityOwned(in)) continue;
            bool ownedAncestor = false;
            for (int p = in.parent; p >= 0; p = L.instances[size_t(p)].parent)
                if (!includeEntityOwned && Level::entityOwned(L.instances[size_t(p)])) ownedAncestor = true;
            if (ownedAncestor) continue;
            if (!D.models.count(in.defHash)) D.models[in.defHash] = buildModel(c, L, L.geoms.at(in.defHash), D.decodeFailures, decode);
            D.items.push_back({i, L.world(in), in.defHash});
        }
        return D;
    }
};

}  // namespace hp
