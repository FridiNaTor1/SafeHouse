// Sly2-Release: Sly 2: Band of Thieves as a native PC port (see PLAN.md).
// Development commands for now; the game loop comes with milestone M2/M3.

#include "coop.h"
#include "../platform/gpu_choice.h"
#include "mapstates.h"
#include "speedrun.h"
#include "trophies.h"
#include "cutscene.h"
#include "editor_newworld.h"
#include "renderer.h"
#include "editor.h"
#include "renderer_choice_test.h"
#if defined(__ANDROID__)
#include "android/android_app.h"
#endif
#include "audio.h"
#include "../platform/audio_devices.h"
#include "rumble.h"
#include "actioninput.h"
#include "bis.h"
#include "display.h"
#include "brx.h"
#include "cls.h"
#include "disc.h"
#include "convert.h"
#include "langstore.h"
#include "wavfile.h"
#include "flacfile.h"
#include "worldparts.h"
#include "texmod.h"
#include "region.h"
#include "readtrace.h"
#include "sw.h"
#include "game.h"
#include "scene.h"
#include "view.h"
#include "moviegl.h"
#include "fmv.h"
#include "sound.h"
#include "splicecheck.h"
#include "splicedump.h"
#include "modnotice.h"
#include "animtest.h"
#include "../platform/platform.h"
#include "../platform/save_profile.h"
#include "../platform/safe_paths.h"
#include "../platform/sly2_settings.h"

#include <exception>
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
// The game's data (disc.h): --disc PATH (a converted installation folder or, the developer option, a disc image),
// else the data directory (the launcher's --data-dir: the converted installation; an old disc-image install's
// disc.iso is still opened when it has no manifest, and the game says to re-install).
std::string DiscPath(const std::string& explicitDisc)
{
    if (!explicitDisc.empty()) return explicitDisc;
    const std::filesystem::path dir = cane::dataDirectory();
    if (!std::filesystem::is_regular_file(dir / "extraction_manifest.json") && std::filesystem::is_regular_file(dir / "disc.iso"))
    {
        std::fprintf(stderr, "Sly 2 is installed as a disc image (an older SafeHouse): install it again from the launcher "
                             "to convert it. Playing from the image for now.\n");
        return cane::utf8(dir / "disc.iso");
    }
    return cane::utf8(dir);
}

