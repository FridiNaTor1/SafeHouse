// Sly2-Release: Sly 2: Band of Thieves as a native PC port (see PLAN.md).
// Development commands for now; the game loop comes with milestone M2/M3.

#include "speedrun.h"
#include "trophies.h"
#include "../platform/gpu_choice.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_object.h"
#include "level_design.h"
#include "modloader.h"
#include "runtime/env_path.h"
#include "runtime/voyage.h"
#endif
#include "activate.h"
#include "glob.h"
#include "editor.h"
#include "renderer.h"
#include "renderer_choice_test.h"
#include "audio.h"
#include "../platform/audio_devices.h"
#include "rumble.h"
#include "actioninput.h"
#include "bis.h"
#include "display.h"
#include "graphics_quality.h"
#include "brx.h"
#include "cls.h"
#include "disc.h"
#include "convert.h"
#include "langids.h"
#include "langstore.h"
#include "worldparts.h"
#include "texmod.h"
#include "shd.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "../platform/shader_packs.h"
#include "../platform/sly3_material_support.h"
namespace slyforge::packs { void configureMaterials(const std::filesystem::path&); }
#endif
#include "region.h"
#include "readtrace.h"
#include "sw.h"
#include "game.h"
#include "mod_test_world.h"
#include "modcharacter3.h"
#include "gadget_attachment.h"
#include "scene.h"
#include "view.h"
#include "moviegl.h"
#include "fmv.h"
#include "sound.h"
#include "splicecheck.h"
#include "animtest.h"
#include "game/sly3.h"
#include "game/cond3.h"
#include "game/items3.h"
#include "../platform/platform.h"
#ifdef __SWITCH__
#include "../platform/switch/image_storage.h"
#endif
#include <charconv>
#include "../platform/save_profile.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <functional>
#include <memory>
#include <map>
#include <string>

int CrvCheck(const std::string& pathTrace, const std::string& pathRam, const std::string& world);  // cmcheck.cpp
int ActorCheck(const std::string& pathTrace, const std::string& ranges, const std::string& pathRam);  // cmcheck.cpp
int CmCheck(const std::string& pathTrace, const std::string& pathRam, const std::string& ranges, bool fFree, bool fVerbose);  // cmcheck.cpp

