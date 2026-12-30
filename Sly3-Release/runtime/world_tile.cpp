#include "world_tile.h"
#include "port_geometry.h"
#include "port_channel.h"
#include "port_design.h"
#include "scene_api_box.h"

#include "../activate.h"
#include "../actor.h"
#include "../brx.h"
#include "../disc.h"
#include "../game/sly3.h"
#include "../jump.h"
#include "../render.h"
#include "../scenesw.h"
#include "../so.h"
#include "../sw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

void InvalidateSceneLookups();

namespace slyforge::commands::atlasApi {
namespace {

// PloNew transfers ownership to SW. Reuse its detached objects even across
// guest reloads. A different world can occupy the same address after unload.
struct Body {
    SW* world{};
    uint32_t serial{};
    ALO* alo{};
    bool busy{};
};
std::array<Body, 3> bodies; // two resident coasts plus the temporary gangway

// RemoveLo unregisters contacts and recorded safe floors. The active
// return jump and ledge grab hold their own pointers outside those lists.
void detachJumps(SW& world, const ALO& body) {
    const auto owns = [&](const SOE* p) {
        return p && std::any_of(body.asoe.begin(), body.asoe.end(),
                                [p](const SOE& entry) { return p == &entry; });
    };
    for (size_t i = 0, count = world.aploAll.size(); i < count; ++i) {
        auto* actor = dynamic_cast<ACTOR*>(PstepFromLo(world.aploAll[i].get()));
        if (!actor) continue;
        if (owns(actor->entryJump.psoe)) {
            // Tile colliders have no XF. The stored position is already
            // in world space, just as for a return jump without a floor.
            actor->entryJump.psoe = nullptr;
            actor->entryJump.ploOwner = nullptr;
        }
        auto& jump = actor->jump;
        if (!owns(jump.psoeEdge)) continue;
        if (jump.state == 17 && jump.pactor == actor) SetJumpAnimState(&jump, 4, nullptr);
        jump.psoeEdge = nullptr;
        jump.pvEdge = nullptr;
    }
}

Body* acquireBody(SW* world) {
    for (auto& b : bodies) {
        if (b.world != world || b.serial != world->serial) b = {};
        if (b.busy) continue;
        if (!b.alo) {
            OID oid = 0x7ffc0000;
            while (!AploOfOid(world, oid).empty()) {
                if (oid == 0x7ffcffff) return nullptr;
                ++oid;
            }
            auto* alo = static_cast<ALO*>(PloNew(sly3::CID_ALO, world, nullptr, oid, -1));
            if (!alo) return nullptr;
            InitAloPhys(alo);
            RemoveLo(world, alo);
            b = {world, world->serial, alo, false};
        }
        b.busy = true;
        return &b;
    }
    return nullptr;
}

// Each placement borrows shaders from one source, but owns its geometry,
// lighting and renderer records. No placement survives its tile.
std::shared_ptr<GLOBSET> placement(const GLOBSET& mesh, const glm::mat4& transform) {
    auto result = std::make_shared<GLOBSET>(mesh);
    for (auto& g : result->aglob) {
        g.pgl = nullptr;
        g.pvtxLitKey = nullptr;
        for (auto& sub : g.asubglob) sub.pgpu = nullptr;
    }
    // The volume tree is already in world space. RenderScene tests its
    // branches before looking at any group matrix. Source visibility
    // channels are local to the other world's camera.
    for (auto& set : result->asphereset)
        for (auto& sphere : set) {
            sphere.pos = glm::vec3(transform * glm::vec4(sphere.pos,1.f));
            if (sphere.mask) sphere.mask = 0xff;
        }
    return result;
}

struct Bounds {
    glm::vec3 low{std::numeric_limits<float>::max()};
    glm::vec3 high{-std::numeric_limits<float>::max()};
    bool add(glm::vec3 p) {
        if (!glm::all(glm::lessThanEqual(glm::abs(p), glm::vec3(1e6f)))) return false;
        low = glm::min(low, p);
        high = glm::max(high, p);
        return true;
    }
};

// Same naming convention as MarkLevelGroups. The loader keeps the actual
// channel in ichannel even for shared groups whose igrp is always -1.
bool belongsTo(const WE& group, std::string_view code) {
    if (!group.x5C) return false;
    const auto full = group.StrName();
    std::string_view name(full);
    if (name.starts_with("FK$X")) name.remove_prefix(4);
    return name.starts_with(code) && (name.size() == code.size() || name[code.size()] == '_');
}

bool fixedPart(const ALO& a) {
    if (a.paloParent || a.iclone || a.ploCloneOf || a.fSpareNs || a.fRemoved || a.fInWorld) return false;
    if (a.Cid() == S3CID(0x31)) return true; // WORLDGEOM
    // Unscripted scenery only. A fixed constraint alone also describes
    // sleeping actors, vehicles and props waiting for a trigger.
    return !a.pframe && a.alink.empty() && a.achain.empty() && a.apair.empty() &&
        std::none_of(a.axf.begin(), a.axf.end(), [](const auto& xf) {
            return xf->mode || xf->pctrlFirst;
        });
}

// Compare the local shader numbers, not draw indices. US mesa and PAL
// ridge share an ID, so accepting both tables at once misclassifies rock.
struct OutbackMaterials {
    unsigned rock, cap, bank, ridgeA, ridgeB, mesa, slope;
};
constexpr OutbackMaterials palCliffs{135897,135902,135904,135919,135920,135925,135929};
constexpr OutbackMaterials usaCliffs{135891,135896,135898,135913,135914,135919,135923};
const OutbackMaterials& outbackMaterials() {
    return g_disc.Region() == DISCREGION::Usa ? usaCliffs : palCliffs;
}

// The Outback was originally viewed from the mine, so its outer rock
// strips face inland. Work on the streamed copy only, before GPU upload.
// Keep the original triangles: the ship sweep also reads their positions.
void finishOutbackCliffs(SCENEGLOBSET& draw) {
    const auto& ids = outbackMaterials();
    // The eastern ridges are instances of a hidden template. Set the
    // cull mode on the geometry itself, including hidden templates.
    for (auto& g : draw.pglobset->aglob) {
        if (g.meshk != MESHK_Strips || g.iglobTemplate >= 0 || !g.abone.empty()) continue;
        const SUBGLOB* rock = nullptr;
        bool ridge = false, bank = false, cap = false;
        for (const auto& sub : g.asubglob) {
            if (!sub.pshd || sub.psaa || sub.pshd->psaa || sub.pshd->shdk != SHDK2_Lit) continue;
            const auto id = sub.pshd->id;
            if (id == ids.ridgeA || id == ids.ridgeB) ridge = true;
            if (id == ids.bank) bank = true;
            if (id == ids.cap) cap = true;
            if (id == ids.rock && sub.cvtx && sub.ivtxFirst < g.avtx.size()) rock = &sub;
        }
        // The small mine props also use the rock material. Only the
        // coastal walls have all three materials in the same mesh.
        if (!ridge && !(bank && cap && rock)) continue;
        g.grfMesh |= 0x10;
        g.grfMesh3 |= 0x80;
        if (!rock || !cap) continue;
        // Flat violet end panels were hidden behind the inland cliffs.
        // Match the adjacent rock's material and bake. Project a continuous
        // UV along the wall at its original ~12 m x 32 m repeat scale.
        const auto bake = g.avtx[rock->ivtxFirst];
        for (auto& sub : g.asubglob) {
            if (!sub.pshd || sub.pshd->id != ids.cap || sub.psaa || sub.pshd->psaa ||
                size_t(sub.ivtxFirst) + sub.cvtx > g.avtx.size()) continue;
            sub.pshd = rock->pshd;
            sub.ishdFile = rock->ishdFile;
            for (size_t j = sub.ivtxFirst; j < size_t(sub.ivtxFirst) + sub.cvtx; ++j) {
                auto& v = g.avtx[j];
                v.uv = {v.pos.x / 1200.f, -v.pos.z / 3200.f};
                v.rgbaA = bake.rgbaA;
                v.rgbaB = bake.rgbaB;
                v.rgbaSrc = bake.rgbaSrc;
            }
        }
    }
}

// The low plateau and the ridge behind it are both open terrain sheets.
// Only close edges shared by no other face. The original plateau remains
// the obstruction for the hull, so put the facing in the existing
// draw-only set with the landing mark, outside the navigation sweep.
void faceOutbackRim(const SCENE& source, SCENEGLOBSET& details) {
    const auto& ids = outbackMaterials();
    using V = glm::vec3;
    std::vector<std::pair<const GLOB*,glm::mat4>> sheets;
    SHD* rock = nullptr;
    VTXGLOB tone{};
    for (const auto& draw : source.aglobset) {
        if (draw.oid != 1 || !draw.pglobset) continue;
        const auto& groups = draw.pglobset->aglob;
        for (size_t j = 0; j < groups.size(); ++j) {
            if (!draw.afVisible[j]) continue;
            // The high ridge is a transformed instance. Its hidden source
            // sits elsewhere, so use the instance transform for every edge.
            const auto ref=groups[j].iglobTemplate;
            const size_t index=ref<0 ? j : size_t(ref);
            if (index>=groups.size()) continue;
            const auto& g = groups[index];
            if (g.meshk != MESHK_Strips || !g.abone.empty()) continue;
            bool mesa = false, slope = false, ridge = false;
            for (const auto& sub : g.asubglob) {
                if (!sub.pshd || sub.psaa || sub.pshd->psaa || sub.pshd->shdk != SHDK2_Lit) continue;
                if (sub.pshd->id == ids.mesa) mesa = true;
                if (sub.pshd->id == ids.slope) slope = true;
                if (sub.pshd->id == ids.ridgeA) ridge = true;
                if (sub.pshd->id == ids.rock && sub.cvtx && sub.ivtxFirst < g.avtx.size()) {
                    rock = sub.pshd;
                    tone = g.avtx[sub.ivtxFirst];
                    // Prefer a sunlit sandstone sample over a deep recess.
                    const size_t end = std::min(g.avtx.size(), size_t(sub.ivtxFirst)+sub.cvtx);
                    for (size_t i = sub.ivtxFirst; i < end; ++i) {
                        const auto& v = g.avtx[i];
                        if ((v.rgbaA & 255) >= 56 && (v.rgbaA & 255) <= 72) { tone = v; break; }
                    }
                }
            }
            if ((mesa && slope) || ridge) {
                if (sheets.size()>=16 || g.aindex.size()>4096) return;
                sheets.emplace_back(&g,draw.amatGlob[j]);
            }
        }
    }
    if (sheets.empty() || !rock) return;
    // UV seams can use different indices at the very same coordinates.
    std::map<std::array<float,6>, int> edges;
    for (const auto& [table,pose] : sheets) for (size_t i = 0; i + 2 < table->aindex.size(); i += 3) {
        std::array<float,3> p[3];
        for (int k = 0; k < 3; ++k) {
            auto idx = table->aindex[i+k];
            if (idx >= table->avtx.size()) return;
            const auto v = pose * glm::vec4(table->avtx[idx].pos, 1.f);
            p[k] = {v.x, v.y, v.z};
        }
        for (int k = 0; k < 3; ++k) {
            const auto [a, b] = std::minmax(p[k], p[(k+1)%3]);
            // Winding gives the outward normal. Shared edges cancel.
            edges[{a[0], a[1], a[2], b[0], b[1], b[2]}] += (p[k] == a ? 1 : -1);
        }
    }
    GLOB rim{};
    rim.rp3 = 2; rim.rp = Rp2FromRp3(rim.rp3); rim.rtck = -1;
    rim.uFog = 1.f; rim.sMRD = 1e10f; rim.fDraw = true;
    rim.grfMesh = 0x10; rim.grfMesh3 = 0x80;
    const V origin = details.posBounds;
    Bounds bounds;
    for (const auto& [e, count] : edges) {
        if (std::abs(count) != 1 || std::max(e[2], e[5]) <= 0.f) continue;
        const V a(e[0], e[1], e[2]), b(e[3], e[4], e[5]);
        const float span = glm::length(glm::vec2(b-a));
        if (span < 1.f || span > 24000.f) continue;
        const auto normal = V(b.y-a.y, a.x-b.x, 0.f) * (float(count) / span);
        const float repeat = std::max(1.f, std::round(span / 1820.f));
        const int steps = int(std::ceil(span / 590.f));
        if (rim.avtx.size() + (steps+1)*4 > 10000) return;
        for (int k = 0; k <= steps; ++k) {
            const float f = float(k) / steps;
            const V top = glm::mix(a, b, f);
            V foot = top;
            foot.z = std::min(top.z, -180.f);
            // The crest and toe agree at both ends of each run, even
            // when the next edge has opposite winding. Keep the rock
            // inside the surveyed footprint, away from passing hulls.
            const float t = std::sin(top.x*.013f + top.y*.019f);
            const float ridge = .5f*std::cos(top.x*.0012f - top.y*.0011f)
                              + .3f*std::sin(top.x*.0021f + top.y*.0033f) + .2f*t;
            const float height = glm::smoothstep(0.f, 900.f, top.z);
            V cap = top;
            V crest = top + V(0,0,(740.f+670.f*ridge)*height);
            V mid = glm::mix(foot, crest, .49f + .13f*t);
            if (k && k < steps) {
                cap -= normal * 730.f * height;
                crest -= normal * (210.f + 155.f*ridge) * height;
                mid -= normal * (180.f + 150.f*t) * height;
            }
            const auto base = uint32_t(rim.avtx.size());
            for (const V& q : {cap, crest, mid, foot}) {
                auto& v = rim.avtx.emplace_back();
                v.pos = q-origin; v.normal = normal;
                v.uv = {f*repeat + .08f*t, -.17f + .08f*ridge - q.z / 3560.f};
                v.rgbaA = tone.rgbaA; v.rgbaB = tone.rgbaB; v.rgbaSrc = tone.rgbaSrc;
                if (!bounds.add(v.pos)) return;
            }
            if (k) for (uint32_t j = base; j < base+3; ++j)
                rim.aindex.insert(rim.aindex.end(), {j-4,j,j+1,j-4,j+1,j-3});
        }
    }
    if (rim.aindex.empty()) return;
    auto& sub = rim.asubglob.emplace_back();
    sub.pshd = rock;
    sub.cvtx = uint32_t(rim.avtx.size()); sub.indexCount = uint32_t(rim.aindex.size());
    rim.posCenter = (bounds.low+bounds.high)*.5f;
    rim.sRadius = glm::length(bounds.high-rim.posCenter);
    details.sBoundsRadius = details.pglobset->sRadius = glm::length(rim.posCenter)+rim.sRadius;
    details.pglobset->aglob.push_back(std::move(rim));
    details.amatGlob.push_back(details.amatGlob.front());
    details.afVisible.push_back(1);
    details.apglInst.push_back(nullptr);
}

struct Parts {
    SCENE scene;
    std::vector<SOE> physics;
    Bounds visual, solid;
    size_t groups{}, vertices{}, points{}, nodes{};
    unsigned meshes{};