int ListKeys()
{
    for (const auto& [va, fk] : g_disc.ElfKeys())
        std::printf("0x%06X id %5u sector 0x%06X cb 0x%08X\n", va, fk.id, fk.isector, fk.cb);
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

int DumpWorld(const FK& fk, const std::string& out)
{
    std::vector<uint8_t> ab = g_disc.ReadWorld(fk);
    std::printf("world id %u: %zu bytes decompressed\n", fk.id, ab.size());
    if (!out.empty())
    {
        std::ofstream(cane::path(out), std::ios::binary).write(reinterpret_cast<const char*>(ab.data()), std::streamsize(ab.size()));
        std::printf("written to %s\n", out.c_str());
    }
    CBinaryInputStream bis;
    bis.OpenBuffer(std::move(ab));
    const int cgroup = bis.S16Read();
    for (int i = 0; i < cgroup; ++i)
    {
        char name[64];
        bis.ReadBytes(name, sizeof(name));
        const int32_t a = bis.S32Read(), b = bis.S32Read(), c = bis.S32Read(), d = bis.S32Read(), cinst = bis.S32Read();
        std::printf("group %3d %-40.64s %d %d %d %d instances %d\n", i, name, a, b, c, d, cinst);
    }
    return 0;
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
    std::fprintf(pf, "# cid class oid parent-oid group name\n");
    for (int cid = 0; cid < CID_Max; ++cid)
        for (const LO* plo : psw->mpcidaplo[cid])
        {
            // (world files carry no object names: objects are known by oid; the class name is printed)
            const std::string name = "-";
            std::fprintf(pf, "0x%02X %s %d %d %d %s", cid, g_acls[cid].name, plo->oid,
                         plo->paloParent ? plo->paloParent->oid : -1, plo->igrp, name.c_str());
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


#ifdef __SWITCH__
// (the Switch: SafeHouse.nro runs this one as the PC launcher would, cane_game_sly2 at the end of this file)
#include "../platform/switch/runtime.h"
#define main Sly2Main
#endif
#ifdef __WIIU__
// (the Wii U: platform/wiiu/wiiu_runtime.cpp's main starts this one with the SD card's folders)
#define main Sly2Main
#endif

#include "gl.h"
#include "../platform/gl_context.h"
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
    if (!g_gl.FInit(1280, 720, fVisible, "Sly2-Release", error))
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
    const int cShaderErrors = g_cShaderErrors;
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

// The tool commands leave through std::_Exit (no static destructors after the converter's 44 worlds). iOS runs them in
// the app's own process (platform/ios/ios_app.h), where that would end the app: there they return from main.
#if defined(CANE_IOS)
#define SLY2_LEAVE_TOOL(rc) return (rc)
#else
#define SLY2_LEAVE_TOOL(rc) std::_Exit(rc)
#endif

#include "modguests.h"
static std::vector<std::string> s_aguestArg;   // --guest (modguests.h)

int main(int argc, char** argv)
{
    cane::crash::install("Sly2-Release");
    // (disc.h: an installed level that cannot be read back, from wherever it is read (the boot, a transition, the
    // loader's thread): the "install again" error and exit code 3, not a crash report; anything else to the crash
    // report's own terminate handler)
    static std::terminate_handler s_pfnTerminate = nullptr;
    s_pfnTerminate = std::set_terminate([] {
        if (const std::exception_ptr pe = std::current_exception())
            try { std::rethrow_exception(pe); }
            catch (const DAMAGEDINSTALL& e) { FailDamagedInstall(e.what()); }
            catch (...) {}
        if (s_pfnTerminate) s_pfnTerminate();
        std::abort();
    });
    void DisableWindowGhosting();   // (wincrash.cpp: Windows, no "Not Responding" ghost over a stall)
    DisableWindowGhosting();
    // (vr.h Check: the launcher's "Play in VR" check, launcher/vr_probe.h: an OpenXR runtime with a headset; no window)
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--vr-check")) return vr::Check();
    SetRendererRelaunch(argc, argv);   // (renderer.h: a Vulkan error in the first seconds restarts on OpenGL)
    // the mods' audio tools (audiomod.cpp: --make-music, --make-vpk, --make-vag, --export-wav): no game data needed
    {
        int AudioToolMain(int, char**);
        if (const int rc = AudioToolMain(argc, argv); rc >= 0) return rc;
    }
    std::string dumpXf;
    GAMEOPTS go;
    bool fGame = false;
    bool fExportTextures = false;   // (--export-textures: without --convert, the export command)
    bool fWorldGiven = false;   // (no --world with the launcher's --data-dir: the game as released, from the boot)
    std::string disc, out, trace, dumpObjects, dirMaps = "build/loadmaps";
    bool fVerbose = false;
    int idSong = -1, istem = 1;
    double tSeconds = -1.0;  // (unset: 30 s for the sound commands, the whole movie)
    std::string modsDir, texturePack, languagesDir;
    bool fModsGiven = false, fLanguagesGiven = false;
    std::vector<std::string> adirModPackage;   // --mod-package DIR (repeatable): loaded last (platform/mod_package.h)
    bool fNoModPackages = false;               // --no-mod-packages: not the mods folder's Packages/
    LANGIMPORT limport;
    const char* command = nullptr;
    const char* arg = nullptr;
    int filter = -2;
    bool fDumpObjects = false;
    std::string dumpSplice;   // (--load-world W --dump-splice DIR: splicedump.h)
    bool fPs3HdPng = false;
    const char* arg2 = nullptr;
    int animRefB = 0;
    VIEWOPTS vo;
    EDITOROPTS eo;   // --editor W (editor.h: the map editor's 3D view, desktop builds)
    std::string cmRanges = "2DDED0+6A0,2DFBC0+2240,FB1580+1100,FB37E0+80,140C9F0+600,1486000+3400";
    bool fCmFree = false;
    struct { bool fAspect = false; DISPASPECT aspect = DISPASPECT_Fit; int internalHeight = -1, frameRate = -1, vsync = -1, window = -1, wideBackgrounds = -1, hqLogo = -1, longShadows = -1, fastShadows = -1, hudPlacement = -1, msaa = -1, upscale = -1, upscalePreset = -1, upscaleSharpness = -1; float drawDistance = -1; } dispo;
    std::vector<std::string> rest, physArgs;
    RENDERER rendererArg = RENDERER::Auto;
    bool fRendererArg = false;
    // (vr.h) SLY2N_VR=1 as --vr; Android: a headset's runtime is tried always (none: the game as on a phone). Only
    // where an OpenXR runtime is installed (2026-11-24): on a phone the loader's probe printed five errors into the
    // log, which the launcher then showed as the reason of an unrelated failure.
#if defined(__ANDROID__)
    vr::Request(cane::android::openXrRuntimeInstalled());
#endif
    // (SLY2N_VR=0: no VR, also on Android: the flat game on a headset, device tests)
    if (const char* sz = std::getenv("SLY2N_VR"); sz) vr::Request(std::atoi(sz) != 0);
    for (int i = 1; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--disc") && i + 1 < argc) disc = argv[++i];
        else if (!std::strcmp(argv[i], "--mods") && i + 1 < argc) { modsDir = argv[++i]; fModsGiven = true; }
        else if (!std::strcmp(argv[i], "--mod-package") && i + 1 < argc) adirModPackage.emplace_back(argv[++i]);
        else if (!std::strcmp(argv[i], "--no-mod-packages")) fNoModPackages = true;
        else if (!std::strcmp(argv[i], "--texture-pack") && i + 1 < argc) texturePack = argv[++i];
        // (texmod.h: the texture cache's folder, else the user's cache folder; its commands)
        else if (!std::strcmp(argv[i], "--cache-dir") && i + 1 < argc) cane::cacheOverride = cane::absolutePath(cane::path(argv[++i]));
        else if (!std::strcmp(argv[i], "--clear-texture-cache")) command = "clear-texture-cache";
        else if (!std::strcmp(argv[i], "--build-texture-cache")) command = "build-texture-cache";
        else if (!std::strcmp(argv[i], "--texcache-selftest") && i + 1 < argc) { command = "texcache-selftest"; arg = argv[++i]; }
        // the launcher's runtime contract: --data-dir <installations/sly2> --user-dir <profile>/sly2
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
        else if (!std::strcmp(argv[i], "--hud-placement") && i + 1 < argc)   // (display.h hudPlacement: 4:3 | 16:9 | 16:10 | match, or 0..3)
        {
            const std::string v = argv[++i];
            dispo.hudPlacement = v == "16:9" ? 1 : v == "16:10" ? 2 : v == "match" || v == "Match Screen" ? 3 : v == "4:3" ? 0 : std::clamp(std::atoi(v.c_str()), 0, 3);
        }
        else if (!std::strcmp(argv[i], "--window-mode") && i + 1 < argc) dispo.window = std::atoi(argv[++i]);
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
        else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc)   // (renderer.h: auto, vulkan, opengl)
        {
            if (!FParseRenderer(argv[++i], &rendererArg)) { std::fprintf(stderr, "bad --renderer (auto, vulkan, opengl)\n"); return 2; }
            fRendererArg = true;
        }
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!std::strcmp(argv[i], "--list-keys")) command = "list-keys";
        else if (!std::strcmp(argv[i], "--vt-dump") && i + 1 < argc) { command = "vt-dump"; arg = argv[++i]; }  // (vtaudit.cpp)
        else if (!std::strcmp(argv[i], "--maps") && i + 1 < argc) dirMaps = argv[++i];
        else if (!std::strcmp(argv[i], "-v")) fVerbose = true;
        else if (!std::strcmp(argv[i], "--blends") || !std::strcmp(argv[i], "--ai") || !std::strcmp(argv[i], "--ai-carry")) {}  // (anim-ref)
        else if (!std::strcmp(argv[i], "--splice-selftest")) command = "splice-selftest";
        else if (!std::strcmp(argv[i], "--action-input-selftest")) command = "action-input-selftest";
        else if (!std::strcmp(argv[i], "--paths-selftest")) command = "paths-selftest";   // (platform/safe_paths.h)
        else if (!std::strcmp(argv[i], "--settings-selftest")) command = "settings-selftest";
        else if (!std::strcmp(argv[i], "--renderer-selftest")) command = "renderer-selftest";
        else if (!std::strcmp(argv[i], "--gl-selftest")) command = "gl-selftest";
        else if (!std::strcmp(argv[i], "--rumble-selftest")) command = "rumble-selftest";
        else if (!std::strcmp(argv[i], "--audio-selftest")) { command = "audio-selftest"; if (i + 1 < argc && argv[i + 1][0] != '-') arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--list-audio-devices")) command = "list-audio-devices";
        else if (!std::strcmp(argv[i], "--parse-splice") && i + 1 < argc) { command = "parse-splice"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--eval-splice") && i + 1 < argc) { command = "eval-splice"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--dump-world") && i + 1 < argc) { command = "dump-world"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--load-world") && i + 1 < argc) { command = "load-world"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--load-trace") && i + 1 < argc) trace = argv[++i];
        else if (!std::strcmp(argv[i], "--dump-splice") && i + 1 < argc) dumpSplice = argv[++i];
        else if (!std::strcmp(argv[i], "--splice-names-check") && i + 1 < argc) { command = "splice-names-check"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--splice-compile") && i + 1 < argc) { command = "splice-compile"; arg = argv[++i]; }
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
        else if (!std::strcmp(argv[i], "--headless")) { go.fHeadless = true; fGame = true; }
        else if (!std::strcmp(argv[i], "--vr")) vr::Request(true);   // (vr.h: a headset through OpenXR, if there is one)
        else if (!std::strcmp(argv[i], "--fixed-dt")) go.fFixedDt = true;
        else if (!std::strcmp(argv[i], "--save") && i + 1 < argc) go.save = argv[++i];
        else if (!std::strcmp(argv[i], "--print-progress") && i + 1 < argc) { go.aprintProgress.push_back(argv[++i]); fGame = true; }
        else if (!std::strcmp(argv[i], "--frame-dump") && i + 1 < argc) { go.frameDump = argv[++i]; fGame = true; }
        else if (!std::strcmp(argv[i], "--guest") && i + 1 < argc) { s_aguestArg.push_back(argv[++i]); fGame = true; }   // (modguests.h)
        else if (!std::strcmp(argv[i], "--start-pos") && i + 1 < argc)
        {
            // X,Y,Z[,H]: Sly put there a second into the game (heading H in radians; the map editor's "play from here"),
            // through the teleport the debug tools use (sly.cpp SLY2N_TELEPORT)
            float a[4] = {0, 0, 0, 0};
            const int c = std::sscanf(argv[++i], "%f,%f,%f,%f", &a[0], &a[1], &a[2], &a[3]);
            if (c >= 3)
            {
                char sz[128];
                std::snprintf(sz, sizeof(sz), "%.2f %.2f %.2f@t1,%.4f", a[0], a[1], a[2], a[3]);
                setenv("SLY2N_TELEPORT", sz, 1);
                extern bool g_fEditorStartPos;   // (transition.cpp: Sly, not the safe house, at the first world's start)
                g_fEditorStartPos = true;
                extern bool g_fEditorStartTeleport;   // (sly.cpp: the teleport ends a scripted state the start left him in)
                g_fEditorStartTeleport = true;
            }
        }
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
        else if (!std::strcmp(argv[i], "--editor") && i + 1 < argc) {
            command = "editor";
            const std::string w = argv[++i];
            if (!w.empty() && w.find_first_not_of("0123456789") == std::string::npos) eo.record = std::atoi(w.c_str());
            else eo.world = w;   // (a world by its name: the editor looks it up)
        }
        else if (!std::strcmp(argv[i], "--editor-project") && i + 1 < argc) eo.project = argv[++i];
        else if (!std::strcmp(argv[i], "--editor-do") && i + 1 < argc) eo.script = argv[++i];
        else if (!std::strcmp(argv[i], "--editor-hidden")) eo.fHidden = true;
        else if (!std::strcmp(argv[i], "--editor-language") && i + 1 < argc) eo.language = argv[++i];
        else if (!std::strcmp(argv[i], "--editor-size") && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &eo.width, &eo.height);
        else if (!std::strcmp(argv[i], "--view-world") && i + 1 < argc) { command = "view-world"; vo.iworld = std::atoi(argv[++i]); }
        else if (!std::strcmp(argv[i], "--screenshot") && i + 1 < argc) vo.screenshot = argv[++i];
        else if (!std::strcmp(argv[i], "--camera") && i + 1 < argc) vo.camera = argv[++i];
        else if (!std::strcmp(argv[i], "--camera-ram") && i + 1 < argc) vo.cameraRam = argv[++i];
        else if (!std::strcmp(argv[i], "--loadmaps") && i + 1 < argc) vo.loadmaps = argv[++i];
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
        // (mapstates.h: a world's map states; the game in one; what is in the world at the run's end)
        else if (!std::strcmp(argv[i], "--list-map-states") && i + 1 < argc) { command = "list-map-states"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--map-states-survey")) command = "map-states-survey";
        else if (!std::strcmp(argv[i], "--map-states-selftest")) command = "map-states-selftest";
        else if (!std::strcmp(argv[i], "--map-state") && i + 1 < argc) SetMapStateRequest(argv[++i]);
        else if (!std::strcmp(argv[i], "--dump-presence") && i + 1 < argc) SetPresenceDump(argv[++i]);
        // (cutscene.h: the map editor's cutscene trace, play from the playhead, play session recording)
        else if (cut::FCutsceneArg(argc, argv, i)) fGame = true;
        // (editor_newworld.h: a new world in a project)
        else if (!std::strcmp(argv[i], "--new-world") && i + 1 < argc) { command = "new-world"; g_newworldopts.project = argv[++i]; }
        else if (!std::strcmp(argv[i], "--nw-name") && i + 1 < argc) g_newworldopts.name = argv[++i];
        else if (!std::strcmp(argv[i], "--nw-template") && i + 1 < argc) g_newworldopts.templateRecord = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--nw-keep-level")) g_newworldopts.keepLevel = true;
        else if (!std::strcmp(argv[i], "--nw-spawn") && i + 1 < argc) g_newworldopts.spawn = argv[++i];
        else if (!std::strcmp(argv[i], "--nw-entry") && i + 1 < argc) g_newworldopts.entry = argv[++i];
        else if (!std::strcmp(argv[i], "--nw-return") && i + 1 < argc) g_newworldopts.ret = argv[++i];
        else if (!std::strcmp(argv[i], "--ps2-formats")) g_fConvertPs2 = true;
        else if (!std::strcmp(argv[i], "--languages") && i + 1 < argc)
        {
            for (std::string names = argv[++i]; !names.empty();)
            {
                const std::size_t comma = names.find(',');
                const std::string name = names.substr(0, comma);
                if (LanguageOfConvertName(name) < 0)
                {
                    std::fprintf(stderr, "--languages: no language \"%s\" (English, French, Italian, German, Spanish, Dutch, "
                                         "Portuguese, Danish, Finnish, Norwegian, Swedish)\n", name.c_str());
                    return 2;
                }
                g_alangConvert.push_back(LanguageOfConvertName(name));
                names = comma == std::string::npos ? std::string() : names.substr(comma + 1);
            }
        }
        else if (!std::strcmp(argv[i], "--flac")) g_nConvertFlac = 1;
        else if (!std::strcmp(argv[i], "--no-flac")) g_nConvertFlac = 0;
        else if (!std::strcmp(argv[i], "--export-textures")) { g_fConvertTextures = true; fExportTextures = true; }
        else if (!std::strcmp(argv[i], "--no-export-textures")) g_fConvertTextures = false;
        else if (!std::strcmp(argv[i], "--dump-text") && i + 1 < argc) { command = "dump-text"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--dump-port-text") && i + 1 < argc) { command = "dump-port-text"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--decode-audio") && i + 2 < argc) { command = "decode-audio"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--encode-flac") && i + 1 < argc) { command = "encode-flac"; arg = argv[++i]; }
        // (languages, langstore.h) the shared languages folder; importing a disc's / an installation's languages into it
        else if (!std::strcmp(argv[i], "--languages-dir") && i + 1 < argc) { languagesDir = argv[++i]; fLanguagesGiven = true; }
        else if (!std::strcmp(argv[i], "--import-languages") && i + 1 < argc) { command = "import-languages"; limport.dirOut = argv[++i]; }
        else if (!std::strcmp(argv[i], "--move-languages")) limport.fMove = true;
        else if (!std::strcmp(argv[i], "--replace-languages")) limport.fReplace = true;
        else if (!std::strcmp(argv[i], "--only-language") && i + 1 < argc) limport.alangOnly.emplace_back(argv[++i]);
        else if (!std::strcmp(argv[i], "--list-languages")) command = "list-languages";
        else if (!std::strcmp(argv[i], "--language-line") && i + 2 < argc) { command = "language-line"; arg = argv[++i]; arg2 = argv[++i]; }
        else if (!std::strcmp(argv[i], "--language-selftest")) command = "language-selftest";
        else if (!std::strcmp(argv[i], "--check-language") && i + 1 < argc) { command = "check-language"; arg = argv[++i]; }
        else if (!std::strcmp(argv[i], "--import-ps3-languages") && i + 2 < argc) { command = "import-ps3-languages"; arg = argv[++i]; arg2 = argv[++i]; }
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
    if (filter != -2) g_nFilterCur = filter;  // (--test-load)
    cane::configureRuntime(rest);
    if (command && !std::strcmp(command, "test-load")) return TestLoad(arg, arg2, fVerbose);
    if (command && !std::strcmp(command, "splice-selftest")) return SpliceSelfTestCommand();
    if (command && !std::strcmp(command, "map-states-selftest")) return MapStatesSelfTest();
    if (command && !std::strcmp(command, "splice-names-check")) return SpliceNamesCheck(arg);
    if (command && !std::strcmp(command, "splice-compile")) return SpliceCompileCommand(arg);
    // (worldparts.h: a world's parts packed into one file: no game data needed)
    if (command && !std::strcmp(command, "world-pack")) return WorldPackCommand(arg, arg2);
    if (command && !std::strcmp(command, "action-input-selftest")) return sly2actions::SelfTest();
    if (command && !std::strcmp(command, "paths-selftest"))
    {
        // the file helpers (platform/safe_paths.h), then the short names' mapping (worldparts.h RelCanonical)
        int failed = cane::paths::pathsSelfTest();
        const std::pair<const char*, const char*> acase[] = {
            {"Worlds/1 The Black Chateau/Paris/World/227 jt/Objects.bin", "Worlds/1-Paris/World/227 jt/Objects.bin"},
            {"Worlds/1-Paris/World/227 jt/Objects.bin", "Worlds/1-Paris/World/227 jt/Objects.bin"},
            {"Worlds/6 He Who Tames the Iron Horse/Canada Train Station/World/218 c_train_ext_kidnap_bearcubs/Scripts.splice",
             "Worlds/6-Canada Train Station/World/218 c_train_ext_kidnap_b/Scripts.splice"},
            {"Worlds/0 A Shadow From The Past/Cairo Museum/World/001 explode_whack_flash_small/Graphics.bin",
             "Worlds/0-Cairo Museum/World/001 explode_whack_flash_/Graphics.bin"},
            {"Worlds/8 Anatomy for Disaster/Engine Room (Bentley)/Engine Room (Bentley).world.json",
             "Worlds/8-Engine Room (Bentley)/Engine Room (Bentley).world.json"},
            {"Worlds/0 A Shadow From The Past/Cairo Museum/Sounds/Sound 019-12.wav", "Worlds/0-Cairo Museum/Sounds/Sound 019-12.wav"},
            {"Worlds/Front End/World/003 a name longer than twenty/Objects.bin", "Worlds/Front End/World/003 a name longer than t/Objects.bin"},
            {"Worlds/Front End/Front End.world.json", "Worlds/Front End/Front End.world.json"},
            {"Music/18 The Jungle.wav", "Music/18 The Jungle.wav"},
            {"Dialog/English/Rajan's Palace/1586.wav", "Dialog/English/Rajan's Palace/1586.wav"},
            {"Worlds/7 Menace in the North, Eh_/Jean Bison Battle/Ambience.wav", "Worlds/7-Jean Bison Battle/Ambience.wav"},
        };
        for (const auto& [in, want] : acase)
        {
            const std::string got = RelCanonical(in);
            if (got != want || RelCanonical(got) != got)
            {
                std::printf("paths-selftest: FAILED RelCanonical(\"%s\") = \"%s\", wanted \"%s\"\n", in, got.c_str(), want);
                failed = 1;
            }
        }
        if (SzGroupFolder(1, "explode_whack_flash_small") != "World/001 explode_whack_flash_")
        {
            std::printf("paths-selftest: FAILED SzGroupFolder: %s\n", SzGroupFolder(1, "explode_whack_flash_small").c_str());
            failed = 1;
        }
        std::printf("paths-selftest: short names %s\n", failed ? "FAILED" : "passed");
        return failed;
    }
    if (command && !std::strcmp(command, "settings-selftest")) { int SettingsSelfTest(); return SettingsSelfTest(); }   // (settings_test.cpp)
    // (platform/renderer_choice.h: Auto / Vulkan / OpenGL, the fallback's start marker; no GPU needed)
    if (command && !std::strcmp(command, "renderer-selftest"))
        return cane::renderer::selfTest([](const char* sz) { RENDERER r; return FParseRenderer(sz, &r) ? int(r) : -1; });
    if (command && !std::strcmp(command, "rumble-selftest")) return RumbleSelfTestCommand();
    if (!command) cane::prepareSeriesSaveProfile(cane::GameId::Sly2, 0x5408, 0x6808);
    if (command && !std::strcmp(command, "gl-selftest"))   // (no disc; --renderer as for play)
    {
        if (fRendererArg) g_rendererWanted = rendererArg;
        return GlSelfTestCommand(out);
    }
    if (command && !std::strcmp(command, "language-selftest")) return LanguageSelfTest();
    // (the launcher's Translate page plays a FLAC or 24-bit voice line through this: IN (.wav / .flac) as a 16-bit WAV)
    if (command && !std::strcmp(command, "decode-audio"))
    {
        int rate = 0, cch = 0;
        std::vector<int16_t> asample;
        std::string err;
        WAVINFO info;
        const bool fOk = FLoadFlac(arg, rate, cch, asample, &err) || (FLoadWav(arg, info, asample, &err) && (rate = info.rate, cch = info.cch, true));
        if (!fOk || cch <= 0) { std::fprintf(stderr, "decode-audio: %s: %s\n", arg, err.c_str()); return 1; }
        return FWriteWavFile(arg2, AbWav(rate, cch, asample.data(), asample.size() / std::size_t(cch))) ? 0 : 1;
    }
    // (the Translate page's package export: WAV dubs as FLAC, lossless and about half the size) LIST: lines "IN<tab>OUT";
    // "progress N M" after each, "encode-flac: IN: why" for one that failed (the others go on); 1 when any failed
    if (command && !std::strcmp(command, "encode-flac"))
    {
        std::ifstream in(cane::path(arg), std::ios::binary);
        if (!in) { std::fprintf(stderr, "encode-flac: cannot read %s\n", arg); return 1; }
        std::vector<std::pair<std::string, std::string>> ajob;
        for (std::string line; std::getline(in, line);)
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const std::size_t tab = line.find('\t');
            if (tab != std::string::npos) ajob.emplace_back(line.substr(0, tab), line.substr(tab + 1));
        }
        int cfail = 0;
        for (std::size_t i = 0; i < ajob.size(); ++i)
        {
            WAVINFO info;
            std::vector<int16_t> asample;
            std::string err;
            std::vector<uint8_t> ab;
            if (FLoadWav(ajob[i].first, info, asample, &err) && info.cch > 0)
                ab = AbFlac(info.rate, info.cch, asample.data(), asample.size() / std::size_t(info.cch), &err);
            if (ab.empty() || !FWriteWavFile(ajob[i].second, ab))
            {
                std::printf("encode-flac: %s: %s\n", ajob[i].first.c_str(), err.empty() ? "cannot write" : err.c_str());
                ++cfail;
            }
            std::printf("progress %zu %zu\n", i + 1, ajob.size());
            std::fflush(stdout);
        }
        return cfail ? 1 : 0;
    }
    if (command && !std::strcmp(command, "dump-port-text")) { int DumpPortTextCommand(const std::string&); return DumpPortTextCommand(arg); }   // (textmod.cpp; no disc)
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
    // the mod packages: <mods>/Packages/* (platform/mod_package.h) and --mod-package DIR / SLY2_MOD_PACKAGE (the editor's play test)
    if (const char* sz = std::getenv("SLY2_MOD_PACKAGE"); sz && *sz) adirModPackage.emplace_back(sz);
    g_disc.SetModPackages(!fNoModPackages, adirModPackage);
    SetTexturePackDirectory(texturePack);
    if (command && !std::strcmp(command, "texcache-selftest")) return TextureCacheSelfTest(arg);
    if (command && !std::strcmp(command, "clear-texture-cache")) return ClearTextureCacheCommand();
    if (command && !std::strcmp(command, "build-texture-cache")) return BuildTextureCacheCommand();
    // the shared languages folder (langstore.h): --languages-dir DIR, SLY2_LANGUAGES, else sly2-languages beside a
    // converted installation (the launcher's installations/sly2, installations/sly2-europe, ...); none for a disc image
    if (!fLanguagesGiven)
    {
        if (const char* sz = std::getenv("SLY2_LANGUAGES")) languagesDir = sz;
        else if (std::error_code ec; std::filesystem::is_directory(cane::path(DiscPath(disc)), ec))
        {
            // (the folder the installation's languages went to, installation.json "languages_dir"; else beside it)
            const auto dir = cane::absolutePath(cane::path(DiscPath(disc)));
            languagesDir = cane::utf8(dir.parent_path() / "sly2-languages");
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
    g_disc.SetLanguagesDirectory(languagesDir);
    if (!g_disc.FOpen(DiscPath(disc), error)) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    for (const std::string& a : s_aguestArg)
        if (!FAddGuestArg(a)) std::fprintf(stderr, "--guest %s: FROM:OBJECT@X,Y,Z[,HEADING][:PATROL]\n", a.c_str());
    InitLanguageStore();   // (langstore.h: the other regions' languages, imports, mods)
    InitLanguage();   // (region.h: the disc's languages, the PC's language)
    if (command && !std::strcmp(command, "list-languages")) return ListLanguagesCommand();
    if (command && !std::strcmp(command, "language-line")) return LanguageLineCommand(arg, std::atoi(arg2));
    if (command && !std::strcmp(command, "check-language")) return CheckLanguageCommand(arg);
    if (command && !std::strcmp(command, "import-ps3-languages"))
    {
        int ImportPs3LanguagesCommand(const std::string&, const std::string&, bool);   // ps3lang.cpp
        const int rc = ImportPs3LanguagesCommand(arg, arg2, limport.fReplace);
        std::fflush(stdout);
        SLY2_LEAVE_TOOL(rc);
    }
    if (command && !std::strcmp(command, "import-languages"))
    {
        // (with --data-dir / --disc on the source; --move-languages: the installation's own files move into the folder)
        if (limport.fMove) limport.dirInstall = cane::utf8(cane::absolutePath(cane::path(DiscPath(disc))));
        const int rc = ImportLanguagesCommand(limport);
        std::fflush(stdout);
        std::fflush(stderr);
        SLY2_LEAVE_TOOL(rc);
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
            if (!g_disc.FOpen(arg, error)) { std::fprintf(stderr, "%s\n", error.c_str()); SLY2_LEAVE_TOOL(1); }
            limport.dirOut = languagesDir;
            limport.dirInstall = cane::utf8(cane::absolutePath(cane::path(arg)));
            limport.fMove = true;
            limport.szProgress = "languages";
            rc = ImportLanguagesCommand(limport);
        }
        std::fflush(stdout);
        std::fflush(stderr);
        SLY2_LEAVE_TOOL(rc);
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
        return ExportTexturesCommand(dir);
    }
    if (command && !std::strcmp(command, "convert-list")) return ConvertListCommand();
    if (command && !std::strcmp(command, "world-unpack")) return WorldUnpackCommand(arg, arg2, filter == -2 ? -1 : filter);
    if (command && !std::strcmp(command, "world-check")) return WorldCheckCommand(DiscPath(disc));
    int DumpTextCommand(const std::string&);  // textmod.cpp
    if (command && !std::strcmp(command, "dump-text")) return DumpTextCommand(arg);
    int DumpTexturesCommand(const std::string&, const std::string&);  // texmod.cpp
    if (command && !std::strcmp(command, "dump-textures")) return DumpTexturesCommand(arg, arg2);
    int Ps3HdTexturesCommand(const std::string&, const std::string&, bool);  // ps3hd.cpp
    if (command && !std::strcmp(command, "ps3-hd-textures")) return Ps3HdTexturesCommand(arg, arg2, fPs3HdPng);
    int VtDumpCommand(const char*);  // vtaudit.cpp
    if (command && !std::strcmp(command, "vt-dump")) return VtDumpCommand(arg);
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
        if (dispo.hudPlacement >= 0) g_display.hudPlacement = dispo.hudPlacement;
        if (dispo.upscale >= 0) g_display.fUpscale = dispo.upscale != 0;
        if (dispo.upscalePreset >= 0) g_display.upscalePreset = dispo.upscalePreset;
        if (dispo.upscaleSharpness >= 0) g_display.upscaleSharpness = dispo.upscaleSharpness;
        if (dispo.window >= 0 && dispo.window <= 2) g_display.window = DISPWINDOW(dispo.window);
        if (fRendererArg) g_rendererWanted = rendererArg;
        if (dispo.msaa >= 0) g_display.msaaSamples = dispo.msaa > 1 ? dispo.msaa : 0;
        // (tests: SLY2N_OUTLINE=N, Outline Thickness N % in a headless run, which reads no Settings.ini)
        if (const char* psz = std::getenv("SLY2N_OUTLINE"))
            g_display.outlineThickness = std::clamp(std::atoi(psz), cane::settings::kOutlineThicknessMin, cane::settings::kOutlineThicknessMax);
    };
    applyDisplayOverrides();
    if (command && !std::strcmp(command, "view-world")) return ViewWorld(vo);
    if (command && !std::strcmp(command, "editor")) return EditorMain(eo);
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
    if (command && !std::strcmp(command, "dump-world"))
    {
        // VA of a key in the executable (0x2A37E8), or SECTOR:CB
        FK fk;
        if (arg[0] == 'w')  // ("wN": the world record N, as --load-world N)
        {
            InitClasses();
            int filterDefault = 0;
            std::string err;
            if (!FResolveWorld(arg + 1, fk, filterDefault, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 2; }
        }
        else if (const char* colon = std::strchr(arg, ':'))
        {
            fk.isector = static_cast<uint32_t>(std::strtoul(arg, nullptr, 0));
            fk.cb = static_cast<uint32_t>(std::strtoul(colon + 1, nullptr, 0));
        }
        else fk = FkFromRecord(g_disc.PbElf(static_cast<uint32_t>(std::strtoul(arg, nullptr, 0)), 0x40));
        return DumpWorld(fk, out);
    }
    if (command && !std::strcmp(command, "list-map-states")) return ListMapStatesCommand(arg, out);
    if (command && !std::strcmp(command, "new-world")) return NewWorldCommand();
    if (command && !std::strcmp(command, "map-states-survey")) return MapStatesSurveyCommand(out);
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
        std::map<int, std::string> mpSpliceText;
        if (!dumpSplice.empty()) InstallSpliceDumpReader(&mpSpliceText);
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
            std::size_t cframe = 0;
            for (const auto& plo : psw->aploAll) cframe += plo->pframe != nullptr;
            std::fprintf(stderr, "%zu objects with a splice frame\n", cframe);
            if (const int c = CModNoticesPosted()) std::fprintf(stderr, "mod notices: %d\n", c);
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
        if (!dumpSplice.empty() && fOk) return DumpSplice(psw.get(), mpSpliceText, dumpSplice);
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
        coop::Startup(cane::userDirectory());   // (co-op, coop.h: the remembered choice, the test switches)
        // the game (default: the Paris hub): the PC options from <user-dir>/Settings.ini
        if (!go.fHeadless)
        {
            std::string message;
            FLoadDisplaySettings(cane::userDirectory(), &message);
            std::printf("settings: %s\n", message.c_str());
            ApplyLanguageSetting(g_saveopts.language);   // (region.h: Settings.ini's Language)
            ApplyVoiceLanguageSetting(g_saveopts.voiceLanguage);   // (Voices: "" the same as the text)
            // the debug keys and the debug menu: the launcher's Settings > Advanced > Debug mode (<user-dir>/Debug
            // Mode.ini, which the launcher copies there at each start; not headless, where SLY2N_PCOPT=debugkeys=1)
            void ApplyPcDebugMode();   // pcinput.h
            ApplyPcDebugMode();
        }
        // (tests: SLY2N_ACTIONPROFILE=1: a headless run reads <user-dir>/Saves/advanced_controls.json too, e.g. the Remap
        // page's shots with the advanced bindings)
        else if (std::getenv("SLY2N_ACTIONPROFILE")) sly2actions::Load(cane::userDirectory());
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
        // (disc.h: an installed level that cannot be read back. Caught here as well as by the terminate handler: on
        // Windows an uncaught C++ exception goes to the unhandled-exception filter (exit 0x20474343), not std::terminate)
        SpeedrunInit();   // (speedrun.h: the launcher's speedrunner mode)
        TrophiesStart();
        try
        {
            const int nExit = RunGame(go);
            TrophiesStop();
            return nExit;
        }
        catch (const DAMAGEDINSTALL& e)
        {
            FailDamagedInstall(e.what());
        }
    }
    std::fprintf(stderr,
                 "usage: Sly2-Release [--disc disc.iso | --data-dir dir] --list-keys | --dump-world VA|SECTOR:CB [--out file]\n"
                 "       | --load-world W|boot|frontend [--filter N] [--load-trace map.txt] [--dump-objects [file]] [--dump-splice DIR]\n"
                 "       | --parse-splice W | --eval-splice W [--maps dir] [-v] | --splice-selftest | --splice-names-check DATA-DIR | --splice-compile FILE | --rumble-selftest | --action-input-selftest | --settings-selftest | --renderer-selftest\n"
                 "       | --list-sounds W | --play-music W [--song ID] [--stem 0|1|2] | --play-sfx W [--song SOUNDID] | --play-dialog W [--song ID]\n"
                 "       | --list-movies | --play-movie ID [--out frames-dir] [--seconds T]   (W: boot, frontend, a world record 2..43, SECTOR:CB)\n"
                 "       | --convert DIR [--no-export-textures] | --export-textures [--out DIR] | --dump-textures DIR W\n"
                 "       | --dump-text DIR | --dump-port-text DIR | --check-language NAME | --language-selftest\n");
    return 2;
}

#ifdef __SWITCH__
#undef main
#include "convert.h"
#include "../ape-common/trophies/sly_trophies.h"
#include "../platform/games.h"
#include "../platform/switch/installer.h"
#include <sys/stat.h>
namespace
{
bool FInstalled(const std::string& data)
{
    struct stat st{};
    return stat((data + "/extraction_manifest.json").c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
// The installer's job (platform/switch/installer.h): --convert --ps2-formats --whole-worlds (convert.cpp:
// the audio and movies as on the disc, no texture dump) with the languages chosen, from the image as it is (a CHD or a
// split .iso too: the European disc's 4.6 GB fit no FAT32 file). Reading the worlds is the first fifth of the bar.
const CaneSwitch::InstallJob s_install = {
    int(cane::GameId::Sly2),
    "Select a Sly 2: Band of Thieves ISO or CHD (USA, Europe, Japan or Korea).",
    [](const std::string& iso, const std::string& out, const std::vector<std::string>& languages, const CaneSwitch::InstallProgress& progress) {
        return CaneConvertDisc(iso, out, languages, [&progress](std::size_t done, std::size_t total, const char* stage, const char* file) {
            const std::string s = stage ? stage : "";
            float fraction = total ? float(done) / float(total) : 0.0f;
            if (s == "Reading the worlds") fraction *= 0.2f;
            else if (s == "Indexing files") fraction = 0.2f;
            else if (s == "Checking duplicate files") fraction = 0.2f + 0.08f * fraction;
            else if (s == "Converting the files") fraction = 0.28f + 0.71f * fraction;
            else if (s == "Writing the manifest") fraction = 0.99f;
            else fraction = 0.0f;
            if (s == "Checking duplicate files" || s == "Converting the files")
            {
                const std::string bytes = std::to_string(done >> 20) + " / " + std::to_string(total >> 20) + " MiB";
                return progress(fraction, s, file && *file ? bytes + "  " + file : bytes);
            }
            return progress(fraction, s, file ? file : "");
        });
    },
    nullptr, nullptr,
    true,   // (the conversion loaded every world: the game starts in a fresh process)
    true,
    // Whole worlds and one language use about 2.33 GB on 32 KiB clusters (Europe v2.01).
    // Allow headroom for SD allocation and the extra dialogue files per language.
    [](const std::string& bootFile, std::size_t languages) -> uint64_t {
        if (bootFile != "SCES_525.29") return 0;
        return (2240ull + uint64_t(languages ? languages : 11) * 224ull) << 20;
    },
    // The European discs' 11 languages, the console's first
    [](const std::string& iso, std::size_t* preferred) {
        std::vector<CaneSwitch::InstallLanguage> alang;
        for (const CaneLanguage& lang : CaneDiscLanguages(iso, preferred)) alang.push_back({lang.id, lang.name});
        return alang;
    },
};
}
// Sly 2 in SafeHouse.nro (platform/switch/runtime.h): the launcher starts it with CaneSwitch::RunGame (the first-boot
// installer, then Sly2Main with the installation and the user folder, as the PC launcher starts it). The only global
// symbol of the game's object (cmake/Switch.cmake).
extern "C" const CaneSwitch::Game cane_game_sly2;
const CaneSwitch::Game cane_game_sly2 = {"sly2", "Sly 2: Band of Thieves", FInstalled, &s_install, Sly2Main, nullptr, cane::trophies::SetOf};
#endif