namespace
{
// The launcher passes the installation directory. Older installs keep their image under disc.iso.
std::string DiscPath(const std::string& explicitDisc)
{
    const std::filesystem::path dir = explicitDisc.empty() ? cane::dataDirectory() : cane::path(explicitDisc);
#ifdef __SWITCH__
    if (std::filesystem::is_directory(dir)) return cane::utf8(CaneSwitch::ImageStorage::Sly3DataPath(dir));
#else
    if (std::filesystem::is_directory(dir) && !std::filesystem::is_regular_file(dir / "extraction_manifest.json") &&
        std::filesystem::is_regular_file(dir / "disc.iso")) return cane::utf8(dir / "disc.iso");
#endif
    return explicitDisc.empty() ? cane::utf8(dir) : explicitDisc;
}

int ListKeys()
{
    // the worlds (orig3: names 0x2EDE48, episodes 0x2EDF10, keys 0x2EDFD8) and the executable's other keys (movies)
    for (int i = 0; i < sly3::CWORLD; ++i)
    {
        const FK fk = g_disc.FkWorld(i);
        std::printf("world %2d %-16s %-11s sector 0x%06X cb 0x%08X id %u%s\n", i, g_disc.SzWorldElf(i).c_str(),
                    sly3::SzEpisode(g_disc.IepisodeOfWorld(i)), fk.isector, fk.cb, fk.id, fk.cb ? "" : " (no file)");
    }
    for (const auto& [va, fk] : g_disc.ElfKeys())
        if (va >= sly3::VA_MOVIE_KEYS)
            std::printf("movie 0x%06X id %5u sector 0x%06X cb 0x%08X\n", va, fk.id, fk.isector, fk.cb);
    return 0;
}

std::string g_ramPath;

int TestLoad(const std::string& worldPath, const std::string& mapPath, bool fVerbose)
{
    std::ifstream in(cane::path(worldPath), std::ios::binary);
    std::vector<uint8_t> ab((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    SCENE scene;
    std::string error;
    const bool fOk = FLoadSceneFromMap(ab, mapPath, scene, fVerbose, error);
    std::printf("texture blocks %d, bulk blocks %d: CLUTs %d BMPs %d SAAs %d shaders %d (filtered %d, shared %d)\n",
                scene.cblockShd, g_shdstats.cbulk, g_shdstats.cclut, g_shdstats.cbmp, g_shdstats.csaa, g_shdstats.cshd,
                g_shdstats.cfiltered, g_shdstats.cshared);
    std::printf("globsets %d: globs %d (types %d/%d/%d/%d, filtered %d), instances %d, skinned %d, vertices %d, "
                "triangles %d, cel edges %d, effect strips %d, entries without shader %d\n",
                g_globstats.cglobset, g_globstats.cglob, g_globstats.cmeshk[0], g_globstats.cmeshk[1], g_globstats.cmeshk[2],
                g_globstats.cmeshk[3], g_globstats.cfiltered, g_globstats.cinstance, g_globstats.cskinned, g_globstats.cvtx,
                g_globstats.ctri, g_globstats.cedge, g_globstats.cfx, g_globstats.cnoshd);
    {
        int csub = 0, csaa = 0; std::map<int, int> mpcid;
        for (const SCENEGLOBSET& sgs : scene.aglobset) for (const GLOB& g : sgs.pglobset->aglob) for (const SUBGLOB& sub : g.asubglob) { ++csub; if (sub.psaa) { ++csaa; ++mpcid[sub.psaa->cid]; } }
        std::printf("entries %d, animated %d:", csub, csaa);
        for (auto [cid, c] : mpcid) std::printf(" cid %d x%d", cid, c);
        std::printf("\n");
        std::map<int, int> mpall; for (const auto& psaa : g_shds.asaa) ++mpall[psaa->cid];
        std::map<std::string, int> mpk;
        for (const SCENEGLOBSET& sgs : scene.aglobset) for (const GLOB& g : sgs.pglobset->aglob)
        {
            char sz[96];
            if (g.meshk >= 2) for (const SUBFX& fx : g.asubfx) { std::snprintf(sz, sizeof(sz), "meshk %d rp %d shdk %d grfshd 0x%X rgba %08X %08X", g.meshk, g.rp, fx.pshd ? fx.pshd->shdk : -1, fx.pshd ? fx.pshd->grfshd : 0, fx.pshd ? fx.pshd->argba[0] : 0, fx.pshd ? fx.pshd->argba[1] : 0); ++mpk[sz]; }
            else for (const SUBGLOB& sub : g.asubglob) if (sub.pshd && (sub.pshd->shdk == 2 || sub.pshd->shdk == 3 || g.rp == 11 || g.rp == 13 || g.rp == 15 || g.rp == 18 || g.rp == 7 || g.rp == 8)) { std::snprintf(sz, sizeof(sz), "meshk %d rp %d shdk %d grfshd 0x%X rgba %08X %08X %08X tex %zu", g.meshk, g.rp, sub.pshd->shdk, sub.pshd->grfshd, sub.pshd->argba[0], sub.pshd->argba[1], sub.pshd->argba[2], sub.pshd->atex.size()); ++mpk[sz]; }
        }
        for (auto& [k, c] : mpk) std::printf("  %s x%d\n", k.c_str(), c);
        int crp[32] = {};
        for (const SCENEGLOBSET& sgs : scene.aglobset) for (const GLOB& g : sgs.pglobset->aglob) ++crp[g.rp & 31];
        std::printf("rp histogram:"); for (int i = 0; i < 32; ++i) if (crp[i]) std::printf(" %d:%d", i, crp[i]); std::printf("\n");
        std::printf("SAA classes:"); for (auto [cid, c] : mpall) std::printf(" %d x%d", cid, c); std::printf("\n");
    }
    {
        int celem = 0, cext = 0;
        for (const auto& pso : scene.aso) { celem += int(pso->aelem.size()); cext += pso->fExternal; }
        std::printf("screen objects %zu (external %d), elements %d\n", scene.aso.size(), cext, celem);
        int cq = 0, cqShd = 0, cqBmp = 0;
        std::function<void(const std::vector<SELEM>&)> walk = [&](const std::vector<SELEM>& ae) {
            for (const SELEM& e : ae)
            {
                if (e.kind == SELEMK_Image || e.kind == SELEMK_Quad)
                {
                    ++cq;
                    bool fShd = false;
                    for (const auto& pshd : g_shds.ashd) if (pshd->id == e.idTexture) fShd = true;
                    cqShd += fShd;
                    cqBmp += g_shds.mpidbmp.count(e.idTexture) ? 1 : 0;
                    if (cq <= 5) std::printf("  quad kind %u id 0x%X rect %d %d %d %d shd %d\n", e.kind, e.idTexture, e.x0, e.y0, e.x1, e.y1, int(fShd));
                }
                if (e.kind == SELEMK_Set) walk(e.asub);
            }
        };
        for (const auto& pso : scene.aso) walk(pso->aelem);
        std::printf("  quads %d: with a shader of that id %d, a bitmap %d\n", cq, cqShd, cqBmp);
        for (const FONTBRX& f : FindFonts(scene.aso))
        {
            std::printf("  font: object 0x%X element %d, %zu glyphs:", f.pso->oid, f.ifont, f.pset->aul.size());
            if (f.pset->aul.size() < 40) for (uint32_t c : f.pset->aul) std::printf(" %c", char(c));
            std::printf("\n");
            std::map<uint32_t, int> mprgba; std::map<int, int> mpprim;
            for (const SELEM& g : f.pset->asub) for (const SPOLY& p : g.apoly) { ++mprgba[p.rgba]; ++mpprim[p.primitive * 1000 + p.control]; }
            for (auto [k, c] : mprgba) std::printf("    rgba %08X x%d\n", k, c);
            for (auto [k, c] : mpprim) std::printf("    prim %d control %d x%d\n", k / 1000, k % 1000, c);
            const SELEM* pa = f.PglyphFromCh('A');
            if (pa) for (const SPOLY& p : pa->apoly) { std::printf("    A poly prim %d cv %zu:", p.primitive, p.axy.size()); for (auto& v : p.axy) std::printf(" %d,%d", v[0], v[1]); std::printf("\n"); }
            std::printf("    width A %.1f\n", f.DxFromCh('A'));
        }
    }
    std::printf("strips %d (starting at an odd vertex: %d)\n", g_globstats.cstrip, g_globstats.cstripOdd);
    if (!fOk) { std::printf("FAILED: %s\n", error.c_str()); return 1; }
    std::printf("all blocks end where the map says\n");
    if (!g_ramPath.empty())
    {
        const int c = CApplyRamTransforms(scene, g_ramPath);
        std::printf("reference RAM: %d of %zu globsets located\n", c, scene.aglobset.size());
        if (fVerbose)
            for (const SCENEGLOBSET& sgs : scene.aglobset)
                if (sgs.fTransform)
                    std::printf("  glob at %9zu -> 0x%06X pos %.1f %.1f %.1f\n", sgs.ib, sgs.vaGlob, sgs.amatGlob[0][3][0],
                                sgs.amatGlob[0][3][1], sgs.amatGlob[0][3][2]);
    }
    return 0;
}

// --dump-world W|all: the world loader (orig3 0x14F440) in its walk mode (brx.h WALK): every block read as the original
// reads it, the objects' bodies skipped by their sizes; each group must end exactly at the size its record carries.
int DumpWorldOne(int iworld, FILE* pf, bool fObjects, bool fGroups, const std::string& out)
{
    FK fk = g_disc.FkWorld(iworld);
    if (!fk.cb) return 0;
    std::vector<uint8_t> ab = g_disc.ReadWorld(fk);
    if (!out.empty())
        std::ofstream(cane::path(out), std::ios::binary).write(reinterpret_cast<const char*>(ab.data()), std::streamsize(ab.size()));
    const std::size_t cbFile = ab.size();
    auto psw = std::make_unique<SW>();
    psw->filter = iworld;
    g_walk = WALK{};
    g_walk.fOn = true;
    CBinaryInputStream bis;
    bis.OpenBuffer(std::move(ab));
    std::string error;
    try { LoadSwFromBrx(psw.get(), &bis); }
    catch (const std::exception& e) { error = e.what(); }
    g_walk.fOn = false;
    int cskipped = 0;
    for (const WE& we : psw->awe) cskipped += we.cinst == 0;
    int cunnamed = 0;
    for (auto [cid, c] : g_walk.mpcidc) cunnamed += !sly3::SzClassName(cid);
    std::fprintf(pf, "world %2d %-14s %9zu bytes: %s at %zu (%zu after); %zu groups (%d without instances), %zu objects of %zu "
                     "classes (%d unnamed), %d splice modules, %zu texts, option set %d of %zu (condition %d)\n",
                 iworld, g_disc.SzWorldElf(iworld).c_str(), cbFile, error.empty() ? "ok" : "FAILED", bis.m_ib, cbFile - bis.m_ib,
                 psw->awe.size(), cskipped, g_walk.aobj.size(), g_walk.mpcidc.size(), cunnamed, g_walk.cmodule,
                 psw->atext.size(), psw->ioptsetChosen, psw->aidOptset.size(), g_condset3.cond);
    if (!error.empty()) std::fprintf(pf, "  error: %s\n", error.c_str());
    if (fGroups)
        for (std::size_t i = 0; i < psw->awe.size(); ++i)
        {
            const WE& we = psw->awe[i];
            std::fprintf(pf, "  group %3zu %-40s shared %d x60 %d x10 %d x14 %d instances %d cb %u objects %d\n", i,
                         we.StrName().c_str(), we.x5C, we.x60, we.x10, we.x14, we.cinst, we.cb, we.cloLoaded);
        }
    if (fGroups || fObjects)
    {
        std::fprintf(pf, "  classes (top-level objects; Sly 3 cid, count, name):\n");
        for (auto [cid, c] : g_walk.mpcidc)
            std::fprintf(pf, "    0x%02X %5d %s\n", cid, c, g_acls[cid].name);
    }
    if (fObjects)
        for (const WALKOBJ& o : g_walk.aobj)
        {
            std::fprintf(pf, "  obj at %9zu group %3d mode %d %-16s oid %7d module %4d cb %8d", o.ib, o.igrp, o.mode,
                         StrClassName(o.cid).c_str(), int(o.oid), o.n, o.cb);
            if (!o.afilter.empty() || !o.acond.empty())
            {
                std::fprintf(pf, " filters");
                for (int16_t f : o.afilter) std::fprintf(pf, " %d", f);
                std::fprintf(pf, " conditions");
                for (int32_t c : o.acond) std::fprintf(pf, " %d", c);
            }
            std::fprintf(pf, "\n");
        }
    return error.empty() ? 0 : 1;
}

// A read-only texture inventory for a pack author. Keep the shader, frame
// and actual draw pass: an image ID alone cannot distinguish palette layers.
// In particular, guessing three passes can read the next animation frame.
int TextureIndex(const std::string& world)
{
    InitClasses();
    int first = 0, last = sly3::CWORLD;
    std::string error;
    if (world != "all")
    {
        if (!world.empty() && world[0] >= '0' && world[0] <= '9')
        {
            int index = 0;
            const char* end = world.data() + world.size();
            const auto parsed = std::from_chars(world.data(), end, index);
            if (parsed.ec != std::errc{} || parsed.ptr != end || index >= sly3::CWORLD)
            {
                std::fprintf(stderr, "Invalid texture inventory world: %s\n", world.c_str());
                return 2;
            }
        }
        FK fk;
        if (!FResolveWorld(world, fk, first, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
        last = first + 1;
    }
    int loaded = 0;
    for (int i = first; i < last; ++i)
    {
        FK fk = g_disc.FkWorld(i);
        if (!fk.cb) continue;
        auto sw = std::make_unique<SW>();
        sw->filter = i;
        std::size_t read = 0, size = 0;
        if (!FLoadWorldFile(sw.get(), fk, "", &read, &size)) return 1;
        ++loaded;
        std::map<std::pair<const BMP*, const CLUT*>, std::string> names;
        std::size_t records = 0, missing = 0, errors = 0;
        std::vector<uint8_t> pixels;
        for (const auto& sh : g_shds.ashd)
        {
            if (!sh || sh->atex.empty()) continue;
            bool used[3]{};
            for (const auto& pass : sh->apass)
                if (pass.fTextured && pass.itexPass >= 0 && pass.itexPass < 3) used[pass.itexPass] = true;
            for (int frame = 0; frame < int(sh->atex[0].apbmp.size()); ++frame)
                for (int pass = 0; pass < 3; ++pass)
                {
                    if (!used[pass]) continue;
                    const TEXSEL sel = TexselFromShd(sh.get(), frame, pass);
                    // A filtered record deliberately has no payload in this
                    // world. CLUTs only matter to indexed transfers. Passing
                    // a selected, malformed payload to the decoder must fail.
                    const bool indexed = sel.pbmp && (sel.pbmp->psm == 0x13 || sel.pbmp->psm == 0x14);
                    if (!sel.pbmp || (sel.pbmp->texk == TEXK_Filtered && !sel.pbmp->pab) ||
                        (indexed && (!sel.pclut || (sel.pclut->texk == TEXK_Filtered && !sel.pclut->pargba))))
                    {
                        ++missing;
                        continue;
                    }
                    auto [it, fresh] = names.try_emplace(std::make_pair(sel.pbmp, sel.pclut));
                    if (fresh)
                    {
                        if (!FDecodeTexture(sel.pbmp, sel.pclut, pixels, error))
                        {
                            if (++errors <= 4)
                                std::fprintf(stderr, "World %d shader %d frame %d pass %d: %s\n",
                                             i, sh->id, frame, pass, error.c_str());
                            continue;
                        }
                        it->second = SzTextureModName(pixels, sel.pbmp->dx, sel.pbmp->dy);
                    }
                    if (it->second.empty()) continue;
                    ++records;
                    std::printf("texture-id %d %d %d %d %d %s\n", i, sh->id, frame, pass, sel.pbmp->id, it->second.c_str());
                }
        }
        std::fprintf(stderr, "World %d: %zu texture bindings, %zu empty selections, %zu decode errors\n",
                     i, records, missing, errors);
        if (!records || errors) return 1;
    }
    return loaded && std::fflush(stdout) == 0 && !std::ferror(stdout) ? 0 : 1;
}

int DumpWorld(const std::string& w, const std::string& out, bool fObjects, bool fGroups)
{
    InitClasses();
    int cfail = 0, cworld = 0;
    if (w == "all")
    {
        for (int i = 0; i < sly3::CWORLD; ++i)
            if (g_disc.FkWorld(i).cb) { ++cworld; cfail += DumpWorldOne(i, stdout, fObjects, fGroups, ""); }
        std::printf("%d worlds, %d failed\n", cworld, cfail);
        return cfail ? 1 : 0;
    }
    FK fk;
    int iworld = -1;
    std::string error;
    if (!FResolveWorld(w, fk, iworld, error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 2; }
    return DumpWorldOne(iworld, stdout, fObjects, fGroups, out);
}

// Per ALO: oid and each transform record's world translation (to compare with the reference's records +0x70)
void DumpXfs(const SW* psw, FILE* pf)
{
    for (int cid = 0x30; cid < 0x6D; ++cid)
        for (const LO* plo : psw->mpcidaplo[cid])
        {
            const ALO* palo = static_cast<const ALO*>(plo);
            std::fprintf(pf, "%d %zu", plo->oid, palo->axf.size());
            if (std::getenv("DUMPXF_OPTS"))
            {
                std::fprintf(pf, " opts");
                for (const OPT& o : plo->aopt)
                {
                    std::fprintf(pf, " %d:%d", o.eopid, o.aval.empty() ? 0 : o.aval[0].n);
                    if (!o.aval.empty() && !o.aval[0].an.empty())
                    {
                        std::fprintf(pf, "[");
                        for (int16_t k : o.aval[0].an) std::fprintf(pf, "%d,", k);
                        std::fprintf(pf, "]");
                    }
                }
                std::fprintf(pf, " parent %d", plo->paloParent ? plo->paloParent->oid : -1);
            }
            for (const auto& pxf : palo->axf)
                std::fprintf(pf, " %.1f,%.1f,%.1f", pxf->matWorld[3].x, pxf->matWorld[3].y, pxf->matWorld[3].z);
            std::fputc('\n', pf);
        }
}

void DumpObjects(const SW* psw, FILE* pf)
{
    // (debug, surveys: SLY3_DUMP_FLAT=1: the globs that are flat (one extent under 8 % of the largest), person-sized, with
    // their mean colour and bones: a painted / shadow card)
    if (std::getenv("SLY3_DUMP_FLAT"))
        for (const auto& uplo : psw->aploAll)
        {
            const LO* plo = uplo.get();
            const ALO* pa = dynamic_cast<const ALO*>(plo);
            if (!pa || !pa->pglobset) continue;
            const auto& ag = pa->pglobset->aglob;
            for (size_t i = 0; i < ag.size(); ++i)
            {
                const GLOB& g = ag[i];
                if (g.avtx.size() < 3) continue;
                glm::vec3 lo(1e30f), hi(-1e30f), c(0.0f);
                float a = 0.0f;
                for (const VTXGLOB& v : g.avtx)
                {
                    lo = glm::min(lo, v.pos), hi = glm::max(hi, v.pos);
                    c += glm::vec3(float(v.rgbaA & 0xFF), float((v.rgbaA >> 8) & 0xFF), float((v.rgbaA >> 16) & 0xFF));
                    a += float(v.rgbaA >> 24);
                }
                c /= float(g.avtx.size()), a /= float(g.avtx.size());
                const glm::vec3 e = hi - lo;
                const float emax = std::max({e.x, e.y, e.z}), emin = std::min({e.x, e.y, e.z});
                if (emax < 60.0f || emax > 1500.0f || emin > 0.08f * emax) continue;
                std::fprintf(pf, "flat oid %d cid 0x%02X parent %d glob %zu nv %zu bones %d ext %.0f %.0f %.0f rgb %.0f %.0f %.0f a %.0f hidden %d rp %d centre %.0f %.0f %.0f\n", plo->oid, plo->Cid(),
                             plo->paloParent ? plo->paloParent->oid : -1, i, g.avtx.size(), int(g.cbone), e.x, e.y, e.z, c.r, c.g, c.b, a, int(g.fHidden), int(g.rp3), 0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z));
            }
        }
    // (debug, surveys: SLY3_DUMP_GLOBS=1: every glob of every object: its mesh kind, Sly 3 rp (6 / 7: the shadow
    // screen effects), vertex / effect counts, hidden, the object's place and the glob's centre)
    if (std::getenv("SLY3_DUMP_GLOBS"))
        for (const auto& uplo : psw->aploAll)
        {
            const ALO* pa = dynamic_cast<const ALO*>(uplo.get());
            if (!pa || !pa->pglobset) continue;
            const glm::vec3 p = PosLoWorld(const_cast<ALO*>(pa));
            const auto& ag = pa->pglobset->aglob;
            for (size_t i = 0; i < ag.size(); ++i)
            {
                const GLOB& g = ag[i];
                const glm::vec3 c = g.fDraw ? g.posCenter : g.posSphere;
                std::fprintf(pf, "glob oid %d cid 0x%02X parent %d group %d glob %zu meshk %d rp3 %d nv %zu nfx %zu hidden %d grf 0x%x pos %.0f %.0f %.0f centre %.0f %.0f %.0f r %.0f\n",
                             pa->oid, pa->Cid(), pa->paloParent ? pa->paloParent->oid : -1, pa->igrp, i, int(g.meshk), int(g.rp3), g.avtx.size(),
                             g.asubfx.size(), int(g.fHidden), g.grfGroup, p.x, p.y, p.z, c.x, c.y, c.z, g.fDraw ? g.sRadius : g.sRadiusSphere);
                if (!g.avtx.empty())
                {
                    int aMinA = 255, aMaxA = 0, aMinB = 255, aMaxB = 0;
                    for (const VTXGLOB& v : g.avtx)
                        aMinA = std::min(aMinA, int(v.rgbaA >> 24)), aMaxA = std::max(aMaxA, int(v.rgbaA >> 24)),
                        aMinB = std::min(aMinB, int(v.rgbaB >> 24)), aMaxB = std::max(aMaxB, int(v.rgbaB >> 24));
                    glm::vec3 lo(1e30f), hi(-1e30f);
                    for (const VTXGLOB& v : g.avtx) lo = glm::min(lo, v.pos), hi = glm::max(hi, v.pos);
                    std::fprintf(pf, "  alpha A %d..%d B %d..%d unbaked %d box %.0f %.0f %.0f .. %.0f %.0f %.0f\n", aMinA, aMaxA, aMinB, aMaxB, int(FGlobLit(g)),
                                 lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
                }
                // (its shaders: id / kind / flags, texture frames: bmp id dx x dy, conditions)
                auto printShd = [&](const SHD* pshd) {
                    if (!pshd) return;
                    std::fprintf(pf, "  shd %d k %d grf 0x%x saa %d", pshd->id, pshd->shdk, pshd->grfshd, pshd->psaa ? pshd->psaa->cid : -1);
                    for (const TEX& t : pshd->atex)
                        for (const BMP* pb : t.apbmp)
                            if (pb) std::fprintf(pf, " bmp %d %dx%d cond %d", pb->id, pb->dx, pb->dy, int(pb->ccond));
                    std::fputc('\n', pf);
                };
                for (const SUBGLOB& s : g.asubglob) printShd(s.pshd);
                for (const SUBFX& s : g.asubfx)
                {
                    printShd(s.pshd);
                    glm::vec3 lo(1e30f), hi(-1e30f);
                    for (const glm::vec3& v : s.apos) lo = glm::min(lo, v), hi = glm::max(hi, v);
                    if (!s.apos.empty())
                        std::fprintf(pf, "  fx npos %zu nipos %zu bones %d box %.0f %.0f %.0f .. %.0f %.0f %.0f\n", s.apos.size(), s.aipos.size(), int(g.cbone),
                                     lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
                    if (std::getenv("SLY3_DUMP_GLOBS")[0] == '2')
                        for (const glm::vec3& v : s.apos) std::fprintf(pf, "   v %.1f %.1f %.1f\n", v.x, v.y, v.z);
                }
            }
        }
    std::fprintf(pf, "# cid class oid parent-oid group name\n");
    for (int cid = 0; cid < CID_Max; ++cid)
        for (const LO* plo : psw->mpcidaplo[cid])
        {
            // (world files carry no object names: objects are known by oid; the class name is printed)
            const std::string name = "-";
            std::fprintf(pf, "0x%02X %s %d %d %d %s", cid, g_acls[cid].name, plo->oid,
                         plo->paloParent ? plo->paloParent->oid : -1, plo->igrp, name.c_str());
            if (std::getenv("SLY3_DUMP_POS") && FCidDerivedFrom(cid, sly3::CID_ALO))   // (debug: the object's place, its globs' count)
            {
                const glm::vec3 p = PosLoWorld(const_cast<LO*>(plo));
                std::fprintf(pf, " pos %.0f %.0f %.0f globs %zu", p.x, p.y, p.z, static_cast<const ALO*>(plo)->pglobset ? static_cast<const ALO*>(plo)->pglobset->aglob.size() : size_t(0));
            }
            if (std::getenv("SLY2_DUMP_EXTRA"))
            {
                const LO* proot = plo;
                while (proot->paloParent) proot = proot->paloParent;
                const WE* pwe = proot->igrp >= 0 && proot->igrp < int(psw->awe.size()) ? &psw->awe[proot->igrp] : nullptr;
                std::fprintf(pf, " root %d clone %d x5c %d used %d cinst %d frame %d", proot->oid, proot->iclone,
                             pwe ? pwe->x5C : -9, pwe ? pwe->cUsed : -9, pwe ? pwe->cinst : -9, plo->pframe ? 1 : 0);
                std::fprintf(pf, " grfLoad 0x%x st %d removed %d inworld %d mask 0x%x radius %g opts", plo->grfLoad, plo->st, plo->fRemoved,
                             plo->fInWorld, plo->bMask, plo->sRadius);
                for (const OPT& o : plo->aopt)
                {
                    std::fprintf(pf, " %d:%d", o.eopid, o.aval.empty() ? 0 : o.aval[0].n);
                    if (!o.aval.empty() && !o.aval[0].an.empty())
                    {
                        std::fprintf(pf, "[");
                        for (int16_t k : o.aval[0].an) std::fprintf(pf, "%d,", k);
                        std::fprintf(pf, "]");
                    }
                }
            }
            std::fputc('\n', pf);
        }
}
}

int PhysCheckMain(const std::vector<std::string>& args);  // physcheck.cpp

#include "pcguard.h"
#include "vr.h"

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__)
#include <csignal>
#include <unistd.h>
#endif
// (a crash or a hang: "crash:" / "hang:" lines with the stack, a minidump on Windows; the output unbuffered)
#include "../platform/crash_report.h"

#include "gl.h"
#include "../platform/gl_context.h"
#if defined(_WIN32) && SLY3_EDITOR && defined(CANE_VULKAN) && defined(SLY_RUNTIME_WASM)
#include "shader_compile.h"
// Offline Studio check. Read the named stages and optional v2 pipeline from
// a private directory. No renderer, mod activation, data or profile is needed.
static int CheckStudioGLSL()
{
    namespace packs = slyforge::packs;
    try {
        const auto files = packs::loadSources(".", true);
        if (!files.pipeline.empty()) {
            packs::validateProgram(files);
            std::puts("slyforge-glsl/2");
            return 0;
        }
        auto code = packs::prepare(files, true);
        packs::Compiler compiler;
        compiler.build(code.vs, 0);
        compiler.build(code.fs, 1);
        std::puts("slyforge-glsl/1");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%.1024s\n", e.what());
        return 1;
    }
}
#endif
// --gl-selftest [--out PNG]: the game's renderer as it starts for play (the window, the context: Metal on Apple,
// OpenGL / Vulkan elsewhere, every program built), a few presented frames of a known colour, the scene target read
// back (and written to PNG). No game data. The iOS CI starts it from the launcher as Play does (ios_app.mm,
// platform/ios/glfw_sdl_ios.cpp --ios-smoke), so the game's window and renderer are checked where no disc is.
static int GlSelfTestCommand(const std::string& out)
{
    std::string error;
#if defined(CANE_IOS) || defined(__ANDROID__)
    constexpr bool fVisible = true;   // (a phone's window is the screen)
#else
    constexpr bool fVisible = false;
#endif
    if (!g_gl.FInit(1280, 720, fVisible, "Sly3-Release", error))
    {
        std::fprintf(stderr, "gl-selftest: FAILED: %s\n", error.c_str());
        g_gl.Terminate();
        return 1;
    }
    std::printf("gl-selftest: %s / %s, scene %dx%d\n", reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                reinterpret_cast<const char*>(glGetString(GL_VERSION)), g_gl.renderWidth, g_gl.renderHeight);
    // (an error the start left behind fails the test as one in the frames does; reported apart so the log says which)
    const GLenum errInit = glGetError();
    if (errInit != GL_NO_ERROR) std::printf("gl-selftest: GL error 0x%x after the renderer's start\n", unsigned(errInit));
    // (a program that did not build: the game would fall back to a variant, which is not what Play is meant to run)
    int cShaderErrors = g_cShaderErrors;
#ifdef SLY_RUNTIME_BEHAVIOR
    // (the mod materials' program too, which the game builds only for a mod that needs it)
    if (slyforge::packs::materialAtlasShader && !FBuildGlobMaterial()) cShaderErrors = std::max(cShaderErrors, g_cShaderErrors) + 1;
#endif
    if (cShaderErrors) std::printf("gl-selftest: %d program(s) failed to build (shader compile / link error above)\n", cShaderErrors);
    for (int frame = 0; frame < 30; ++frame)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, g_gl.FboScene());
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        g_gl.Present();
        cane::gl::SwapBuffers(g_gl.window);
        glfwPollEvents();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, g_gl.FboScene());
    glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    // (the scene target's centre must be the colour cleared)
    unsigned char rgba[4] = {};
    glBindFramebuffer(GL_FRAMEBUFFER, g_gl.FboScene());
    if (g_gl.FboScene() == g_gl.fbo)
        glReadPixels(g_gl.renderWidth / 2, g_gl.renderHeight / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    const bool fWritten = out.empty() || g_gl.FWriteScreenshot(out);
    const bool fColor = g_gl.FboScene() != g_gl.fbo || (std::abs(rgba[0] - 64) <= 2 && std::abs(rgba[1] - 128) <= 2 && std::abs(rgba[2] - 191) <= 2);
    const GLenum err = glGetError();
    std::printf("gl-selftest: centre %d %d %d (cleared 64 128 191), GL error 0x%x%s%s\n", rgba[0], rgba[1], rgba[2], unsigned(err),
                out.empty() ? "" : fWritten ? ", wrote " : ", FAILED to write ", out.c_str());
    g_gl.Terminate();
    const bool fOk = fWritten && fColor && err == GL_NO_ERROR && errInit == GL_NO_ERROR && cShaderErrors == 0;
    std::printf("gl-selftest: %s\n", fOk ? "passed" : "FAILED");
    return fOk ? 0 : 1;
}

// The tool commands leave through std::_Exit (no static destructors after the worlds they loaded). iOS runs them in
// the app's own process (platform/ios/ios_app.h), where that would end the app: there they return from main.
#if defined(CANE_IOS)
#define SLY3_LEAVE_TOOL(rc) return (rc)
#else
#define SLY3_LEAVE_TOOL(rc) std::_Exit(rc)
#endif

#ifdef __SWITCH__
// (the Switch: SafeHouse.nro runs this one as the PC launcher would, cane_game_sly3 at the end of this file)
#include "../platform/switch/runtime.h"
#define main Sly3Main
#endif

int main(int argc, char** argv)
{
#if defined(_WIN32) && SLY3_EDITOR
#if defined(CANE_VULKAN) && defined(SLY_RUNTIME_WASM)
    if (argc == 2 && !std::strcmp(argv[1], "--editor-glsl-check")) {
        return CheckStudioGLSL();
    }
#endif
    // Keep model inspection separate from gameplay, mod discovery and user settings.
    if (argc == 2 && !std::strcmp(argv[1], "--editor-skin-support")) {
        std::puts("slyforge-skin/1");
        return 0;
    }
    if (argc >= 2 && !std::strcmp(argv[1], "--editor-skin-read")) {
        int RunEditorSkinReader(int, char**);
        return RunEditorSkinReader(argc, argv);
    }
#endif
#ifdef SLY_RUNTIME_WASM
#ifdef SLY_RUNTIME_BEHAVIOR
    if (argc == 2 && !std::strcmp(argv[1], "--guest-object-support")) {
        std::puts("slyforge-guest-object/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-object-preview-support")) {
        std::puts("slyforge-guest-object-preview/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-ground-preview-support")) {
        std::puts("slyforge-guest-ground-preview/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-ui-support")) {
        std::puts("slyforge-guest-ui/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-dual-level-support")) {
        std::puts("slyforge-guest-dual-level/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-level-support")) {
        std::puts("slyforge-guest-level/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-asset-reload-version")) {
        std::puts("sly3-runtime-asset-reload:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-reload-version")) {
        std::puts("sly3-runtime-reload:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-camera-version")) {
        std::puts("sly3-runtime-camera:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-menu-version")) {
        std::puts("sly3-runtime-menu:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-panel-version")) {
        std::puts("sly3-runtime-panel:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-policy-version")) {
        std::puts("sly3-runtime-policy:2");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-gadgets-version")) {
        std::puts("sly3-runtime-gadgets:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-entities-version")) {
        std::puts("sly3-runtime-entities:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-services-version")) {
        std::puts("sly3-runtime-services:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-dependencies-version")) {
        std::puts("sly3-runtime-dependencies:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-library-version")) {
        std::puts("sly3-runtime-library:1");
        return 0;
    }
#endif
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-world-version")) {
        std::puts("sly3-runtime-world:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-behavior-version")) {
#ifdef SLY_RUNTIME_BEHAVIOR
        std::puts("sly3-runtime-behavior:1");
        return 0;
#else
        return 2;
#endif
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-runtime-test-version")) {
        std::puts("sly3-runtime-test:0.1");
        return 0;
    }
#endif
    if (argc == 2 && !std::strcmp(argv[1], "--mod-free-roam-support")) {
        std::puts("slyforge-mod-free-roam/1");
        return 0;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (argc == 2 && !std::strcmp(argv[1], "--mod-level-package-support")) {
        std::puts("slyforge-level-package/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--mod-level-atmosphere-support")) {
        std::puts("slyforge-level-atmosphere/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--guest-level-atmosphere-support")) {
        std::puts("slyforge-guest-level-atmosphere/1");
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && !std::strcmp(argv[1], "--mod-editor-preview-support")) {
        std::puts("slyforge-editor-preview/1");
        std::puts("slyforge-editor-input/1");
        return 0;
    }
#endif
#endif
#if defined(SLY_RUNTIME_BEHAVIOR) && defined(_WIN32)
    if (argc == 2 && !std::strcmp(argv[1], "--mod-level-design-support")) {
        std::puts("slyforge-level-design/1");
        return 0;
    }
#endif
    if (argc == 2 && !std::strcmp(argv[1], "--mod-test-world-support")) {
        std::puts("slyforge-mod-test-world/1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--mod-sea-test-support")) {
        std::puts("slyforge-mod-sea-test/1");
        return 0;
    }
#if SLY3_EDITOR
    if (argc == 2 && !std::strcmp(argv[1], "--vehicle-appearance-version")) {
        std::puts("sly3-vehicle-appearance:2");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--vehicle-door-animation-version")) {
        std::puts("sly3-vehicle-door-animation:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--vehicle-spawn-version")) {
        std::puts("sly3-vehicle-spawn:1");
        return 0;
    }
#endif
#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
    if (argc == 2 && !std::strcmp(argv[1], "--sly-player-model-version")) {
        std::puts("sly3-player-model:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--sly-player-idle-animation-version")) {
        std::puts("sly3-player-idle-animation:1");
        return 0;
    }
    const bool checkPose = argc == 3 && !std::strcmp(argv[1], "--check-sly-player-pose");
    if (checkPose || ((argc == 3 || argc == 4) && !std::strcmp(argv[1], "--check-sly-player-model"))) {
        std::string error;
        if (!sly3::SlyPlayerVariant::Check(argv[2], argc == 4 ? argv[3] : "", error, checkPose)) {
            std::fprintf(stderr, "player variant: %s\n", error.c_str());
            return 1;
        }
        std::puts("sly3-player-model:valid");
        return 0;
    }
#endif
    if (argc == 2 && !std::strcmp(argv[1], "--gadget-definition-version")) {
        std::puts("sly3-gadget-definition:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--gadget-hud-version")) {
        std::puts("sly3-gadget-hud:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--gadget-audio-version")) {
        std::puts("sly3-gadget-audio:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--gadget-attachment-version")) {
        std::puts("sly3-gadget-attachment:1");
        return 0;
    }
    if (argc == 3 && !std::strcmp(argv[1], "--check-gadget-attachment")) {
        std::string error;
        if (!sly3::CheckGadgetAttachment(cane::path(argv[2]), error)) {
            std::fprintf(stderr, "gadget attachment: %s\n", error.c_str());
            return 1;
        }
        std::puts("sly3-gadget-attachment:valid");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--gadget-config-version")) {
        std::puts("sly3-gadget-config:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--mod-api-version")) {
        std::puts("sly3-lua-api:1");
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--mod-lua-debug-version")) {
        std::puts("sly3-lua-debug:1");
        return 0;
    }
#if SLY3_EDITOR
    if (argc == 2 && !std::strcmp(argv[1], "--editor-static-mesh-version")) {
        std::puts("sly3-editor-static-mesh:1");
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && !std::strcmp(argv[1], "--editor-sdk-host-version")) {
        std::puts("sly3-editor-sdk-host:1");
        return 0;
    }
#endif
#endif
    cane::crash::install("Sly3-Release");
    SetRendererRelaunch(argc, argv);   // (renderer.h: a Vulkan error in the first seconds restarts on OpenGL)
    // the mods' audio tools (audiomod.cpp: --make-music, --make-vpk, --make-vag, --export-wav): no game data needed
    {
        int AudioToolMain(int, char**);
        if (const int rc = AudioToolMain(argc, argv); rc >= 0) return rc;
    }
    std::string dumpXf;
    GAMEOPTS go;
    bool fGame = false;
    bool seaTest = false;
    bool seaPractice = false;
    int seaActor = 0;
    int seaAiActor = 0;
    int seaAi = -1;
    bool fExportTextures = false;   // (--export-textures: without --convert, the export command)
    bool fPs3HdPng = false;
    bool fWorldGiven = false;   // (no --world with the launcher's --data-dir: the game as released, from the boot)
    std::string disc, out, trace, dumpObjects, dirMaps = "build/loadmaps";
    bool fVerbose = false;
    int idSong = -1, istem = 1;
    double tSeconds = -1.0;  // (unset: 30 s for the sound commands, the whole movie)
    std::string modsDir, texturePack, languagesDir;
    bool fModsGiven = false, fLanguagesGiven = false;
    std::vector<std::string> adirModPackage;   // --mod-package DIR (repeatable): loaded last (platform/mod_package.h)
#ifdef SLY_RUNTIME_BEHAVIOR
    std::filesystem::path levelPackage, levelPreview;
    bool looseLevel = false;
#endif
    EDITOROPTS eo;   // --editor W (editor.h: the map editor's 3D view, desktop builds; shared with Sly 2)
    const auto editorArgText = [&](int option)
    {
#ifdef _WIN32
        static const auto utf8Args = cane::arguments(argc, argv);
        if (utf8Args.size() == std::size_t(argc - 1) && utf8Args[std::size_t(option - 1)] == argv[option])
            return utf8Args[std::size_t(option)];
#endif
        return std::string(argv[option + 1]);
    };
    bool fNoModPackages = false;               // --no-mod-packages: not the mods folder's Packages/
    LANGIMPORT limport;
    const char* command = nullptr;
    const char* arg = nullptr;
    int filter = -2;
    bool fDumpObjects = false;
    bool fDumpGroups = false;
    const char* arg2 = nullptr;
    int animRefB = 0;
    VIEWOPTS vo;
    std::string cmRanges = "2DDED0+6A0,2DFBC0+2240,FB1580+1100,FB37E0+80,140C9F0+600,1486000+3400";
    bool fCmFree = false;
    struct { bool fAspect = false; DISPASPECT aspect = DISPASPECT_Fit; int internalHeight = -1, frameRate = -1, vsync = -1, window = -1, wideBackgrounds = -1, hqLogo = -1, longShadows = -1, fastShadows = -1, hudPlacement = -1, msaa = -1, upscale = -1, upscalePreset = -1, upscaleSharpness = -1; float drawDistance = -1; } dispo;
    std::vector<std::string> rest, physArgs;
    RENDERER rendererArg = RENDERER::Auto;
    bool fRendererArg = false;
    // (vr.h) SLY2N_VR=1 as --vr. (Android: unlike Sly 2, Sly 3 does not ask for a headset by itself: its VR mode is not
    // ready, and the app shows it as a flat window also on a Meta Quest (FlatGameActivity.java, a 2D panel), where no
    // OpenXR session can show it.)
    // (SLY2N_VR=0: no VR, also on Android: the flat game on a headset, device tests)
    if (const char* sz = std::getenv("SLY2N_VR"); sz) vr::Request(std::atoi(sz) != 0);
    for (int i = 1; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--disc") && i + 1 < argc) disc = argv[++i];
        else if (!std::strcmp(argv[i], "--mods") && i + 1 < argc) { modsDir = argv[++i]; fModsGiven = true; }
        else if (!std::strcmp(argv[i], "--mod-package") && i + 1 < argc) adirModPackage.emplace_back(argv[++i]);
#ifdef SLY_RUNTIME_BEHAVIOR
        else if (!std::strcmp(argv[i], "--mod-level-package")) {
            if (i + 1 >= argc || !*argv[i+1] || !levelPackage.empty()) return 2;
            levelPackage = cane::path(editorArgText(i));
            ++i;
        }
        else if (const auto result = slyforge::ModLoader::parseArgument(i, argc, argv);
                 result != slyforge::ModLoader::Argument::Unknown) {
            if (result == slyforge::ModLoader::Argument::Invalid) return 2;
        }
#endif
        else if (!std::strcmp(argv[i], "--no-mod-packages")) fNoModPackages = true;
        else if (!std::strcmp(argv[i], "--list-gadgets")) command = "list-gadgets";
        else if (!std::strcmp(argv[i], "--texture-pack") && i + 1 < argc) texturePack = argv[++i];
        // (texmod.h: the texture cache's folder, else the user's cache folder; its commands)
        else if (!std::strcmp(argv[i], "--cache-dir") && i + 1 < argc) cane::cacheOverride = cane::absolutePath(cane::path(argv[++i]));
        else if (!std::strcmp(argv[i], "--clear-texture-cache")) command = "clear-texture-cache";
        else if (!std::strcmp(argv[i], "--build-texture-cache")) command = "build-texture-cache";
        else if (!std::strcmp(argv[i], "--texcache-selftest") && i + 1 < argc) { command = "texcache-selftest"; arg = argv[++i]; }
        // The launcher gives Sly 3 its own installation and profile directories.
        else if (!std::strcmp(argv[i], "--data-dir") && i + 1 < argc) cane::dataOverride = cane::absolutePath(cane::path(argv[++i]));
        else if (!std::strcmp(argv[i], "--user-dir") && i + 1 < argc) cane::userOverride = cane::absolutePath(cane::path(argv[++i]));
        // display options for this run (over Settings.ini; display.h)
        else if (!std::strcmp(argv[i], "--aspect") && i + 1 < argc)
        {
            if (!FParseAspect(argv[++i], dispo.aspect)) { std::fprintf(stderr, "bad --aspect (fit, 4:3, 16:9, 16:10, ps2-4:3, ps2-16:9)\n"); return 2; }
            dispo.fAspect = true;
        }
        else if (!std::strcmp(argv[i], "--internal-res") && i + 1 < argc) dispo.internalHeight = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--frame-rate") && i + 1 < argc) dispo.frameRate = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--draw-distance") && i + 1 < argc) dispo.drawDistance = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--vsync") && i + 1 < argc) dispo.vsync = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--wide-backgrounds") && i + 1 < argc) dispo.wideBackgrounds = std::atoi(argv[++i]);   // (the launcher's option)
        else if (!std::strcmp(argv[i], "--hq-logo") && i + 1 < argc) dispo.hqLogo = std::atoi(argv[++i]);   // (QoL: the launcher's logo in the front end)
        else if (!std::strcmp(argv[i], "--long-shadows") && i + 1 < argc) dispo.longShadows = std::atoi(argv[++i]);   // (QoL: display.h fLongShadows)
        else if (!std::strcmp(argv[i], "--fast-shadows") && i + 1 < argc) dispo.fastShadows = std::atoi(argv[++i]);   // (low-end: display.h fFastShadows)
        // (display.h fUpscale: off or fsr1; the preset 0..3 or its name; the sharpness 0..100)
        else if (!std::strcmp(argv[i], "--upscale") && i + 1 < argc) dispo.upscale = !std::strcmp(argv[++i], "fsr1") || !std::strcmp(argv[i], "1") ? 1 : 0;
        else if (!std::strcmp(argv[i], "--upscale-preset") && i + 1 < argc)
        {
            const char* psz = argv[++i];
            static const char* const s_aszPreset[] = {"ultra", "quality", "balanced", "performance"};
            for (int j = 0; j < 4; ++j)
                if (!std::strcmp(psz, s_aszPreset[j]) || (psz[0] == char('0' + j) && !psz[1])) dispo.upscalePreset = j;
        }
        else if (!std::strcmp(argv[i], "--upscale-sharpness") && i + 1 < argc) dispo.upscaleSharpness = std::clamp(std::atoi(argv[++i]), 0, 100);
        else if (!std::strcmp(argv[i], "--hud-placement") && i + 1 < argc)   // (display.h hudPlacement: 4:3 | 16:9 | 16:10 | match, or 0..3)
        {
            const std::string v = argv[++i];
            dispo.hudPlacement = v == "16:9" ? 1 : v == "16:10" ? 2 : v == "match" || v == "Match Screen" ? 3 : v == "4:3" ? 0 : std::clamp(std::atoi(v.c_str()), 0, 3);
        }
        else if (!std::strcmp(argv[i], "--window-mode") && i + 1 < argc) dispo.window = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc)   // (renderer.h: auto, vulkan, opengl)
        {
            if (!FParseRenderer(argv[++i], &rendererArg)) { std::fprintf(stderr, "bad --renderer (auto, vulkan, opengl)\n"); return 2; }
            fRendererArg = true;
        }
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!std::strcmp(argv[i], "--list-keys") || !std::strcmp(argv[i], "--list-files")) command = "list-keys";
        else if (!std::strcmp(argv[i], "--vt-dump") && i + 1 < argc) { command = "vt-dump"; arg = argv[++i]; }  // (vtaudit.cpp)
        else if (!std::strcmp(argv[i], "--option-fields") && i + 1 < argc) { command = "option-fields"; arg = argv[++i]; }  // (brx.cpp)
        else if (!std::strcmp(argv[i], "--maps") && i + 1 < argc) dirMaps = argv[++i];
        else if (!std::strcmp(argv[i], "-v")) fVerbose = true;
        else if (!std::strcmp(argv[i], "--blends") || !std::strcmp(argv[i], "--ai") || !std::strcmp(argv[i], "--ai-carry")) {}  // (anim-ref)
        else if (!std::strcmp(argv[i], "--splice-selftest")) command = "splice-selftest";
        else if (!std::strcmp(argv[i], "--language-selftest") && i + 1 < argc) { command = "language-selftest"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--action-input-selftest")) command = "action-input-selftest";
        else if (!std::strcmp(argv[i], "--settings-selftest")) command = "settings-selftest";
        else if (!std::strcmp(argv[i], "--renderer-selftest")) command = "renderer-selftest";
        else if (!std::strcmp(argv[i], "--gl-selftest")) command = "gl-selftest";
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
        else if (!std::strcmp(argv[i], "--studio-selftest")) command = "studio-selftest";
#endif
        else if (!std::strcmp(argv[i], "--rumble-selftest")) command = "rumble-selftest";
        else if (!std::strcmp(argv[i], "--audio-selftest")) { command = "audio-selftest"; if (i + 1 < argc && argv[i + 1][0] != '-') arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--list-audio-devices")) command = "list-audio-devices";
        else if (!std::strcmp(argv[i], "--parse-splice") && i + 1 < argc) { command = "parse-splice"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--eval-splice") && i + 1 < argc) { command = "eval-splice"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--dump-world") && i + 1 < argc) { command = "dump-world"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--groups")) fDumpGroups = true;
        else if (!std::strcmp(argv[i], "--load-world") && i + 1 < argc) { command = "load-world"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--load-trace") && i + 1 < argc) trace = argv[++i];
        else if (!std::strcmp(argv[i], "--dump-xf") && i + 1 < argc) dumpXf = argv[++i];
        else if (!std::strcmp(argv[i], "--world") && i + 1 < argc)
        {
            fWorldGiven = true;
            // W or W:TASK (a job start, like the reference's --warp)
            std::string w = argv[++i];
            const size_t colon = w.find(':');
            if (colon != std::string::npos) { go.task = std::atoi(w.c_str() + colon + 1); w = w.substr(0, colon); }
            go.world = w;
            fGame = true;
        }
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) { go.cframe = std::atoi(argv[++i]); fGame = true; }
        else if (!std::strcmp(argv[i], "--mod-free-roam")) { go.fModFreeRoam = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--mod-test-world")) { go.fModTestWorld = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--sea-free")) seaPractice = true;
        else if (!std::strcmp(argv[i], "--sea-language") && i+1<argc) {
            std::string lang=argv[++i];
            if (lang.size()<2 || lang.size()>15 ||
                lang.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_")!=std::string::npos) return 2;
            lang.resize(lang.find_first_of("-_")==std::string::npos ? lang.size() : lang.find_first_of("-_"));
            if (lang.size()!=2) return 2;
            for(char& c:lang) if(c>='A' && c<='Z') c=char(c+('a'-'A'));
            g_seaLocale=(lang=="no" || lang=="nn") ? "nb" : lang;
        }
        else if (!std::strcmp(argv[i], "--mod-sea-test")) { seaTest = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--sea-actor") || !std::strcmp(argv[i], "--sea-ai-actor"))
        {
            const char* option = argv[i];
            int& oid = !std::strcmp(option, "--sea-actor") ? seaActor : seaAiActor;
            if (i + 1 >= argc || oid) { std::fprintf(stderr, "%s needs one ship OID\n", option); return 2; }
            const std::string value = argv[++i];
            const auto result = std::from_chars(value.data(), value.data() + value.size(), oid);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || oid <= 0)
            {
                std::fprintf(stderr, "%s needs a positive ship OID\n", option);
                return 2;
            }
        }
        else if (!std::strcmp(argv[i], "--sea-ai"))
        {
            if (i + 1 >= argc || seaAi >= 0 || (std::strcmp(argv[i + 1], "on") && std::strcmp(argv[i + 1], "off")))
            {
                std::fprintf(stderr, "--sea-ai accepts on or off once\n");
                return 2;
            }
            seaAi = !std::strcmp(argv[++i], "on");
        }
        else if (!std::strcmp(argv[i], "--vehicle-appearance-playtest")) { go.fVehicleAppearancePlaytest = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--vehicle-spawn-playtest")) { go.fVehicleSpawnPlaytest = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--sly-player-variant") && i + 1 < argc) { go.slyPlayerVariant = argv[++i]; fGame = true; }
        else if (!std::strcmp(argv[i], "--headless")) { go.fHeadless = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--vr")) vr::Request(true);   // (vr.h: a headset through OpenXR, if there is one)
        else if (!std::strcmp(argv[i], "--fixed-dt")) go.fFixedDt = true;
        else if (!std::strcmp(argv[i], "--save") && i + 1 < argc) go.save = argv[++i];
        else if (!std::strcmp(argv[i], "--print-progress") && i + 1 < argc) { go.aprintProgress.push_back(argv[++i]); fGame = true; }
        else if (!std::strcmp(argv[i], "--frame-dump") && i + 1 < argc) { go.frameDump = argv[++i]; fGame = true; }
        else if (!std::strcmp(argv[i], "--sly-start") && i + 1 < argc) { go.slyStart = argv[++i]; fGame = true; }
        else if (!std::strcmp(argv[i], "--sly-ref") && i + 1 < argc) go.slyRef = argv[++i];
        else if (!std::strcmp(argv[i], "--gang-start") && i + 1 < argc) { go.gangStart = argv[++i]; fGame = true; }
        else if (!std::strcmp(argv[i], "--gang-ref") && i + 1 < argc) go.gangRef = argv[++i];
        else if (!std::strcmp(argv[i], "--press-vblank-base") && i + 1 < argc) go.vbBase = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--press") && i + 1 < argc)
        {
            if (!FParseJoyPresses(argv[++i], go.apress)) { std::fprintf(stderr, "bad --press\n"); return 2; }
        }
        else if (!std::strcmp(argv[i], "--filter") && i + 1 < argc) filter = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--dump-objects"))
        {
            fDumpObjects = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') dumpObjects = argv[++i];
        }
        else if (!std::strcmp(argv[i], "--test-load") && i + 2 < argc) { command = "test-load"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--ram") && i + 1 < argc) g_ramPath = argv[++i];
        else if (!std::strcmp(argv[i], "--anim-test") && i + 1 < argc) { command = "anim-test"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--anim-pose") && i + 2 < argc) { command = "anim-pose"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--ai-free") && i + 3 < argc) { command = "ai-free"; arg = argv[++i]; arg2 = argv[++i]; animRefB = ++i; }
        else if (!std::strcmp(argv[i], "--anim-run") && i + 3 < argc) { command = "anim-run"; arg = argv[++i]; arg2 = argv[++i]; animRefB = ++i; }
        else if (!std::strcmp(argv[i], "--anim-ref") && i + 3 < argc) { command = "anim-ref"; arg = argv[++i]; arg2 = argv[++i]; animRefB = ++i; }
        else if ((!std::strcmp(argv[i], "--frames") || !std::strcmp(argv[i], "--dump") || !std::strcmp(argv[i], "--then")) && i + 1 < argc) ++i;  // (anim-test / anim-ref)
        else if (!std::strcmp(argv[i], "--cm-check") && i + 1 < argc) { command = "cm-check"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--cm-ranges") && i + 1 < argc) cmRanges = argv[++i];
        else if (!std::strcmp(argv[i], "--cm-free")) fCmFree = true;
        else if (!std::strcmp(argv[i], "--crv-check") && i + 1 < argc) { command = "crv-check"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--actor-check") && i + 1 < argc) { command = "actor-check"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--view-world") && i + 1 < argc) { command = "view-world"; vo.iworld = std::atoi(argv[++i]); }
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) vo.screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--camera") && i + 1 < argc) vo.camera = argv[++i];
        else if (!std::strcmp(argv[i], "--camera-ram") && i + 1 < argc) vo.cameraRam = argv[++i];
        else if (!std::strcmp(argv[i], "--loadmaps") && i + 1 < argc) vo.loadmaps = argv[++i];
        // (splitscreen3.h, tests) --mp: the two-player games' test entry (with --world 3:1811 Cops and Robbers' start, or a
        // later task of it: its job's split screen); --split N: the split screen with N players forced in any world
        else if (!std::strcmp(argv[i], "--mp") || (!std::strcmp(argv[i], "--split") && i + 1 < argc))
        {
            const bool fMp = !std::strcmp(argv[i], "--mp");
            const char* pchzKey = fMp ? "SLY3_SPLITSTART" : "SLY3_SPLIT";
            const char* pchzValue = fMp ? "1" : argv[++i];
#ifdef _WIN32
            _putenv_s(pchzKey, pchzValue);
#else
            setenv(pchzKey, pchzValue, 1);
#endif
        }
        else if (!std::strcmp(argv[i], "--size") && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &vo.width, &vo.height);
        else if (!std::strcmp(argv[i], "--msaa") && i + 1 < argc) dispo.msaa = vo.msaa = std::atoi(argv[++i]);   // (the game: over Settings.ini)
        else if (!std::strcmp(argv[i], "--no-cel")) vo.fNoCel = true;
        else if (!std::strcmp(argv[i], "--from-map")) vo.fFromMap = true;
        else if (!std::strcmp(argv[i], "--no-fog")) vo.fNoFog = true;
        else if (!std::strcmp(argv[i], "--no-shadow")) vo.fNoShadow = true;
        else if (!std::strcmp(argv[i], "--time") && i + 1 < argc) vo.tAnim = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--text-test") && i + 2 < argc) { command = "view-world"; vo.iworld = std::atoi(argv[++i]); vo.textTest = argv[++i]; }
        else if (!std::strcmp(argv[i], "--text-size") && i + 1 < argc) vo.textSize = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--hud-ram") && i + 1 < argc) vo.hudRam = argv[++i];
        else if (!std::strcmp(argv[i], "--screens") && i + 1 < argc) vo.screens = argv[++i];
        else if (!std::strcmp(argv[i], "--bench") && i + 1 < argc) vo.cframeBench = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--fade") && i + 1 < argc) vo.fade = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--letterbox") && i + 1 < argc) vo.letterbox = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--wipe") && i + 1 < argc) vo.wipe = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--approx-light")) vo.fApproxLight = true;
        else if (!std::strcmp(argv[i], "--ram-lights")) vo.fRamLights = true;
        else if (!std::strcmp(argv[i], "--particles") && i + 1 < argc) vo.tParticles = float(std::atof(argv[++i]));
        else if (!std::strcmp(argv[i], "--burst") && i + 1 < argc) vo.oidBurst = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--list-sounds") && i + 1 < argc) { command = "list-sounds"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--play-music") && i + 1 < argc) { command = "play-music"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--play-sfx") && i + 1 < argc) { command = "play-sfx"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--play-dialog") && i + 1 < argc) { command = "play-dialog"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--play-movie") && i + 1 < argc) { command = "play-movie"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--list-movies")) command = "list-movies";
        else if (!std::strcmp(argv[i], "--convert") && i + 1 < argc) { command = "convert"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--convert-list")) command = "convert-list";
        else if (!std::strcmp(argv[i], "--whole-worlds")) g_fConvertWholeWorlds = true;
        else if (!std::strcmp(argv[i], "--world-unpack") && i + 2 < argc) { command = "world-unpack"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--world-pack") && i + 2 < argc) { command = "world-pack"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--world-check")) command = "world-check";
        else if (!std::strcmp(argv[i], "--editor") && i + 1 < argc) {
            command = "editor";
            const std::string w = argv[++i];
            if (!w.empty() && w.find_first_not_of("0123456789") == std::string::npos) eo.record = std::atoi(w.c_str());
            else eo.world = w;   // (a world by its name: the editor looks it up)
        }
        else if (!std::strcmp(argv[i], "--editor-project") && i + 1 < argc) eo.project = editorArgText(i++);
        else if (!std::strcmp(argv[i], "--editor-do") && i + 1 < argc) eo.script = editorArgText(i++);