    bool addMesh(ALO& alo, const glm::mat4& transform) {
        if (!alo.pglobset || alo.pglobset->aglob.empty()) return true;
        const auto& original = *alo.pglobset;
        const size_t count = original.aglob.size();
        if ((groups += count) > 16384) return false;
        for (const auto& g : original.aglob)
            if (g.iglobTemplate >= int(count)) return false;

        SCENEGLOBSET draw;
        draw.pglobset = placement(original, transform);
        PlaceSceneEntry(&alo, draw);
        draw.posBounds = glm::vec3(transform * glm::vec4(draw.posBounds,1.f));
        if (draw.fPosLight) draw.posLight = glm::vec3(transform * glm::vec4(draw.posLight,1.f));
        unsigned visible = 0;
        for (size_t i = 0; i < count; ++i) {
            draw.amatGlob[i] = transform * draw.amatGlob[i];
            const auto& g = original.aglob[i];
            const auto& geo = g.iglobTemplate < 0 ? g : original.aglob[size_t(g.iglobTemplate)];
            if (!geo.abone.empty() || !g.abone.empty() || geo.pwrbg || geo.fHistoryWorld ||
                geo.meshk == MESHK_Effect) draw.afVisible[i] = 0;
            if (!draw.afVisible[i] || geo.meshk != MESHK_Strips || geo.avtx.empty() || geo.aindex.empty()) continue;
            if ((vertices += geo.avtx.size()) > 1000000) return false;
            // A level also contains a distant skyline, false coastlines and
            // islands without contact surfaces. They hide the ship when
            // viewed from the open sea. Keep the structures on the island
            // and allow a fringe for piers, roofs and shoreline decoration.
            constexpr float fringe = 2000.f; // centimetres
            Bounds bounds;
            for (const auto& vertex : geo.avtx)
                if (!bounds.add(glm::vec3(draw.amatGlob[i] * glm::vec4(vertex.pos, 1.f)))) return false;
            if (bounds.low.x > solid.high.x + fringe || bounds.high.x < solid.low.x - fringe ||
                bounds.low.y > solid.high.y + fringe || bounds.high.y < solid.low.y - fringe) {
                draw.afVisible[i] = 0;
                continue;
            }
            visual.add(bounds.low);
            visual.add(bounds.high);
            ++visible;
        }
        if (!visible) return true;
        meshes += visible;
        draw.aamatBone.clear();
        draw.apxfOwner.clear();
        draw.apglInst.resize(count);
        scene.aglobset.push_back(std::move(draw));
        return true;
    }

