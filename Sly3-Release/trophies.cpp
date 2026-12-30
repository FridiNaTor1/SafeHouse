// The trophies (trophies.h). The conditions are the PS3 version's: it looks at the same values of the same record.
#include "trophies.h"

#ifdef CANE_TROPHIES
#include "../ape-common/trophies/sly_trophies.h"
#include "../platform/platform.h"
#include "../platform/sly3_settings.h"
#include "../platform/touch_page.h"
#include "../platform/touch_panel.h"
#include "debugmenu.h"
#include "display.h"
#include "epmenu3.h"
#include "frontend.h"
#include "game/task3.h"
#include "gauge3.h"
#include "gl.h"
#include "hud.h"
#include "langstore.h"
#include "menu.h"
#include "pcinput.h"
#include "region.h"
#include "savedata.h"
#include "screenrt.h"
#include "shop.h"
#include "skipcut.h"
#include "sound.h"
#include "transition.h"
#include "vr.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace trophies = cane::trophies;

namespace
{
// ---- the conditions
struct COUNTTROPHY { int id; int c; };
constexpr COUNTTROPHY s_acoin[] = {{15, 500}, {27, 1000}, {32, 2500}};        // coins in the purse now
constexpr COUNTTROPHY s_apercent[] = {{29, 50}, {28, 75}, {35, 100}};         // the game's percent, as the save slots show it
struct ITEMTROPHY { int id; int item; };                                      // "powerUps mppukfAcquired <item>"
constexpr ITEMTROPHY s_aitem[] = {{13, 0x08}, {16, 0x1B}, {18, 0x22}, {30, 0x2B}, {31, 0x2E}, {33, 0x18}, {34, 0x0B}};
struct TASKTROPHY { int id; const char* pszTask; };                           // the task is solved (its state 2 or 3)
constexpr TASKTROPHY s_atask[] =
{
    {1, "t0_jbintro_land_beast"}, {2, "t1_recon_tumble_lock"}, {3, "t1_disguise_gate1_complete"}, {4, "t2_recon_complete"},
    {5, "t2_dumptruck_complete"}, {6, "t6_vault_complete"}, {7, "t1_canal_chase_complete"}, {8, "t2_heist_complete"},
    {9, "t3_hangar_defense_chopper"}, {10, "t2_bar_brawl_complete"}, {11, "t4_zombies_complete"},
    {12, "t5_love_lead_milestone_6"}, {14, "t5_treasure_complete"}, {17, "t6_boss_carmelita"},
    {19, "t1_heist_disguise_complete"}, {20, "t1_heist_complete"}, {21, "t3_heist_complete"}, {22, "t3_muggshot_complete"},
    {23, "t4_heist_complete"}, {24, "t5_heist_complete"}, {25, "t5_squid_complete"}, {26, "t6_boss_complete"},
};

int NProgress(const std::vector<std::string>& apath)
{
    const CRef r = RefGetProgress(apath);
    return r.m_tagk == TAGK_S32 ? r.m_n : r.m_tagk == TAGK_Bool ? int(r.m_bool) : r.m_tagk == TAGK_F32 ? int(r.m_g) : 0;
}

trophies::Proof ProofNow()
{
    trophies::Proof proof = 0;
    const int ccoin = NProgress({"loot", "ccoin"});
    for (const COUNTTROPHY& t : s_acoin)
        if (ccoin >= t.c) proof |= trophies::Bit(t.id);
    const int nPercent = NGamePercent3(g_gamesave);
    for (const COUNTTROPHY& t : s_apercent)
        if (nPercent >= t.c) proof |= trophies::Bit(t.id);
    for (const ITEMTROPHY& t : s_aitem)
    {
        // (an item that the running job hands out: the job's task says whether it has)
        const int nLent = NJobLentPowerup3(t.item);
        if (nLent >= 0 ? nLent > 0 : NProgress({"powerUps", "mppukfAcquired", std::to_string(t.item)}) != 0) proof |= trophies::Bit(t.id);
    }
    for (const TASKTROPHY& t : s_atask)
        if (NProgress({t.pszTask, "state"}) >= 2) proof |= trophies::Bit(t.id);
    return proof;
}

// ---- the message
GLuint s_tex = 0;
unsigned s_serial = 0;

GLuint TexNew(const uint8_t* rgba, int width, int height)
{
    if (const cane::draw::Packets* pk = PpacketsTex())
    {
        cane::draw::TextureDesc d;
        d.width = uint32_t(width), d.height = uint32_t(height), d.storage = 0, d.pixels = rgba;
        const GLuint tex = pk->createTexture(d);
        pk->generateMipmaps(tex);
        return tex;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
}

// Not over films, scenes, conversations, menus, minigame screens and world changes: it waits for them.
bool FMayShow(SW* psw)
{
    return psw && g_transition.wipes == WIPES_Idle && !g_transition.fPending && !FTitleShown() && !FTitleWorld() && !FEpMenu3Active() &&
        !g_fMoviePlaying && !FMoviesQueued() && !FCutsceneActive() && !FMenuShown() && !FShopShown() && !FGadgetMenuShown() &&
        !FJobHelpShown() && !FNoticeShown3() && !FDebugMenuOpen() && CBigScreenObjsShown(psw) == 0 && !FDialogPlaying(-1);
}
}  // namespace

void TrophiesStart()
{
    trophies::Host host;
    host.game = host.component = "sly3";
    host.userDir = cane::userDirectory();
    host.language = StrIsoLanguageText;
    cane::settings::Sly3Settings settings;
    cane::settings::loadSly3(host.userDir, settings);
    host.messages = settings.trophyMessages != 0;
    trophies::Start(host);
}

void TrophiesStop() { trophies::Stop(); }
void TrophiesChanged() { trophies::Changed(); }
void TrophiesSaveLoaded() { trophies::SaveLoaded(); }

void UpdateTrophies(SW* psw)
{
    // (the title's world has no game's record until a new game starts in it; an unloaded or changing world: later)
    if (!psw || FTitleShown() || FTitleWorld()) return;
    static double s_t = 0.0;
    const double t = glfwGetTime();
    const float dt = float(std::clamp(t - s_t, 0.0, 0.1));
    s_t = t;
    trophies::Frame(dt, ProofNow);
}

void DrawTrophyMessage(SW* psw, int width, int height)
{
    if (!trophies::MessageWaiting())
    {
        GlDeleteTexture(s_tex);
        s_tex = 0;
        KeepHudBoxes(false);
        return;
    }
    KeepHudBoxes(true);
    static double s_t = 0.0;
    const double t = glfwGetTime();
    const float dt = float(std::clamp(t - s_t, 0.0, 0.1));
    s_t = t;
    // the canvas (640 x 448 of the original's picture) in pixels, the HUD box's right side and the line's place in it:
    // under the counters at the top right
    const float dxPixel = 640.0f / (float(width) * g_display.uiScale.x), dyPixel = 448.0f / (float(height) * g_display.uiScale.y);
    const float y = 104.0f;
    float xRight = 640.0f + DxHudPlacement() - 14.0f;
    // (touch: left of the on-screen R1 and R2, .32 of the picture's height from its right side; touch_panel.h)
    if (cane::touchpanel::Active(FTouchPadActive()))
        xRight = std::min(xRight, ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f - 154.0f);
    const float dyLine = 64.0f / 720.0f * 448.0f;
    const float dxMax = std::min(320.0f, xRight - 198.0f);   // (right of the health gauge)
    const bool fMayShow = FMayShow(psw) && !FHudBoxIn(glm::vec2(xRight - dxMax, y), glm::vec2(xRight, y + dyLine));
    const trophies::Line* pline = trophies::Message(dt, int(std::lround(448.0f / dyPixel)), int(dxMax / dxPixel), fMayShow);
    if (!pline) return;
    if (!s_tex || s_serial != pline->serial)
    {
        GlDeleteTexture(s_tex);
        s_tex = TexNew(pline->rgba, pline->width, pline->height);
        s_serial = pline->serial;
    }
    const float w = float(pline->width) * dxPixel, h = float(pline->height) * dyPixel;
    const float x = xRight - w + pline->slide * w;
    g_hud.Begin();
    // (the picture's first row is its top: v runs down)
    g_hud.DrawTexQuad(s_tex, x, y, x + w, y + h, 0.0f, 1.0f, 1.0f, 0.0f, glm::vec4(128.0f, 128.0f, 128.0f, 128.0f * pline->alpha), 0.999f);
    g_hud.Flush(width, height);
}

// ---- the page (its keys and its look after the menus' Remap page, remappage.h)
namespace
{
GLuint s_texPage = 0;
unsigned s_serialPage = 0;

// a pixel of the picture (from its left top) on the canvas (640 x 448, display.h uiScale / uiOffset), and back
struct CANVASMAP
{
    glm::vec2 k, o;
    CANVASMAP(int width, int height)
        : k(640.0f / (float(width) * g_display.uiScale.x), 448.0f / (float(height) * g_display.uiScale.y)),
          o((1.0f - (1.0f + g_display.uiOffset.x) / g_display.uiScale.x) * 320.0f, (1.0f - (1.0f - g_display.uiOffset.y) / g_display.uiScale.y) * 224.0f)
    {
    }
    glm::vec2 Canvas(float x, float y) const { return glm::vec2(x, y) * k + o; }
    glm::vec2 Pixel(float x, float y) const { return (glm::vec2(x, y) - o) / k; }
};
int s_widthPage = 0, s_heightPage = 0;   // (the picture the page was drawn into)
}  // namespace

bool FTrophiesOn() { return trophies::Started(); }
bool FTrophyPageOpen() { return trophies::page::IsOpen(); }
void OpenTrophyPage()
{
    trophies::page::Open();
    ClearJoySteps();
}
void CloseTrophyPage() { trophies::page::Close(); }

void UpdateTrophyPage()
{
    static double s_t = 0.0;
    const double t = glfwGetTime();
    const float dt = float(std::clamp(t - s_t, 0.0, 0.1));
    s_t = t;
    trophies::page::Input in;
    // (the wheel comes as up / down, the right mouse button as the menus' back button: pcinput.h FPcMenuMode)
    in.move = NStepUpDown();
    if (GrfbtnTakePressed(0x4)) in.move = -6;   // (L1 / R1: a page)
    if (GrfbtnTakePressed(0x8)) in.move = 6;
    in.close = GrfbtnTakePressed(BtnMenuBack() | 0x820) != 0;   // (Triangle, Circle, Start)
    if (float xc = 0.0f, yc = 0.0f; s_heightPage > 0 && FMenuCursor(&xc, &yc))
    {
        SetMenuMouseTarget();
        const glm::vec2 p = CANVASMAP(s_widthPage, s_heightPage).Pixel(xc, yc);
        in.pointer = true;
        in.x = p.x, in.y = p.y;
        in.moved = FMenuCursorMoved();
        in.clicked = FMenuClick();
        in.held = FMenuHeld();
    }
    // (the finger on a phone: the picture's place in the window is centred, display.h)
    const DISPLAY& d = g_display;
    if (const auto finger = cane::touch::TakePageFinger(d.presentWidth + 2 * d.presentX, d.presentHeight + 2 * d.presentY); finger.any && s_heightPage > 0)
    {
        in.pointer = true;
        in.x = (finger.x - float(d.presentX)) * float(s_widthPage) / float(std::max(1, d.presentWidth));
        in.y = (finger.y - float(d.presentY)) * float(s_heightPage) / float(std::max(1, d.presentHeight));
        in.moved = finger.moved, in.held = finger.held, in.clicked = finger.clicked;
    }
    const trophies::page::Did did = trophies::page::Update(dt, in);
    GrfbtnTakePressed(0xFFFF);   // (nothing else reaches the menu under the page)
    if (did == trophies::page::Did::Moved) PsndStartSound(0x35);
    if (did == trophies::page::Did::Closed)
    {
        PsndStartSound(0x37);
        ClearJoySteps();
    }
}

void DrawTrophyPage(int width, int height)
{
    const FONTBRX* pfont = PfontHud();
    const trophies::page::Drawing* pdrawing = FTrophyPageOpen() && pfont ? trophies::page::Draw(width, height, FTouchPadActive()) : nullptr;
    s_widthPage = width, s_heightPage = height;
    if (!pdrawing)
    {
        if (s_texPage) GlDeleteTexture(s_texPage);
        s_texPage = 0;
        return;
    }
    if (!s_texPage || s_serialPage != pdrawing->serial)
    {
        if (s_texPage) GlDeleteTexture(s_texPage);
        s_texPage = TexNew(pdrawing->rgba, pdrawing->width, pdrawing->height);
        s_serialPage = pdrawing->serial;
    }
    const CANVASMAP map(width, height);
    float z = 16760000.0f;   // (over the HUD, as the Remap page)
    g_hud.Begin();
    const trophies::page::Quad* psign = nullptr;
    for (const trophies::page::Quad& q : pdrawing->quads)
    {
        if (q.sign)
        {
            psign = &q;
            continue;
        }
        const glm::vec2 p0 = map.Canvas(q.x0, q.y0), p1 = map.Canvas(q.x1, q.y1);
        constexpr float K = 128.0f / 255.0f;
        // (the picture's first row is its top: v runs down)
        g_hud.DrawTexQuad(s_texPage, p0.x, p0.y, p1.x, p1.y, q.u0, q.v1, q.u1, q.v0,
                          glm::vec4(q.c[0] * K, q.c[1] * K, q.c[2] * K, q.c[3] * K), z / 16777216.0f);
        z += 2.0f;   // (of equal depths the first one stays, hud.cpp)
    }
    g_hud.Flush(width, height);
    if (!psign) return;
    // the back button as the menus show it, for the device in use
    const glm::vec2 p0 = map.Canvas(psign->x0, psign->y0);
    const float dy = map.Canvas(psign->x1, psign->y1).y - p0.y;
    g_hud.Begin();
    const float y = (p0.y - 0.2f * dy - 224.0f) * 15.0f / 14.0f;
    g_hud.DrawTextBox(*pfont, PfontHudIcons(), SzMenuBackGlyph(), p0.x - 320.0f, y, 1.25f * dy, 1.0f, 1.0f, 0.0f, 0.0f, 0,
                      0, glm::vec4(64.0f, 64.0f, 64.0f, 0.0f), glm::vec4(1.0f), glm::vec4(0.0f), z + 100.0f, false);
    g_hud.Flush(width, height);
}
#else
void TrophiesStart() {}
void TrophiesStop() {}
void TrophiesChanged() {}
void TrophiesSaveLoaded() {}
void UpdateTrophies(SW*) {}
void DrawTrophyMessage(SW*, int, int) {}
bool FTrophiesOn() { return false; }
bool FTrophyPageOpen() { return false; }
void OpenTrophyPage() {}
void CloseTrophyPage() {}
void UpdateTrophyPage() {}
void DrawTrophyPage(int, int) {}
#endif