#if defined(_WIN32) && SLY3_EDITOR
        else if (!std::strcmp(argv[i], "--editor-parent-hwnd"))
        {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing --editor-parent-hwnd value\n"); return 2; }
            const std::string_view value = argv[++i];
            const auto result = std::from_chars(value.data(), value.data() + value.size(), eo.sdkParentWindow);
            if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || eo.sdkParentWindow == 0)
            { std::fprintf(stderr, "invalid --editor-parent-hwnd (use a nonzero decimal window handle)\n"); return 2; }
        }
        else if (!std::strcmp(argv[i], "--editor-sdk-dir"))
        {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing --editor-sdk-dir value\n"); return 2; }
            eo.sdkDirectory = editorArgText(i++);
        }
#endif
        else if (!std::strcmp(argv[i], "--editor-hidden")) eo.fHidden = true;
        else if (!std::strcmp(argv[i], "--editor-language") && i + 1 < argc) eo.language = argv[++i];
        else if (!std::strcmp(argv[i], "--editor-size") && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &eo.width, &eo.height);
        else if (!std::strcmp(argv[i], "--editor-record") && i + 1 < argc) { command = "editor-record"; arg = argv[++i]; }   // (editrec_check.cpp)
        else if (!std::strcmp(argv[i], "--convert-worlds") && i + 1 < argc) { command = "convert-worlds"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--world-reduced") && i + 1 < argc) { command = "world-reduced"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--ps2-formats")) g_fConvertPs2 = true;
        else if (!std::strcmp(argv[i], "--flac")) g_nConvertFlac = 1;
        else if (!std::strcmp(argv[i], "--no-flac")) g_nConvertFlac = 0;
        else if (!std::strcmp(argv[i], "--export-textures")) { g_fConvertTextures = true; fExportTextures = true; }
        else if (!std::strcmp(argv[i], "--no-export-textures")) g_fConvertTextures = false;
        else if (!std::strcmp(argv[i], "--dump-text") && i + 1 < argc) { command = "dump-text"; arg = argv[++i]; }
        // (languages, langstore.h) the shared languages folder; importing a disc's / an installation's languages into it
        else if (!std::strcmp(argv[i], "--languages-dir") && i + 1 < argc) { languagesDir = argv[++i]; fLanguagesGiven = true; }
        else if (!std::strcmp(argv[i], "--import-languages") && i + 1 < argc) { command = "import-languages"; limport.dirOut = argv[++i]; }
        else if (!std::strcmp(argv[i], "--move-languages")) limport.fMove = true;
        else if (!std::strcmp(argv[i], "--replace-languages")) limport.fReplace = true;
        else if (!std::strcmp(argv[i], "--only-language") && i + 1 < argc) limport.alangOnly.emplace_back(argv[++i]);
        else if (!std::strcmp(argv[i], "--list-languages")) command = "list-languages";
        else if (!std::strcmp(argv[i], "--dump-world-ids") && i + 1 < argc) { command = "dump-world-ids"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--import-ps3-languages") && i + 2 < argc) { command = "import-ps3-languages"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--texture-index") && i + 1 < argc) { command = "texture-index"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--dump-textures") && i + 2 < argc) { command = "dump-textures"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--ps3-hd-textures") && i + 2 < argc) { command = "ps3-hd-textures"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--ps3-hd-png")) fPs3HdPng = true;   // (--ps3-hd-textures: PNG files, not Textures.pak)
        else if (!std::strcmp(argv[i], "--phys-check"))  // physcheck.cpp: FUNC PREFIX [COUNT] (the rest of the line)
        {
            command = "phys-check";
            while (i + 1 < argc) physArgs.emplace_back(argv[++i]);
        }
        else if (!std::strcmp(argv[i], "--view-movie") && i + 1 < argc) { command = "view-movie"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--song") && i + 1 < argc) idSong = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--stem") && i + 1 < argc) istem = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) tSeconds = std::atof(argv[++i]);
        else rest.emplace_back(argv[i]);
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!levelPackage.empty() && (command || !go.fModTestWorld)) {
        std::fprintf(stderr, "--mod-level-package requires --mod-test-world\n");
        return 2;
    }
    if (slyforge::privateObjectRequested() && (seaTest || command || !go.fModTestWorld || go.fVehicleSpawnPlaytest
        || go.fVehicleAppearancePlaytest || go.fModFreeRoam || go.task >= 0 || !go.slyStart.empty() || !go.gangStart.empty()))
    {
        std::fprintf(stderr, "--guest-object requires --mod-test-world without another playtest, task or alternate start\n");
        return 2;
    }