    bool addSolid(const SOE& entry, glm::mat4 pose) {
        // Disabled volumes, sensors, spheres and deformable collision are
        // not part of the static BSP. Never take a kept world's live SOE.
        const auto& local = entry.geomLocal;
        if (entry.f48 || entry.f49 || entry.f50 || entry.pmesh || entry.bsp.abspn.empty() ||
            local.apos.empty() || local.asurf.empty()) return true;
        if (physics.size() >= 512 || (points += local.apos.size()) > 300000 ||
            (nodes += entry.bsp.abspn.size()) > 1000000) return false;
        auto& dst = physics.emplace_back();
        dst.tag = entry.tag;
        dst.id = entry.id;
        dst.state = entry.state;
        dst.fBit18 = entry.fBit18;
        dst.fBit21 = entry.fBit21;
        dst.pinned = entry.pinned;
        dst.bsp = entry.bsp;
        dst.geomLocal = local;
        // A null XF is the identity. Bake the transform exactly once,
        // including each plane's distance used by BSP collision queries.
        if (entry.pxf) pose = pose * entry.pxf->matWorld;
        TransformGeom(pose, local, &dst.geomLocal);
        float radius2 = 0;
        for (const auto& p : dst.geomLocal.apos) {
            if (!solid.add(p)) return false;
            radius2 = std::max(radius2, glm::dot(p, p));
        }
        dst.sRadius = std::sqrt(radius2);
        dst.geomWorld = dst.geomLocal;
        return true;
    }