#endif
    if (seaAiActor && (!seaTest || seaAi != 1))
    {
        std::fprintf(stderr, "--sea-ai-actor requires --mod-sea-test --sea-ai on\n");
        return 2;
    }
    if ((!seaTest && (seaActor || seaAi >= 0 || !g_seaLocale.empty())) || (seaTest && command))
    {
        std::fprintf(stderr, "--sea-actor and --sea-ai require --mod-sea-test without another command\n");
        return 2;
    }
    if (filter != -2) g_nFilterCur = filter;  // (--test-load)
    cane::configureRuntime(rest);
    if (command && !std::strcmp(command, "test-load")) return TestLoad(arg, arg2, fVerbose);
    if (command && !std::strcmp(command, "splice-selftest")) return SpliceSelfTestCommand();
    if (command && !std::strcmp(command, "language-selftest")) return LanguageSelftestCommand(arg);
    // (worldparts.h: a world's parts packed into one file: no game data needed)
    if (command && !std::strcmp(command, "world-pack")) return WorldPackCommand(arg, arg2);
    if (command && !std::strcmp(command, "action-input-selftest")) return sly2actions::SelfTest();
    if (command && !std::strcmp(command, "settings-selftest")) { int SettingsSelfTest(); return SettingsSelfTest(); }   // (settings_test.cpp)
    // (platform/renderer_choice.h: Auto / Vulkan / OpenGL, the fallback's start marker; no GPU needed)
    if (command && !std::strcmp(command, "renderer-selftest"))
        return cane::renderer::selfTest([](const char* sz) { RENDERER r; return FParseRenderer(sz, &r) ? int(r) : -1; });
    if (command && !std::strcmp(command, "rumble-selftest")) return RumbleSelfTestCommand();
    if (!command)
    {
        if (seaPractice && !seaTest) { std::fprintf(stderr,"--sea-free requires --mod-sea-test\n"); return 2; }
        if (seaTest)
        {
            if (fWorldGiven || go.fModFreeRoam || go.fModTestWorld || go.fVehicleAppearancePlaytest
                || go.fVehicleSpawnPlaytest || !go.save.empty() || !go.slyStart.empty()
                || !go.gangStart.empty() || cane::userOverride.empty())
            {
                std::fprintf(stderr, "--mod-sea-test requires a separate --user-dir without a world, task, save or other playtest\n");
                return 2;
            }
#ifdef SLY_RUNTIME_BEHAVIOR
            slyforge::voyage::practice = seaPractice;
#endif
            sly3::ConfigureModSeaTest(seaActor, seaAi == 1, seaAiActor);
            go.fModTestWorld = true;
        }
        if (go.fModFreeRoam)
        {
            if (!fWorldGiven || go.world != "3" || go.task >= 0 || go.fModTestWorld || go.fVehicleAppearancePlaytest
                || !go.save.empty() || !go.slyStart.empty() || !go.gangStart.empty() || cane::userOverride.empty())
            {
                std::fprintf(stderr, "--mod-free-roam requires --world 3 and a separate --user-dir without a task, save or alternate start\n");
                return 2;
            }
            g_fDevCard = false;
        }
        if (go.fVehicleSpawnPlaytest)
        {
            if ((!fWorldGiven && !go.fModTestWorld) || go.task >= 0 || go.fVehicleAppearancePlaytest || !go.save.empty()
                || cane::userOverride.empty() || adirModPackage.empty())
            {
                std::fprintf(stderr, "--vehicle-spawn-playtest needs --world or --mod-test-world, a mod package and a separate user directory\n");
                return 2;
            }
            g_fDevCard = false;
        }
        if (go.fVehicleAppearancePlaytest)
        {
            if (!fWorldGiven || go.task >= 0 || go.fModTestWorld || !go.save.empty() || cane::userOverride.empty() || adirModPackage.empty())
            {
                std::fprintf(stderr, "--vehicle-appearance-playtest needs --world, --mod-package, and a separate --user-dir; omit a task, --save and --mod-test-world\n");
                return 2;
            }
            g_fDevCard = false;
        }
        if (go.fModTestWorld)
        {
#ifdef SLY_RUNTIME_WASM
            if (const auto behavior = slyforge::envPath("SLY3_RUNTIME_TEST_BEHAVIOR"); behavior && !behavior->empty())
            {
#ifdef SLY_RUNTIME_BEHAVIOR
                if (cane::userOverride.empty() || adirModPackage.size() != 1)
                {
                    std::fprintf(stderr, "sly-runtime: staged behavior requires --user-dir and exactly one --mod-package\n");
                    return 2;
                }
#else
                std::fprintf(stderr, "sly-runtime: guest behaviors disabled\n");
                return 2;
#endif
            }
            if (const auto module = slyforge::envPath("SLY3_RUNTIME_TEST_MODULE"); module && !module->empty() && cane::userOverride.empty())
            {
                std::fprintf(stderr, "sly-runtime: --mod-test-world with a staged module requires --user-dir\n");
                return 2;
            }
#endif
            if (fWorldGiven || !go.save.empty())
            {
                std::fprintf(stderr, "--mod-test-world cannot be combined with --world or --save\n");
                return 2;
            }
            // PAL and USA use records 4 (Venice canal) and 32 (open sea).
            go.world = seaTest ? "32" : "4";
#ifdef SLY_RUNTIME_BEHAVIOR
#ifdef _WIN32
            if (const auto* path = _wgetenv(L"SLY3_LEVEL_DESIGN"); path && *path) levelPreview = path;
#endif
            for (const auto& dir : adirModPackage) {
                if (!level_design::packageCandidate(cane::path(dir))) continue;
                if (adirModPackage.size() != 1 || !levelPackage.empty()) {
                    std::fprintf(stderr, "level design: select exactly one package\n");
                    return 2;
                }
                levelPackage = cane::path(dir);
                looseLevel = true;
            }
            if (looseLevel) adirModPackage.clear();
            if (!levelPackage.empty()) {
                if (!levelPreview.empty() || !adirModPackage.empty() || slyforge::ModLoader::privateLibrary() ||
                    std::getenv("SLY3_MOD_PACKAGE") || std::getenv("SLY3_RUNTIME_TEST_MODULE") ||
                    std::getenv("SLY3_RUNTIME_TEST_BEHAVIOR")) {
                    std::fprintf(stderr, "level design: the level package must be the only test input\n");
                    return 2;
                }
                fNoModPackages = true;
            }
            if (!levelPackage.empty() || !levelPreview.empty()) {
                if (seaTest || cane::userOverride.empty() || go.fVehicleSpawnPlaytest || slyforge::privateObjectRequested() ||
                    go.task >= 0 || !go.slyStart.empty() || !go.gangStart.empty()) {
                    std::fprintf(stderr, "level design: use a separate --user-dir and --mod-test-world alone\n");
                    return 2;
                }
                go.world = "3"; // The three supported guard templates live in v_ext in both editions.
            }
#endif
            fWorldGiven = true;
            g_fDevCard = false;
        }
        cane::prepareSeriesSaveProfile(cane::GameId::Sly3, 0x6808, 0x5408);
    }
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    if (command && !std::strcmp(command, "studio-selftest"))
    {
        if (fRendererArg) g_rendererWanted = rendererArg;
        int ShaderStudioSelfTest(const std::string&);
        return ShaderStudioSelfTest(out);
    }
#endif
    if (command && !std::strcmp(command, "gl-selftest"))   // (no disc; --renderer as for play)
    {
        if (fRendererArg) g_rendererWanted = rendererArg;
        return GlSelfTestCommand(out);
    }
    // (audio.h, notes/AUDIO_2026-11-10.md) the devices by name, their fallback / recovery, the USB headset's microphone
    if (command && !std::strcmp(command, "audio-selftest")) { int AudioSelfTest(const char*); return AudioSelfTest(arg ? arg : ""); }
    if (command && !std::strcmp(command, "list-audio-devices"))
    {
        const cane::audio::DeviceList list = ListAudioDevices();
        for (const std::string& n : list.outputs) std::printf("output: %s\n", n.c_str());
        for (const std::string& n : list.inputs) std::printf("input: %s\n", n.c_str());
        return list.available ? 0 : 1;
    }
    std::string error;
    // the mods folder: --mods DIR, SLY2_MODS, else <user dir>/Mods; empty: none
    if (!fModsGiven)
    {
        if (const char* sz = std::getenv("SLY2_MODS")) modsDir = sz;
        else modsDir = cane::utf8(cane::userDirectory() / "Mods");
    }
    g_disc.SetModsDirectory(modsDir);
    // the mod packages: <mods>/Packages/* (platform/mod_package.h, as Sly 2's) and --mod-package DIR / SLY3_MOD_PACKAGE
    if (const char* sz = std::getenv("SLY3_MOD_PACKAGE"); sz && *sz) adirModPackage.emplace_back(sz);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!slyforge::ModLoader::configure(go.fModTestWorld, fNoModPackages, adirModPackage, seaTest)) return 2;
    if (slyforge::ModLoader::privateLibrary() || !levelPackage.empty()) g_disc.SetModsDirectory("");
    if (!fNoModPackages && !modsDir.empty() && !slyforge::ModLoader::privateLibrary() && texturePack.empty()) {
        const auto pack=slyforge::packs::selectedResources(cane::path(modsDir));
        if (!pack.empty()) {
            texturePack=cane::utf8(pack);
            std::printf("resource-packs: %s\n",cane::utf8(pack.filename()).c_str());
        }
    }