    harbour::Site coast;
    harbour::Walkway route{};
    glm::vec3 apron{};
    bool addDock(const char* code, const DockPlacement& dock, SW* active) {
        coast = harbour::landing(dock, scene, physics);
        const auto shore = coast.point * .01f;
        std::printf("atlas: dock %s berth=(%.1f,%.1f) shore=(%.2f,%.2f,%.2f) grounded=%d normal=%.3f meshGapCm=%.1f\n",
                    code, dock.x, dock.y, shore.x, shore.y, shore.z, int(coast.valid), coast.normal.z, coast.gap);
        if (!coast.valid) return true; // Still stream the island; never create a replacement floor.
        // The last draw is only submitted once the ship is alongside.
        // This is the same walk from the quarterdeck to the stone quay
        // that is made solid in the destination world.
        const glm::vec2 outward(dock.outX,dock.outY), axis(-dock.outY,dock.outX);
        const harbour::Channel channel({100.f*dock.x,100.f*dock.y,0.f},outward,coast.point,dock.design);
        unsigned changed=0;
        for (auto& draw:scene.aglobset) {
            if (draw.oid!=1) continue;
            changed+=channel.cut(draw);
            if (std::string_view(code) == "o_ext") finishOutbackCliffs(draw);
        }
        std::printf("atlas: fairway %s reshaped %u scenery groups\n",code,changed);
        const glm::vec3 end(glm::vec2(dock.x,dock.y)*100.f-axis*1319.6f-outward*505.f,1012.3f);
        const auto delta=glm::vec2(end-coast.point);
        const float run=glm::dot(delta,outward);
        if (!(run>std::abs(end.z-coast.point.z) && glm::length(delta)<6000.f)) {
            coast.valid=false;
            return true;
        }
        const glm::vec3 right(-axis*(120.f*glm::length(delta)/run),0.f);
        route=harbour::route(coast.point,end,right);
        apron=coast.point;
        // Walk off the ramp onto connected stone or timber, never into
        // empty space beyond a narrow pier or through a tall step.
        for (int step=0;step<3;++step) {
            harbour::Site next;
            if (!harbour::groundAt(physics,apron-glm::vec3(outward*55.f,0.f),next) ||
                std::abs(next.point.z-apron.z)>25.f) break;
            apron=next.point;
        }
        SCENE borrowed;
        for (auto* object:AploOfOid(active,26725)) {
            auto* hull=dynamic_cast<ALO*>(object);
            if (hull && hull->pglobset && hull->fInWorld)
                borrowed.aglobset.emplace_back().pglobset=hull->pglobset;
        }
        auto* wood=harbour::deckMaterial(borrowed);
        auto ramp=harbour::gangway(coast.point,end,right,wood,dock.art);
        if (dock.design && dock.design->count) {
            std::shared_ptr<GLOBSET> source;
            for (const auto& draw:scene.aglobset)
                if (draw.oid==1 && (!source || draw.pglobset->aglob.size()>source->aglob.size())) source=draw.pglobset;
            if (source) {
                harbour::Waterfront port({dock.x*100.f,dock.y*100.f,0.f},outward,*source,wood,dock.art);
                auto pieces=port.build(*dock.design);
                for (const auto& piece:pieces.pglobset->aglob) vertices+=piece.avtx.size();
                groups+=dock.design->count;
                meshes+=dock.design->count;
                scene.aglobset.push_back(std::move(pieces));
            }
        }
        groups+=2;
        vertices+=8+ramp.pglobset->aglob.front().avtx.size();
        if (groups>16384 || vertices>1000000) return false;
        auto details = harbour::mark(coast,dock);
        if (std::string_view(code) == "o_ext") {
            faceOutbackRim(scene, details);
            if (details.pglobset->aglob.size() > 1) {
                ++groups; ++meshes;
                vertices += details.pglobset->aglob.back().avtx.size();
                if (groups > 16384 || vertices > 1000000) return false;
            }
        }
        scene.aglobset.push_back(std::move(details));
        scene.aglobset.push_back(std::move(ramp));
        meshes+=2;
        return true;
    }
};

} // namespace

struct WorldTile::State {
    HarbourArt art;
    SW* world{};
    uint32_t serial{};
    Body* body{};
    SCENE draws;
    size_t railIndex=~size_t(0);
    std::vector<uint8_t> shoreOverride;
    harbour::Walkway route{};
    glm::vec3 apron{};
    std::string code;
    unsigned meshes{};
    harbour::Site coast;
    bool uploaded{};
    struct {
        glm::vec2 along{}, out{}, centre{}, lo{}, hi{};
        bool contains(glm::vec3 p) const {
            if(hi.y<=lo.y || p.z>275.f) return false;
            const auto v=glm::vec2(p)-centre;
            const glm::vec2 xy{glm::dot(v,along),glm::dot(v,out)};
            return glm::all(glm::greaterThanEqual(xy,lo)) && glm::all(glm::lessThanEqual(xy,hi));
        }
    } aperture;