#endif
    g_disc.SetModPackages(!fNoModPackages, adirModPackage);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!texturePack.empty()) slyforge::packs::configureMaterials(cane::path(texturePack));
#endif
    SetTexturePackDirectory(texturePack);
    if (command && !std::strcmp(command, "texcache-selftest")) return TextureCacheSelfTest(arg);
    if (command && !std::strcmp(command, "clear-texture-cache")) return ClearTextureCacheCommand();
    if (command && !std::strcmp(command, "build-texture-cache")) return BuildTextureCacheCommand();
    // the shared languages folder (langstore.h): --languages-dir DIR, SLY2_LANGUAGES, else sly3-languages beside a
    // converted installation (the launcher's installations/sly2, installations/sly2-europe, ...); none for a disc image
    if (!fLanguagesGiven)
    {
        if (const char* sz = std::getenv("SLY2_LANGUAGES")) languagesDir = sz;
        // (Sly 3: a disc-image installation, installations/sly3/disc.iso: sly3-languages beside it, the launcher's
        // languagesDir, where the PS3 import writes French / Spanish)
        else if (std::error_code ec3; std::filesystem::is_regular_file(cane::path(DiscPath(disc)), ec3) &&
                                       cane::path(DiscPath(disc)).filename() == "disc.iso")
            languagesDir = cane::utf8(cane::absolutePath(cane::path(DiscPath(disc))).parent_path().parent_path() / "sly3-languages");
        else if (std::error_code ec; std::filesystem::is_directory(cane::path(DiscPath(disc)), ec))
        {
            // (the folder the installation's languages went to, installation.json "languages_dir"; else beside it)
            const auto dir = cane::absolutePath(cane::path(DiscPath(disc)));
            languagesDir = cane::utf8(dir.parent_path() / "sly3-languages");
            try
            {
                std::ifstream in(dir / "installation.json");
                const nlohmann::json j = in ? nlohmann::json::parse(in) : nlohmann::json();
                if (j.is_object() && j.contains("languages_dir") && j.at("languages_dir").is_string())
                    languagesDir = j.at("languages_dir").get<std::string>();
            }
            catch (...) {}
        }
    }
    UpgradeLanguageFolders(cane::path(languagesDir));   // (langids.h: folders with the European disc's numbers)
    g_disc.SetLanguagesDirectory(languagesDir);
    // When an original disc is the source, conversion reads the world's original records.
    if (command && (!std::strcmp(command, "convert-worlds") || !std::strcmp(command, "convert") || !std::strcmp(command, "convert-list")))
        g_disc.DisableWorldParts();
    if (!g_disc.FOpen(DiscPath(disc), error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!levelPackage.empty()) {
        const auto region = g_disc.Region();
        if (region != DISCREGION::Europe && region != DISCREGION::Usa) {
            std::fprintf(stderr, "level design: unsupported disc region\n");
            return 2;
        }
        if (!level_design::load(levelPackage, region == DISCREGION::Europe ? "Europe" : "USA", looseLevel)) return 2;
    } else if (!levelPreview.empty() && !level_design::load(levelPreview, nullptr)) return 2;
#endif
    if (command && !std::strcmp(command, "list-gadgets")) return sly3::ListGadgets();
    InitLanguageStore();   // (langstore.h: the other regions' languages, imports, mods)
    InitLanguage();   // (region.h: the disc's languages, the PC's language)
    if (command && !std::strcmp(command, "list-languages")) return ListLanguagesCommand();
    if (command && !std::strcmp(command, "dump-world-ids"))
    {
        const int rc = DumpWorldIdsCommand(arg);
        std::fflush(stdout);
        std::fflush(stderr);
        SLY3_LEAVE_TOOL(rc);
    }
    if (command && !std::strcmp(command, "import-ps3-languages"))
    {
        int ImportPs3LanguagesCommand(const std::string&, const std::string&, bool);   // ps3lang.cpp
        const int rc = ImportPs3LanguagesCommand(arg, arg2, limport.fReplace);
        std::fflush(stdout);
        SLY3_LEAVE_TOOL(rc);
    }
    if (command && !std::strcmp(command, "import-languages"))
    {
        // (with --data-dir / --disc on the source; --move-languages: the installation's own files move into the folder)
        if (limport.fMove) limport.dirInstall = cane::utf8(cane::absolutePath(cane::path(DiscPath(disc))));
        const int rc = ImportLanguagesCommand(limport);
        std::fflush(stdout);
        std::fflush(stderr);
        SLY3_LEAVE_TOOL(rc);
    }
    if (std::getenv("SLY2_PS3WORLD")) g_fPs3World = true;  // (exploration: a PS3 world through --load-world)

    if (command && !std::strcmp(command, "list-keys")) return ListKeys();
    if (command && !std::strcmp(command, "convert"))
    {
        // (the installer's converter: every file is written and closed by now; leave without running the static
        // destructors of the 44 worlds the texture export loaded, a Windows player's install failed there after
        // "converted ..." with std::bad_alloc)
        int rc = ConvertCommand(arg);
        // (languages, langstore.h) with --languages-dir: the installation's languages go into the shared folder (the
        // dialog lines, the movies' sound, the text), so every region's installation shares them; the converted
        // folder's manifest points there
        if (rc == 0 && fLanguagesGiven && !languagesDir.empty() && !g_fConvertPs2)
        {
            if (!g_disc.FOpen(arg, error)) { std::fprintf(stderr, "%s\n", error.c_str()); SLY3_LEAVE_TOOL(1); }
            limport.dirOut = languagesDir;
            limport.dirInstall = cane::utf8(cane::absolutePath(cane::path(arg)));
            limport.fMove = true;
            limport.szProgress = "languages";
            rc = ImportLanguagesCommand(limport);
        }
        std::fflush(stdout);
        std::fflush(stderr);
        SLY3_LEAVE_TOOL(rc);
    }
    // --export-textures without --convert: into the installation (or --out DIR); texmod.h
    if (!command && fExportTextures)
    {
        std::string dir = out;
        if (dir.empty())
        {
            const std::filesystem::path data = cane::path(DiscPath(disc));
            if (!std::filesystem::is_directory(data))
            {
                std::fprintf(stderr, "--export-textures: a disc image has no installation folder: give --out DIR\n");
                return 2;
            }
            dir = cane::utf8(data / "Textures");
        }
        return ExportTexturesCommand(dir, sly3::CWORLD);
    }
    if (command && !std::strcmp(command, "convert-list")) return ConvertListCommand();
    if (command && !std::strcmp(command, "world-unpack")) return WorldUnpackCommand(arg, arg2, filter == -2 ? -1 : filter);
    if (command && !std::strcmp(command, "world-check")) return WorldCheckCommand(DiscPath(disc));
    int EditRecordCommand(const std::string&);  // editrec_check.cpp (the map editor's recorder on Sly 3)
    if (command && !std::strcmp(command, "editor-record")) return EditRecordCommand(arg);
    if (command && !std::strcmp(command, "editor")) return EditorMain(eo);
    if (command && !std::strcmp(command, "convert-worlds")) return ConvertWorldsCommand(arg);
    if (command && !std::strcmp(command, "world-reduced")) return WorldReducedCommand(arg);
    int DumpTextCommand(const std::string&);  // textmod.cpp
    if (command && !std::strcmp(command, "dump-text")) return DumpTextCommand(arg);
    int DumpTexturesCommand(const std::string&, const std::string&);  // texmod.cpp
    if (command && !std::strcmp(command, "texture-index")) return TextureIndex(arg);
    if (command && !std::strcmp(command, "dump-textures")) return DumpTexturesCommand(arg, arg2);
    int Ps3HdTexturesCommand(const std::string&, const std::string&, bool);  // ps3hd.cpp
    if (command && !std::strcmp(command, "ps3-hd-textures")) return Ps3HdTexturesCommand(arg, arg2, fPs3HdPng);
    int VtDumpCommand(const char*);  // vtaudit.cpp
    if (command && !std::strcmp(command, "vt-dump")) return VtDumpCommand(arg);
    if (command && !std::strcmp(command, "option-fields")) return OptionFieldsCommand(arg);
    if (command && !std::strcmp(command, "phys-check")) return PhysCheckMain(physArgs);
    if (command && !std::strcmp(command, "actor-check")) { InitClasses(); return ActorCheck(arg, cmRanges, g_ramPath); }
    if (command && !std::strcmp(command, "crv-check"))
    {
        InitClasses();
        return CrvCheck(arg, g_ramPath, go.world);
    }
    if (command && !std::strcmp(command, "cm-check"))
    {
        InitClasses();
        return CmCheck(arg, g_ramPath, cmRanges, fCmFree, fVerbose);
    }
    auto applyDisplayOverrides = [&]() {
        if (dispo.fAspect) g_display.aspect = dispo.aspect;
        if (dispo.internalHeight >= 0) g_display.internalHeight = dispo.internalHeight;
        if (dispo.frameRate >= 30) g_display.frameRate = dispo.frameRate;
        if (dispo.drawDistance > 0) g_display.drawDistance = dispo.drawDistance;
        if (dispo.vsync >= 0) g_display.fVsync = dispo.vsync != 0;
        if (dispo.wideBackgrounds >= 0) g_display.fWideBackgrounds = dispo.wideBackgrounds != 0;
        if (dispo.hqLogo >= 0) g_display.fHqLogo = dispo.hqLogo != 0;
        if (dispo.longShadows >= 0) g_display.fLongShadows = dispo.longShadows != 0;
        if (const char* psz = std::getenv("SLY2N_FASTSHADOWS")) g_display.fFastShadows = std::atoi(psz) != 0;
        if (dispo.fastShadows >= 0) g_display.fFastShadows = dispo.fastShadows != 0;
        if (dispo.upscale >= 0) g_display.fUpscale = dispo.upscale != 0;
        if (dispo.upscalePreset >= 0) g_display.upscalePreset = dispo.upscalePreset;
        if (dispo.upscaleSharpness >= 0) g_display.upscaleSharpness = dispo.upscaleSharpness;
        if (dispo.hudPlacement >= 0) g_display.hudPlacement = dispo.hudPlacement;
        if (dispo.window >= 0 && dispo.window <= 2) g_display.window = DISPWINDOW(dispo.window);
        if (fRendererArg) g_rendererWanted = rendererArg;
        if (dispo.msaa >= 0) g_display.msaaSamples = dispo.msaa > 1 ? dispo.msaa : 0;
    };
    applyDisplayOverrides();
    if (command && !std::strcmp(command, "view-world")) return ViewWorld(vo);
    if (command && !std::strcmp(command, "anim-test")) return AnimTestCommand(arg, argc, argv);  // animtest.cpp
    if (command && !std::strcmp(command, "anim-pose")) return AnimPoseCommand(arg, arg2, argc, argv);  // animref.cpp
    int AiFreeCommand(const char*, const char*, const char*, int, char**);  // animref.cpp
    if (command && !std::strcmp(command, "ai-free")) return AiFreeCommand(arg, arg2, argv[std::size_t(animRefB)], argc, argv);
    if (command && !std::strcmp(command, "anim-run")) return AnimRunCommand(arg, arg2, argv[std::size_t(animRefB)], argc, argv);
    if (command && !std::strcmp(command, "anim-ref")) return AnimRefCommand(arg, arg2, argv[std::size_t(animRefB)], argc, argv);
    if (command && !std::strcmp(command, "parse-splice")) return ParseSpliceCommand(arg, dirMaps, fVerbose);
    if (command && !std::strcmp(command, "eval-splice")) return EvalSpliceCommand(arg, dirMaps, fVerbose, out);
    if (command && !std::strcmp(command, "list-sounds")) return ListSoundsCommand(arg, dirMaps);
    if (command && !std::strcmp(command, "play-music")) return PlayMusicCommand(arg, dirMaps, idSong, tSeconds < 0 ? 30.0 : tSeconds, istem);
    if (command && !std::strcmp(command, "play-sfx")) return PlaySfxCommand(arg, dirMaps, idSong, tSeconds < 0 ? 30.0 : tSeconds);
    if (command && !std::strcmp(command, "play-dialog")) return PlayDialogCommand(arg, dirMaps, idSong, tSeconds < 0 ? 30.0 : tSeconds);
    if (command && !std::strcmp(command, "play-movie")) return PlayMovieCommand(arg, out, tSeconds < 0 ? 1e9 : tSeconds);
    if (command && !std::strcmp(command, "list-movies")) return ListMoviesCommand();
    if (command && !std::strcmp(command, "view-movie")) return ViewMovieCommand(arg, vo.screenshot, vo.tAnim, vo.width, vo.height);
    if (command && !std::strcmp(command, "dump-world")) return DumpWorld(arg, out, fDumpObjects, std::getenv("SLY3_DUMP_GROUPS") != nullptr || fDumpGroups);
    if (command && !std::strcmp(command, "load-world"))
    {
        InitClasses();
        // W: a world record index (0..43; the records come from the boot world), or "boot" (id 93) / "frontend"
        // (id 57), the two worlds keyed in the executable.
        const std::string w = arg;
        FK fk;
        int filterDefault = 0;
        std::string err;
        if (!FResolveWorld(w, fk, filterDefault, err))
        {
            std::fprintf(stderr, "%s\n", err.c_str());
            return err.find("nothing to load") != std::string::npos ? 0 : 2;
        }
        auto psw = std::make_unique<SW>();
        psw->filter = filter != -2 ? filter : filterDefault;
        std::size_t cbRead = 0, cbFile = 0;
        const auto t0 = std::chrono::steady_clock::now();
        const bool fOk = FLoadWorldFile(psw.get(), fk, trace, &cbRead, &cbFile);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::fprintf(stderr,
                     "world %s (id %u, filter %d): %s, read %zu bytes of %zu, %zu objects (%d loaded, %d filtered out, "
                     "%d missions kept, shared (k -1/-2) %d/%d skipped %d, %d proxies, %d size mismatches), %zu groups, %.0f ms\n",
                     w.c_str(), fk.id, psw->filter, fOk ? "loaded" : "FAILED", cbRead, cbFile,
                     psw->aploAll.size(), g_brxstats.cobj, g_brxstats.cskipFilter, g_brxstats.cmission,
                     g_brxstats.cshared1, g_brxstats.cshared2, g_brxstats.cskipShared, g_brxstats.cproxy,
                     g_brxstats.ccbMismatch, psw->awe.size(), ms);
        {
            // (Sly 3 development: the classes read without a checked loader, brx.cpp)
            auto print = [](const char* sz, const std::map<int, int>& mp) {
                if (mp.empty()) return;
                std::fprintf(stderr, "%s:", sz);
                for (auto [cid, c] : mp) std::fprintf(stderr, " %s x%d", StrClassName(cid).c_str(), c);
                std::fprintf(stderr, "\n");
            };
            print("no loader (made, body skipped)", g_brxstats.mpcidcNoLoader);
            print("ALO part only", g_brxstats.mpcidcAloOnly);
            print("rest of the body skipped / misread", g_brxstats.mpcidcSkipped);
            print("read failed", g_brxstats.mpcidcError);
        }
        if (std::getenv("SLY3_CENSUS"))   // (debug: objects made per class, as the reference's tools/sly3/census.py lists a RAM)
        {
            std::map<int, int> mpcidc;
            for (const auto& plo : psw->aploAll) ++mpcidc[plo->Cid()];
            for (auto [cid, c] : mpcidc) std::printf("census 0x%02X %-20s %d\n", cid, StrClassName(cid).c_str(), c);
        }
        {
            std::size_t cframe = 0;
            for (const auto& plo : psw->aploAll) cframe += plo->pframe != nullptr;
            std::fprintf(stderr, "%zu objects with a splice frame\n", cframe);
        }
        if (const char* pszOid = std::getenv("SLY2_OWNER_OF"))
        {
            const OID oid = std::atoi(pszOid);
            for (const auto& plo : psw->aploAll)
                for (LO* pc : plo->aploOwned)
                    if (pc->oid == oid)
                        std::fprintf(stderr, "oid %d (%s) owned by %d (%s), clone %d\n", oid, g_acls[pc->Cid()].name, plo->oid,
                                     g_acls[plo->Cid()].name, plo->iclone);
        }
        if (!dumpXf.empty())
            if (FILE* pf = std::fopen(dumpXf.c_str(), "w")) { DumpXfs(psw.get(), pf); std::fclose(pf); }
        if (fDumpObjects)
        {
            FILE* pf = dumpObjects.empty() ? stdout : std::fopen(dumpObjects.c_str(), "w");
            if (pf)
            {
                DumpObjects(psw.get(), pf);
                if (pf != stdout) std::fclose(pf);
            }
        }
        if (std::getenv("SLY2N_GUARDSURVEY")) SurveyGuards(psw.get(), stdout);   // (PC debug: pcguard.h)
        return fOk ? 0 : 1;
    }
    if (!command)
    {
        // the launcher's start (--data-dir, no --world and no harness): the disc's boot sequence (logo, title,
        // menus) with the user's own cards only
        if (!fWorldGiven && !cane::dataOverride.empty() && go.slyStart.empty() && go.gangStart.empty() && go.frameDump.empty())
        {
            go.world = "boot";
            g_fDevCard = false;
        }
        // the game (default: the Paris hub): the PC options from <user-dir>/Settings.ini
        if (!go.fHeadless)
        {
            std::string message;
            bool allowPacks = !fNoModPackages && !modsDir.empty();
#ifdef SLY_RUNTIME_BEHAVIOR
            allowPacks = allowPacks && !slyforge::ModLoader::privateLibrary() && levelPackage.empty();
#endif
            if (allowPacks) {
                const auto discRegion = g_disc.Region();
                sly3::quality::resources = sly3::quality::Probe(cane::path(modsDir),
                    discRegion == DISCREGION::Europe ? "pal" : discRegion == DISCREGION::Usa ? "usa" : "");
            } else sly3::quality::resources = {};
            FLoadDisplaySettings(cane::userDirectory(), &message);
            std::printf("settings: %s\n", message.c_str());
            ApplyLanguageSetting(g_saveopts.language);   // (region.h: Settings.ini's Language)
            // the debug keys and the debug menu: the launcher's Settings > Advanced > Debug mode (<user-dir>/Debug
            // Mode.ini, which the launcher copies there at each start; not headless, where SLY2N_PCOPT=debugkeys=1)
            void ApplyPcDebugMode();   // pcinput.h
            ApplyPcDebugMode();
        }
        if (seaTest && !g_seaLocale.empty()) {
            const auto code=g_seaLocale=="nb" ? "no" : g_seaLocale;
            const char* const iso[]={"en","fr","it","de","es","nl","pt","da","fi","no","sv","ja","ko","zh"};
            int lang=FLanguageAvailable(LANG_English)?LANG_English:LanguageOfDiscIndex(0);
            for (int i=0;i<CLanguages();++i) {
                const int id=LanguageOfIndex(i);
                const auto* key=id>=0 && id<LANG_Max ? iso[id] : SzLangStoreCode(id);
                if (key && (code==key || g_seaLocale==key)) { lang=id; break; }
            }
            SetLanguage(lang);
            g_nLangChosen=lang;
            std::printf("sea language: package=%s game=%s\n",g_seaLocale.c_str(),SzLanguage(lang));
        }
        StartTextureMods();   // (texmod.h: the replacement textures' folders listed beside the start)
        applyDisplayOverrides();
        {
            void ApplyPcInputEnv();   // pcinput.h (tests: SLY2N_PCOPT)
            ApplyPcInputEnv();
        }
        (void)fGame;
        go.screenshot = vo.screenshot;
        go.camera = vo.camera;
        go.cameraRam = vo.cameraRam;
        go.width = vo.width;
        go.height = vo.height;
        go.loadmaps = vo.loadmaps;
        for (JOYPRESS& press : go.apress) press.frame -= go.vbBase;  // (--press-vblank-base: the reference's vblanks)
        SpeedrunInit();   // (speedrun.h: the launcher's speedrunner mode)
        TrophiesStart();
        const int nExit = RunGame(go);
        TrophiesStop();
        return nExit;
    }
    std::fprintf(stderr,
                 "usage: Sly2-Release [--disc disc.iso | --data-dir dir] --list-keys | --dump-world VA|SECTOR:CB [--out file]\n"
                 "       | --load-world W|boot|frontend [--filter N] [--load-trace map.txt] [--dump-objects [file]]\n"
                 "       | --parse-splice W | --eval-splice W [--maps dir] [-v] | --splice-selftest | --language-selftest DIR | --rumble-selftest | --action-input-selftest | --settings-selftest | --renderer-selftest\n"
                 "       | --list-sounds W | --play-music W [--song ID] [--stem 0|1|2] | --play-sfx W [--song SOUNDID] | --play-dialog W [--song ID]\n"
                 "       | --list-movies | --play-movie ID [--out frames-dir] [--seconds T]   (W: boot, frontend, a world record 2..43, SECTOR:CB)\n"
                 "       | --convert DIR [--no-export-textures] | --export-textures [--out DIR] | --dump-textures DIR W | --texture-index W|all\n");
    return 2;
}

#ifdef __SWITCH__
#undef main
#include "../ape-common/trophies/sly_trophies.h"
#include "../platform/switch/image_install.h"
namespace
{
// Keep the logical disc image and allow a compatible PC conversion in the same game folder.
const CaneSwitch::InstallJob s_install = {
    int(cane::GameId::Sly3),
    "Select a Sly 3 ISO or CHD (USA, Europe v1.00 or Korea).",
    [](const std::string& iso, const std::string& out, const std::vector<std::string>&, const CaneSwitch::InstallProgress& progress) {
        return CaneSwitch::InstallDiscImage(cane::GameId::Sly3, iso, out, progress);
    },
    nullptr, nullptr,
    false,
    true,   // (a CHD or a split .iso read as it is: the image is copied once)
};
bool FInstalled(const std::string& data) { return CaneSwitch::DiscImageInstalled(cane::GameId::Sly3, data); }
}
// Sly 3 in SafeHouse.nro (platform/switch/runtime.h): the launcher starts it with CaneSwitch::RunGame (the first-boot
// installer, then Sly3Main with the installation and the user folder, as the PC launcher starts it). The only global
// symbol of the game's object (cmake/Switch.cmake).
extern "C" const CaneSwitch::Game cane_game_sly3;
const CaneSwitch::Game cane_game_sly3 = {"sly3", "Sly 3: Honor Among Thieves", FInstalled, &s_install, Sly3Main, nullptr, cane::trophies::SetOf};
#endif