    bool live() const { return world && world == g_psw && g_psw->serial == serial; }
    ~State() {
        // The render resources are independent of the host SW. A transition
        // may already have destroyed that SW when the map owner lets go.
        if (uploaded) {
            InvalidateSceneLookups();
            ReleaseAtlasSceneGpu(draws);
        }
        if (!body || !live()) return;
        detachJumps(*world, *body->alo);
        RemoveLo(world, body->alo);
        std::vector<SOE>().swap(body->alo->asoe);
        body->busy = false;
    }
};

WorldTile::WorldTile() = default;
WorldTile::~WorldTile() = default;

void DockPlacement::orient(const char* code) {
    if (!code) return;
    if(design && design->groundZ && (design->offshoreX || design->offshoreY)) {
        landing=std::hypot(float(design->offshoreX),float(design->offshoreY))*.01f;
        outX=design->offshoreX*.01f/landing;
        outY=design->offshoreY*.01f/landing;
        height=design->groundZ*.01f;
    } else for (const auto& a : harbour::approaches) {
        if (a.code != code) continue;
        landing = std::hypot(a.dx,a.dy);
        outX = a.dx / landing;
        outY = a.dy / landing;
        height = a.height;
        break;
    }
    const auto normal = islandBasis(design)*glm::vec3(outX,outY,0.f);
    outX=normal.x; outY=normal.y;
}

bool WorldTile::shore(glm::vec3& worldCm) const {
    if (!state || !state->live() || !state->coast.valid) return false;
    worldCm = state->coast.point;
    return true;
}
bool WorldTile::walkRoute(glm::vec3& deck,glm::vec3& crown,glm::vec3& apron) const {
    if (!state || !state->live() || (!state->coast.valid && state->code!="berth")) return false;
    deck=state->route.deck; crown=state->route.crown; apron=state->apron;
    return true;
}

bool WorldTile::attach(SW* active, SW* source, const char* code, float dx, float dy, float dz,
                       const DockPlacement* dock) {
    const glm::vec3 delta(dx, dy, dz);
    if (!active || active != g_psw || !source || source == active || !code || !*code ||
        !glm::all(glm::lessThanEqual(glm::abs(delta), glm::vec3(1e6f))) || (state && state->live())) return false;
    if (std::all_of(bodies.begin(), bodies.end(), [active](const Body& b) {
            return b.busy && b.world == active && b.serial == active->serial;
        })) return false;
    std::vector<bool> eligible;
    for (const auto& we : source->awe) eligible.push_back(belongsTo(we, code));
    Parts parts;
    glm::mat4 translation(islandBasis(dock ? dock->design : nullptr));
    translation[3] = glm::vec4(delta, 1.f);
    std::vector<ALO*> drawable;
    for (const auto& object : source->aploAll) {
        const int cid = object->Cid();
        if (cid != S3CID(0x31) && cid != sly3::CID_ALO && cid != sly3::CID_SO) continue;
        if (object->ichannel < 0 || size_t(object->ichannel) >= eligible.size() || !eligible[object->ichannel]) continue;
        auto* alo = static_cast<ALO*>(object.get());
        if (!fixedPart(*alo) || !FAloStill(alo)) continue;
        if (alo->pglobset) drawable.push_back(alo);
        for (const auto& entry : alo->asoe)
            if (!parts.addSolid(entry, translation)) return false;
    }
    // Collect the entire collision footprint before testing scenery. The
    // object's position in the source file must not affect what we show.
    if (!parts.physics.empty())
        for (auto* alo : drawable)
            if (!parts.addMesh(*alo, translation)) return false;
    if (!parts.meshes || parts.physics.empty()) {
        std::fprintf(stderr, "sly-runtime: atlas %s incomplete meshes=%u colliders=%zu\n",
                     code, parts.meshes, parts.physics.size());
        return false;
    }

    // Only the native island contributes to the collision footprint.
    if (dock) {
        harbour::survey(code, delta, parts.physics);
        if (!parts.addDock(code, *dock,active)) return false;
    }

    // Stage both halves first. From this point State also owns rollback
    // if activation cannot put every entry on the live sweep list.
    auto next = std::make_unique<State>();
    if (dock) next->art=dock->art;
    next->world = active;
    next->serial = active->serial;
    next->code = code;
    next->meshes = parts.meshes;
    next->coast = parts.coast;
    if(dock && dock->design && dock->design->proxyMaxY && parts.coast.valid) {
        const auto& d=*dock->design;
        next->aperture={{-dock->outY,dock->outX},{dock->outX,dock->outY},
            {100.f*dock->x,100.f*dock->y},{float(d.proxyMinX),float(d.proxyMinY)},
            {float(d.proxyMaxX),float(d.proxyMaxY)}};
    }
    next->route = parts.route; next->apron=parts.apron;
    next->draws = std::move(parts.scene);
    next->body = acquireBody(active);
    if (!next->body) return false;
    auto* body = next->body->alo;
    for (auto& draw : next->draws.aglobset) draw.oid = body->oid;
    body->asoe.swap(parts.physics);
    for (auto& entry : body->asoe) entry.palo = body;
    SetLoSt(active, body, 1);
    AddLo(active, body);
    CheckLoRootNow(active, body);
    if (!FLoActive(body) || !Poxa(body) || !std::all_of(body->asoe.begin(), body->asoe.end(),
        [](const SOE& e) { return e.fInOxa; })) return false;
    state = std::move(next);

    const auto& v = parts.visual;
    const auto& p = parts.solid;
    std::printf("sly-runtime: atlas %s oid=%d meshes=%u vertices=%zu colliders=%u points=%zu nodes=%zu "
                "visual=(%.1f,%.1f,%.1f)..(%.1f,%.1f,%.1f) solid=(%.1f,%.1f,%.1f)..(%.1f,%.1f,%.1f)\n",
                code, body->oid, meshes(), parts.vertices, colliders(), parts.points, parts.nodes,
                v.low.x, v.low.y, v.low.z, v.high.x, v.high.y, v.high.z,
                p.low.x, p.low.y, p.low.z, p.high.x, p.high.y, p.high.z);
    return true;
}

void WorldTile::append(SCENE& scene, bool boarding) const {
    if (!state || !state->live()) return;
    auto& batch = state->draws;
    if (!state->uploaded) {
        ApplyLighting(batch, WorldLights());
        BuildAtlasSceneGpu(batch);
        unsigned ready = 0;
        for (const auto& draw : batch.aglobset) {
            const auto& groups = draw.pglobset->aglob;
            for (size_t i = 0; i < groups.size(); ++i) {
                const auto& g = groups[i];
                if (draw.afVisible[i] && g.meshk == MESHK_Strips &&
                    (g.pgl || (g.iglobTemplate >= 0 && groups[size_t(g.iglobTemplate)].pgl))) ++ready;
            }
        }
        std::printf("sly-runtime: atlas %s submitted meshes=%u sets=%zu\n",
                    state->code.c_str(), ready, batch.aglobset.size());
        state->uploaded = true;
    }
    // The main draw scope discards its temporary entries each frame. Keep
    // the renderer's per-group lighting keys in our persistent entries, so
    // a stationary island doesn't rebake all vertices on every frame.
    if (batch.aglobset.front().versionLit != WorldLightsVersion() ||
        batch.aglobset.front().amatLit.empty())
        RelightForward(batch, WorldLights(), true);
    if (scene.aglobset.size() + batch.aglobset.size() > scene.aglobset.capacity()) InvalidateSceneLookups();
    const auto end=batch.aglobset.end()-(state->coast.valid && !boarding ? 1 : 0);
    const auto offset=scene.aglobset.size();
    scene.aglobset.insert(scene.aglobset.end(), batch.aglobset.begin(), end);
    if (boarding && state->railIndex<batch.aglobset.size()) {
        auto& visible=scene.aglobset[offset+state->railIndex].afVisible;
        if (visible.size()>26) visible[26]=0;
    }
}

void WorldTile::clear() { state.reset(); }
void WorldTile::filterShore(SCENE& scene) const {
    if (!state || !state->live() || state->shoreOverride.empty()) return;
    for (auto& draw:scene.aglobset) {
        if (draw.oid!=1 || draw.afVisible.size()!=state->shoreOverride.size()) continue;
        for (size_t j=0;j<draw.afVisible.size();++j)
            if (state->shoreOverride[j]) draw.afVisible[j]=0;
    }
}
unsigned WorldTile::meshes() const { return state && state->live() ? state->meshes : 0; }
unsigned WorldTile::colliders() const {
    return state && state->live() ? unsigned(state->body->alo->asoe.size()) : 0;
}

void WorldTile::visitFaces(void (*visit)(void*, glm::vec3, glm::vec3, glm::vec3), void* user) const {
    if (!visit || !state || !state->live()) return;
    // Many facades, quay walls and distant hills are only scenery. Their
    // collision ends at the original playable boundary, before open water.
    // Include visible static faces in the vessel sweep, never the temporary
    // landing marker, the gangway or the ship itself.
    size_t count=state->draws.aglobset.size();
    if (state->coast.valid && count>=2) count-=2;
    for (size_t d=0;d<count;++d) {
        const auto& draw=state->draws.aglobset[d];
        const auto& groups=draw.pglobset->aglob;
        for (size_t i=0;i<groups.size();++i) {
            if (!draw.afVisible[i]) continue;
            const auto& g=groups[i].iglobTemplate<0 ? groups[i] : groups[size_t(groups[i].iglobTemplate)];
            if (g.meshk!=MESHK_Strips) continue;
            const auto& mat=draw.amatGlob[i];
            for (size_t j=0;j+2<g.aindex.size();j+=3) {
                const auto ia=g.aindex[j],ib=g.aindex[j+1],ic=g.aindex[j+2];
                if (std::max({ia,ib,ic})>=g.avtx.size()) continue;
                const glm::vec3 a(mat*glm::vec4(g.avtx[ia].pos,1.f));
                const glm::vec3 b(mat*glm::vec4(g.avtx[ib].pos,1.f));
                const glm::vec3 c(mat*glm::vec4(g.avtx[ic].pos,1.f));
                const auto lo=glm::min(a,glm::min(b,c)),hi=glm::max(a,glm::max(b,c));
                if (hi.z<80.f || lo.z>2050.f) continue;
                // Flat stone aprons also stop a bow. Only take solid terrain
                // for this extra pass, never the translucent water sheets.
                if (hi.z-lo.z<12.f && groups[i].rp!=3) continue;
                if (hi.x-lo.x>26000.f || hi.y-lo.y>26000.f) continue;
                visit(user,a,b,c);
            }
        }
    }
    for (const auto& entry : state->body->alo->asoe) {
        const auto& g = entry.geomWorld;
        // The disc stores a shared edge on either adjacent surface. Synthetic
        // boxes have both orientations. Do not rely on ordered boundary loops.
        for (const auto& face : g.asurf) {
            if (size_t(face.ipos0) >= g.apos.size()) continue;
            const auto a = g.apos[face.ipos0];
            for (int side : {0, 1}) {
                for (int i = side ? face.iedgeOfOthers : face.iedgeFirst; size_t(i) < g.aedge.size();
                     i = side ? g.aedge[i].iedgeNextOfOther : g.aedge[i].iedgeNextInSurf) {
                    const auto& edge = g.aedge[i];
                    if (edge.ipos0 == face.ipos0 || edge.ipos1 == face.ipos0 ||
                        edge.ipos0 >= g.apos.size() || edge.ipos1 >= g.apos.size()) continue;
                    if (side) {
                        int j = face.iedgeFirst;
                        while (size_t(j) < g.aedge.size() && !(g.aedge[j].ipos0 == edge.ipos1 &&
                               g.aedge[j].ipos1 == edge.ipos0)) j = g.aedge[j].iedgeNextInSurf;
                        if (size_t(j) < g.aedge.size()) continue;
                    }
                    auto b = g.apos[edge.ipos0], c = g.apos[edge.ipos1];
                    const float area = glm::dot(glm::cross(b - a, c - a), face.normal);
                    if (!(std::abs(area) > 0.001f)) continue;
                    if (area < 0.f) std::swap(b, c);
                    // Only the old low sill fully enclosed by the new opening.
                    // Real walls and the two gate heads still stop the vessel.
                    if (state->aperture.contains(a) && state->aperture.contains(b) &&
                        state->aperture.contains(c)) continue;
                    visit(user, a, b, c);
                }
            }
        }
    }
}

#include "mooring.inc"

} // namespace slyforge::commands::atlasApi
