// See shop.h. Reference: the decomp's func_001DC260.c / func_001DBD10.cpp / func_001DBBE0.c / func_001DBBA0.c /
// func_001DBEF0.c / func_001DC4B0.c / func_001DA858.c / func_001DC790.c / func_001DC820.c / func_001DC890.cpp /
// func_001DC9C0.c / func_001DCA30.c / func_001DCAB0.c / func_001DAE58.c / func_001DAEA8.c / func_00161798.c /
// func_001617E0.cpp, m_1DAC58_p3.cpp's 0x1DB870 / 0x1DAF38, m_1D93D8.cpp's 0x1DA950 / 0x1DA7D0 (Sly2-Reference).

#include "screen3.h"
#include "challenge3.h"
#include "menu.h"
#include "game/task3.h"
#include <functional>
#include <unordered_map>
#include "game/items3.h"
#include "shop.h"
#include "game/sly3.h"
#include "actioninput.h"
#include "region.h"
#include "mod_test_world.h"
#include "sound.h"
#include "ai.h"

#include "clock.h"
#include "cls.h"
#include "disc.h"
#include "frontend.h"
#include "hud.h"
#include "joy.h"
#include "ref.h"
#include "savedata.h"
#include "screenrt.h"
#include "splayer.h"
#include "sw.h"
#include "task.h"
#include "transition.h"
#include "update.h"
#include "actor.h"
#include "gadget.h"
#include "modgadget.h"
#if SLY_LEGACY_GADGETS
#include "legacy_gadget_icon.h"
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/panel_draw.h"
#include "gadget_attachment.h"
#endif
#include "textmod.h"
#include "promptglyph.h"
#include "pcinput.h"
#include "po.h"
#include "worldaccess.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

void GrantPowerup3(int id);   // game/task3.cpp, orig3 0x21F5D0

namespace
{
int32_t NElf(uint32_t va) { return int32_t(g_disc.U32Elf(va)); }  // (an address comes back as the USA one: disc.h)
int NRef(const CRef& r) { return r.m_tagk == TAGK_S32 ? r.m_n : r.m_tagk == TAGK_F32 ? int(r.m_g) : r.m_tagk == TAGK_Bool ? int(r.m_bool) : 0; }

// the items: Sly 3's table 0x343098 (67 of 0x3C bytes, game/items3.h) through Sly 2's ids (Sly 2's 0x2BCD00 had 0x2B
// of 0x20: +4 the kind 7 / 8 / 9, +8 the cost, +0x10 the episode, +0x14 the name, +0x18 the description)
int ItemKind(int i) { return sly3::Kind2FromChr3(sly3::Item3(sly3::Item3FromItem2(i)).chr); }
int ItemCost(int i) { return sly3::Item3(sly3::Item3FromItem2(i)).price; }
int ItemEpisode(int i) { return sly3::Item3(sly3::Item3FromItem2(i)).episode; }
int ItemName(int i) { return sly3::Item3(sly3::Item3FromItem2(i)).name; }
int ItemDesc(int i) { return sly3::Item3(sly3::Item3FromItem2(i)).desc; }
// the loot (0x2C3288: 0x40 of 0xC bytes): +0 its value, +4 its name
int LootValue(int i) { return NElf(S3VA(0x2C3288) + 0xC * uint32_t(i)); }
int LootName(int i) { return NElf(S3VA(0x2C3288) + 0xC * uint32_t(i) + 4); }

// (orig3 0x220080 / 0x2202A0: Sly 3's rows D_0034939C, their spacing D_00349398, their slots D_00349370)
int CRowShop() { const int n = int(g_disc.U32Elf(0x34939C)); return n > 0 ? n : 6; }   // orig D_002C35B4
float DyRowShop() { const uint32_t u = g_disc.U32Elf(0x349398); float g; std::memcpy(&g, &u, 4); return g; }   // D_002C35B0

// orig 0x00161798 / 0x001617E0: the coins (orig3: 0x1852E0, the same C in the Sly 3 decomp)
int CCoins() { return NRef(RefGetProgress({"loot", "ccoin"})); }
void SetCoins(int n) { CRef r; r.SetS32(std::clamp(n, 0, 999999)); FSetProgress({"loot", "ccoin"}, r); }   // (0x185328's limits)
// orig 0x001DAE58 / 0x001DAEA8 / 0x001DAF38: an item open, owned, bought
bool FItemOwned(int i) { return NRef(RefGetProgress({"powerUps", "mppukfAcquired", std::to_string(sly3::Item3FromItem2(i))})) != 0; }
// orig3 0x21F350: open when its episode (+0x14) is before the progress's episode (taken here as "episodeBest"); in
// that episode once its task (+0x18) is done (below); the
// attack levels 2 / 3 (0x2A.. 0x31) need the level before, Shadow Power 2 (0x22) Shadow Power 1 (0x20)
bool FItemOpen(int i)
{
    const int id3 = sly3::Item3FromItem2(i);
    const sly3::ITEM3 it = sly3::Item3(id3);
    if (it.episode == -1) return false;
    switch (id3)
    {
    case 0x2A: case 0x2B: case 0x2D: case 0x2E: case 0x30: case 0x31:
        if (!FItemOwned(sly3::Item2FromItem3(id3 - 1))) return false;
        break;
    case 0x22:
        if (!FItemOwned(sly3::Item2FromItem3(0x20))) return false;
        break;
    default: break;
    }
    const int cur = NRef(RefGetProgress({"episodeBest"}));
    if (it.episode != cur) return it.episode < cur;
    // orig3 0x25EBC0 / 0x25EB00: in its own episode, once the task its (episode, +0x18) pair names (D_00349BD8: 3 / 14
    // t1_intro, 3 / 15 t1_chalktalk2, 4 / 14 t2_intro, 4 / 15 t2_chalktalk_2, ... 8 / 14 t6_intro) has its progress
    // "<name> state" at 2 or more
    static const struct { int ep, page; const char* sz; } s_a[] = {
        {3, 14, "t1_intro"}, {3, 15, "t1_chalktalk2"}, {4, 14, "t2_intro"}, {4, 15, "t2_chalktalk_2"},
        {5, 14, "t3_intro"}, {5, 15, "t3_chalktalk_2"}, {6, 14, "t4_intro"}, {6, 15, "t4_chalktalk_3"},
        {7, 14, "t5_intro"}, {7, 15, "t5_chalktalk_2"}, {8, 14, "t6_intro"}};
    for (const auto& e : s_a)
        if (e.ep == it.episode && e.page == it.page) return NRef(RefGetProgress({e.sz, "state"})) >= 2;
    return false;
}
int CLoot(int i) { return NRef(RefGetProgress({"loot", "mplootkc", std::to_string(i)})); }

// orig 0x003DA150
struct SHOP
{
    SW* psw = nullptr;
    LO* plo = nullptr;          // +0x24 (Sly 3's 0x429; Sly 2's 0x378)
    int dir = -1;               // +0x28 the stick's direction (vt slot 14: 0x1DC4B0)
    float tDir = 0;             // +0x2C
    int msg = -1;               // +0x30 (0 a question, 1 a message)
    float tMsg = -10.0f;        // +0x34
    int idMsg = -1;             // +0x38
    int page = -1;              // +0x40
    float tPage = 0;            // +0x44
    int c = 0;                  // +0x48
    struct ENT { int id = -1; int idIcon = -1; } aent[0x40];   // +0x4C
    int isel = -1;              // +0x24C
    int first = 0;              // +0x250
    int itemBuy = -1, itemSell = -1;   // +0x254 / +0x258
    int idPrompt = -1, idUp = -1, idDown = -1;   // +0x25C / +0x260 / +0x264 (0x213DB0's handles)
};
SHOP s_shop;

// orig 0x001DA950: the message (0 a question until answered, -1 none, else for 5 seconds) (orig3: 0x21ED28, the same C in the Sly 3 decomp)
void SetShopMsg(int n, int id)
{
    s_shop.idMsg = id;
    s_shop.msg = n;
    if (n == 0)
    {
        s_shop.tMsg = FLT_MAX;
        PsndStartSound(0x29);  // (0x1FBB90 + 0x1FB2F8)
    }
    else if (n == -1) s_shop.tMsg = -10.0f;
    else
    {
        s_shop.tMsg = g_clock.tReal + 5.0f;
        PsndStartSound(0x36);
    }
}

int IRowEnd() { return s_shop.first + CRowShop(); }   // orig 0x001DBBA0 (D_003DA570 0) (orig3: 0x220080, the same C in the Sly 3 decomp)

// orig 0x001DBBE0
void SelectShopRow(int i)
{
    SHOP& p = s_shop;
    if (p.c == 0)
    {
        p.first = 0;
        p.isel = -1;
        p.itemBuy = p.itemSell = -1;
        return;
    }
    i = std::clamp(i, 0, p.c - 1);
    p.isel = i;
    p.first = std::clamp(p.first, std::max(i - CRowShop() + 1, 0), i);
    p.itemBuy = p.itemSell = p.aent[i].id;
}

// orig 0x001DBD10
void BuildShopList()
{
    SHOP& p = s_shop;
    for (int j = 0; j < p.c; ++j) p.aent[j].id = -1;
    p.c = 0;
    if (p.page == 0)
    {
        // (Sly 3: every priced item of its table, in its order, by the Sly 2-side id)
        for (int i3 = 0; i3 < sly3::C_ITEM && p.c < 0x40; ++i3)
        {
            const int i = sly3::Item2FromItem3(i3);
            if (sly3::Item3(i3).price > 0 && FItemOpen(i) && !FItemOwned(i)) p.aent[p.c++].id = i;
        }
    }
    else if (p.page == 1)
    {
        for (int i = 0; i < 0x40 && p.c < 0x40; ++i)
            if (CLoot(i) != 0) p.aent[p.c++].id = i;
    }
    SelectShopRow(p.isel);
}

// orig 0x001DBEF0: the page's look (the arrows, the rows, the selection, the prompt)
void UpdateShopLook()
{
    SHOP& p = s_shop;
    if (!p.plo || NScreenObjState(p.plo) != 2) return;
    const int end = IRowEnd();
    // (orig3 0x2202A0: Sly 3's parts; Sly 2's 0x4DA / 0x4A1, 0x455, 0x456..0x458, 0x437, 0x4DD / 0x4A4, 0x43B / 0x439)
    SelectScreenObjPartHandle(p.plo, p.first > 0 ? (p.page == 0 ? 0x567 : 0x52E) : -1, &p.idUp);
    for (int i = p.first; i < end && i < 0x40; ++i)
    {
        SHOP::ENT& e = p.aent[i];
        const int k = NElf(0x349370 + 4 * uint32_t(i - p.first));
        if (p.page == 0)
        {
            if (e.id != -1)
            {
                switch (ItemKind(e.id))
                {
                case 7: e.idIcon = 0x4E3; break;   // (Sly 3's character 0x18 Sly)
                case 8: e.idIcon = 0x4E4; break;   // (0x19 Bentley)
                case 9: e.idIcon = 0x4E5; break;   // (0x1A Murray)
                default: break;
                }
                SelectScreenObjPartAt(p.plo, 0x4E2, k);
                SelectScreenObjPartAt(p.plo, e.idIcon, k);
            }
            else
            {
                ResetScreenObjPartAt(p.plo, 0x4E2, k);
                ResetScreenObjPartAt(p.plo, e.idIcon, k);
                e.idIcon = -1;
            }
        }
        else if (p.page == 1)
        {
            if (e.id != -1) SelectScreenObjPartAt(p.plo, 0x4E2, k);
            else ResetScreenObjPartAt(p.plo, 0x4E2, k);
        }
    }
    if (p.isel >= 0)
    {
        SelectScreenObjPart(p.plo, 0x4C4);
        SetScreenObjPartMatrix(p.plo, 0x4C4, {1, 0, 0, 1, 0, DyRowShop() * float(p.isel - p.first)});
    }
    else ResetScreenObjPart(p.plo, 0x4C4);
    SelectScreenObjPartHandle(p.plo, end < p.c ? (p.page == 0 ? 0x56A : 0x531) : -1, &p.idDown);
    SelectScreenObjPartHandle(p.plo, p.msg != -1 ? 0x4C8 : 0x4C6, &p.idPrompt);
}

// orig 0x001DC4B0 (vt slot 14: a direction of the stick)
void SetShopDir(int n)
{
    SHOP& p = s_shop;
    if (n == p.dir) return;
    p.dir = n;
    p.tDir = g_clock.tReal;
    switch (n)
    {
    case 0: case 4: break;   // (Sly 3: no loot page to switch to, orig3 0x220730)
    case 1: case 2: case 3:
        if (p.isel > 0)
        {
            SelectShopRow(p.isel - 1);
            PsndStartSound(0x35);
        }
        else PsndStartSound(0x36);
        break;
    case 5: case 6: case 7:
        if (p.isel < p.c - 1)
        {
            SelectShopRow(p.isel + 1);
            PsndStartSound(0x35);
        }
        else PsndStartSound(0x36);
        break;
    default: break;
    }
}

// orig 0x001DA858: the stick's direction (eight, from 0.8 out; released under 0.5); the d-pad as the stick (orig3: 0x21EC30, the same C in the Sly 3 decomp)
void UpdateShopStick()
{
    float x = g_joy.xLeft, y = g_joy.yLeft;
    const uint32_t grf = GrfbtnHeld();
    if (grf & 0x1000) y = 1;
    if (grf & 0x4000) y = -1;
    if (grf & 0x8000) x = -1;
    if (grf & 0x2000) x = 1;
    const float g = std::sqrt(x * x + y * y);
    if (s_shop.dir == -1)
    {
        if (g > 0.8f) SetShopDir(int(std::atan2(y, x) * 1.2732395f + 8.5f) % 8);
    }
    else if (g < 0.5f) SetShopDir(-1);
}
}  // namespace

// orig 0x0019F0A8. orig3 0x1C0130: every player (class 0x33 = Sly 2's 0x34, at most 16) gets vt slot 118 (Sly 2's 104):
// 0x1546B8 sends its vt slot 3 the splice event 0x1D (Sly 3's number of Sly 2's 0x1A, as the task broadcasts' 0x1A ->
// 0x1D), then empties (item 0, 0x1548E8(i, 0)) each of its three gadget slots whose power-up is not owned (0x21F410).
// Bentley's 0x1405D8 also sets his +0x4B0, his jump's boost limit (+0x190), to 3 with power-up 11 (Hover Pack), else 1:
// jump.cpp asks FPowerupOwned instead. 0x21F410's mission branch (a power-up the current job lends): FPowerupOwned.
void NotifyPlayersPowerups(SW* psw)
{
    if (!psw) return;
    std::vector<LO*> aplo = AploOfClass(psw, S3CID(0x34));
    if (aplo.size() > 16) aplo.resize(16);
    for (LO* plo : aplo)
    {
        HandleLoSpliceEvent(plo, 0x1D, false, 0, nullptr);
        if (ACTOR* pa = PactorFromLo(plo)) RevalidateActorAbilitySlots(pa);
    }
}

void InitShop(SW* psw)
{
    s_shop = SHOP{};
    s_shop.psw = psw;
    s_shop.plo = psw ? PloFindSwObjectByOid(psw, 0x429) : nullptr;   // (Sly 3's 1065; Sly 2's 0x378, as 0x375.. -> 0x426..)
    // Sly 3's screens ask their own script strings (screen3.cpp): orig3 0x2209E8.. (1218..1248) = Sly 2's 0x435..0x453
    static const bool s_fReg = [] {
        auto reg = [](int id3, int id2) { SetScriptString3(id3, [id2] { return StrShopScript(id2); }); };
        for (int i = 0; i < 6; ++i)
        {
            reg(1225 + i, 0x43C + i);   // the rows' names
            reg(1231 + i, 0x442 + i);   // their costs
            reg(1237 + i, 0x448 + i);   // the loot's names
            reg(1243 + i, 0x44E + i);   // their values
        }
        reg(1219, 0x436);
        reg(1218, 0x435);
        return true;
    }();
    (void)s_fReg;
    if (psw && std::getenv("SLY2N_ITEMPRINT"))
    {
        const CRef r = RefGetProgress({"t1_intro", "state"});
        std::printf("shop: episodeBest %d, t1_intro state tag %d value %d\n", NRef(RefGetProgress({"episodeBest"})),
                    int(r.m_tagk), NRef(r));
    }
    if (psw && std::getenv("SLY2N_ITEMPRINT"))   // debug: the powerup table (Sly 3's 0x343098)
        for (int i3 = 0; i3 < sly3::C_ITEM; ++i3)
            if (const int i = sly3::Item2FromItem3(i3); i >= 0)
            std::printf("item %2d (Sly 3 %2d) kind %d cost %4d power %2d episode %2d use %2d %s: %s\n", i, i3, ItemKind(i),
                        ItemCost(i), sly3::Item3(i3).cost, ItemEpisode(i), sly3::Item3(i3).use,
                        ItemName(i) > 0 ? StrLocalized(psw, ItemName(i)).c_str() : "-", ItemDesc(i) > 0 ? StrLocalized(psw, ItemDesc(i)).c_str() : "-");
}

bool FShopShown() { return s_shop.page != -1; }

void SetShopPage(int s)
{
    SHOP& p = s_shop;
    if (!p.plo) s = -1;
    if (s == p.page) return;
    if (std::getenv("SLY2N_GADGETPRINT")) std::printf("shop: page %d -> %d (screen %p)\n", p.page, s, static_cast<void*>(p.plo));
    if (p.page == -1)
    {
        SetClockFactor(&g_clock, 0, 0.0f);   // (0x14D1D0: the game paused; vt slot 10: in the HUD's list)
        SetScreenObjState(p.plo, 1);
    }
    const int old = p.page;
    p.page = s;
    p.tPage = g_clock.tReal;
    switch (s)
    {
    case -1:
        if (p.plo)
        {
            HideScreenObj(p.plo);
            if (NScreenObjState(p.plo) > 0) SetScreenObjTimers(p.plo, 1);
        }
        SetClockFactor(&g_clock, 0, 1.0f);
        p.idPrompt = p.idUp = p.idDown = -1;
        break;
    case 0:
    case 1:
        // (orig3 0x220590: Sly 3's ThiefNet has the one page, its parts 0x561 / 0x562 / 0x563; Sly 2's 0x4D4.. / 0x49B..)
        if (s == 0) SetScreenObjParts(p.plo, 0x561, 0x562, 0x563);
        else SetScreenObjParts(p.plo, 0x49B, 0x49C, 0x49D);
        if (old == (s == 0 ? 1 : 0))
        {
            SetScreenObjState(p.plo, 1);
            SetScreenObjState(p.plo, 2);
        }
        else SetScreenObjTimers(p.plo, 2);
        PsndStartSound(0x35);  // (0x1DC260)
        break;
    default: break;
    }
    BuildShopList();
    SelectShopRow(0);
    SetShopDir(-1);
}

// orig 0x001DB870
void UpdateShop(SW* psw)
{
    SHOP& p = s_shop;
    p.psw = psw;
    if (p.tMsg <= g_clock.tReal) SetShopMsg(-1, -1);   // (0x1DA808)
    if (p.page == -1) return;
    if (p.msg != 0 && GrfbtnTakePressed(BtnMenuBack())) { SetShopPage(-1); return; }
    if (p.page == 0)
    {
        if (GrfbtnTakePressed(BtnMenuConfirm()))
        {
            const int item = p.itemBuy;
            if (std::getenv("SLY2N_ITEMPRINT")) std::printf("shop: CROSS on item %d (msg %d, coins %d)\n", item, p.msg, CCoins());
            if (item != -1)
            {
                const int cost = ItemCost(item), have = CCoins();
                if (p.msg == 0)
                {
                    // orig3 0x21FE98: charge, then grant the authored Sly 3 item.
                    SetShopMsg(-1, -1);
                    SetCoins(have - cost);
                    GrantPowerup3(sly3::Item3FromItem2(item));
                    BuildShopList();
                    PsndStartSound(0x29);  // (0x1FBB90 + 0x1FB2F8)
                }
                else if (have < cost) SetShopMsg(1, 0x44);   // (orig3 0x21FE98: Sly 3's texts; Sly 2's 0x35 / 0x34)
                else SetShopMsg(0, 0x43);
            }
            else PsndStartSound(0x36);
        }
    }
    else if (p.page == 1)
    {
        if (GrfbtnTakePressed(BtnMenuConfirm()))
        {
            if (p.itemSell == -1) PsndStartSound(0x36);
            else if (const int n = CLoot(p.itemSell); n > 0)
            {
                CRef r;
                r.SetS32(n - 1);
                FSetProgress({"loot", "mplootkc", std::to_string(p.itemSell)}, r);
                SetCoins(CCoins() + LootValue(p.itemSell));
                BuildShopList();
                PsndStartSound(0x29);
            }
        }
    }
    if (p.msg == 0 && GrfbtnTakePressed(BtnMenuBack())) SetShopMsg(-1, -1);
    if (GrfbtnTakePressed(0x80))
    {
        SetShopMsg(-1, -1);
        SetShopPage(p.page == 0 ? 1 : 0);
    }
    if (p.msg != 0) UpdateShopStick();
    UpdateShopLook();
}

int IdShopText()
{
    const SHOP& p = s_shop;
    if (!p.plo) return -1;
    if (p.msg != -1) return IdText(p.idMsg);
    return p.page == 0 && sly3::FItem2Valid(p.itemBuy) ? ItemDesc(p.itemBuy) : -1;
}

std::string StrShopScript(int id)
{
    const SHOP& p = s_shop;
    const SW* psw = p.psw;
    char ach[256];
    if (!p.plo) return "";
    // orig 0x001DC790 / 0x001DC820 (0x43C..0x447): row i's powerup name / cost
    if (id >= 0x43C && id <= 0x441)
    {
        const int n = p.aent[std::min(p.first + id - 0x43C, 0x3F)].id;
        return sly3::FItem2Valid(n) && ItemName(n) != -1 ? StrLocalized(psw, ItemName(n)) : "";
    }
    if (id >= 0x442 && id <= 0x447)
    {
        const int n = p.aent[std::min(p.first + id - 0x442, 0x3F)].id;
        if (!sly3::FItem2Valid(n)) return "";
        std::snprintf(ach, sizeof(ach), "%d", ItemCost(n));
        return ach;
    }
    // orig 0x001DC890 / 0x001DC9C0 (0x448..0x453): row i's loot name (with its count) / value
    if (id >= 0x448 && id <= 0x44D)
    {
        const int n = p.aent[std::min(p.first + id - 0x448, 0x3F)].id;
        if (n < 0 || n >= 0x40) return "";
        std::string s = StrLocalized(psw, LootName(n));
        const int c = CLoot(n);
        if (c >= 2) { std::snprintf(ach, sizeof(ach), "%s (%d)", s.c_str(), c); s = ach; }
        return s;
    }
    if (id >= 0x44E && id <= 0x453)
    {
        const int n = p.aent[std::min(p.first + id - 0x44E, 0x3F)].id;
        if (n < 0 || n >= 0x40) return "";
        std::snprintf(ach, sizeof(ach), "%d", LootValue(n));
        return ach;
    }
    if (id == 0x436)
    {
        // orig 0x001DCA30
        switch (p.msg)
        {
        case -1: return StrLocalized(psw, IdText(0x133));   // (orig3 0x220BF0; Sly 2's 0xDE / 0xDF / 0xE0)
        case 0: return StrLocalized(psw, IdText(0x134));
        case 1: return StrLocalized(psw, IdText(0x135));
        default: return "";
        }
    }
    if (id == 0x435)
    {
        // orig 0x001DCAB0: the message, else the selected item's name, description and whether it is affordable
        if (p.msg != -1) return StrLocalized(psw, IdText(p.idMsg));   // (USA ids: 0x43 / 0x44)
        if (p.page == 0)
        {
            const int i = p.itemBuy;
            if (sly3::FItem2Valid(i) && ItemDesc(i) != p.msg)
            {
                std::snprintf(ach, sizeof(ach), "%s: %s. %s", StrLocalized(psw, ItemName(i)).c_str(), StrLocalized(psw, ItemDesc(i)).c_str(),
                              StrLocalized(psw, IdText(CCoins() < ItemCost(i) ? 0x12E : 0x12F)).c_str());   // (orig3 0x220C68)
                return ach;
            }
            return StrLocalized(psw, IdText(0x131));   // ("All available power-ups have been purchased."; Sly 2's 0xDC)
        }
        if (p.page == 1)
        {
            const int i = p.itemSell;
            if (i >= 0 && i < 0x40)
            {
                // (0xDB: "... sell one for %d coins": its value, 0x2C3288 +0)
                const std::string fmt = StrLocalized(psw, IdText(0xDB));
                const size_t ipct = fmt.find("%d");
                std::string str = fmt;
                if (ipct != std::string::npos) str = fmt.substr(0, ipct) + std::to_string(LootValue(i)) + fmt.substr(ipct + 2);
                return str;
                return ach;
            }
            return StrLocalized(psw, IdText(0xE3));
        }
    }
    return "";
}

// ------------------------------------------------------------ the gadget assignment (orig 0x3DA0F0, module
// 0x1DAA08..0x1DB7A8: func_001DB520.c / func_001DB390.c / func_001DB010.c / func_001DAE20.c, the code of 0x1DAA90
// (m_1D93D8_c.cpp) and 0x1DB0C8, func_001DC598.c, func_00141FC8.c)
extern int g_frameJoy;   // (joy.cpp: the step)
namespace
{
struct GADGETENT { int key, idOpen, idOwned, idSel, cur; float x, y; uint32_t grf; };
struct GADGETMENU
{
    SW* psw = nullptr;
    OID oid = -1;        // +0x20 (0x375 Sly / 0x376 Bentley / 0x377 Murray)
    LO* plo = nullptr;   // +0x24
    int dir = -1;        // +0x28
    int msg = -1;        // +0x30
    float tMsg = -10.0f; // +0x34
    int idMsg = -1;      // +0x38
    int ichar = -1;      // +0x40
    int key = -1;        // +0x48 the powerup selected
    float gridScale = 1.0f;
    int page = 0, pages = 1;
    std::vector<int> custom;   // eligible IDs in registration order, independent of the visible page
    std::string character;
    std::unordered_map<std::string, std::string> lastGadget;
    std::vector<GADGETENT> aent;   // +0x4C / +0x50 (0x2C2DE8 / 0x2C3028 / 0x2C3148)
};
GADGETMENU s_gm;
const char* const s_aszChar[3] = {"sly", "bentley", "murray"};
constexpr char s_slotGlyphs[] = {'L', 'l', 'r'};
constexpr const char* s_slotRichGlyphs[] = {"&2L&.", "&2l&.", "&2r&."};
constexpr const char* s_slotLabels[] = {"L1", "L2", "R2"};
constexpr int kRocketBootsDiscId = 35;   // the original hold-gadget prompt, localized by the installation
constexpr float kGadgetCenterX = 37.5f;
constexpr float kGadgetCenterY = 14.0f;
constexpr int kGadgetRows = 3;
constexpr int kStockCount[] = {15, 11, 8};
int GadgetColumns() { return (kStockCount[s_gm.ichar] + kGadgetRows - 1) / kGadgetRows; }

void SetGadgetCellMatrix(LO* screen, const GADGETENT& entry, const std::array<float, 6>& matrix)
{
    for (const int part : {entry.idOpen, entry.idOwned, entry.idSel})
        if (part != -1) SetScreenObjPartMatrix(screen, part, matrix);
}

int GadgetMenuIndex(LO* player)
{
    if (!player || FActorGadgetsLocked3(player)) return -1;
    const CID cid = player->Cid();
    return FCidDerivedFrom(cid, S3CID(0x35)) ? 0 : FCidDerivedFrom(cid, S3CID(0x37)) ? 1 :
           FCidDerivedFrom(cid, S3CID(0x36)) ? 2 : -1;
}

ACTOR* GadgetMenuActor()
{
    auto* player = s_gm.psw ? PloPoCurrent(s_gm.psw) : nullptr;
    return player && player->fInWorld && GadgetMenuIndex(player) == s_gm.ichar ? PactorFromLo(player) : nullptr;
}

void ClearGadgetPage()
{
    for (const auto& entry : s_gm.aent)
    {
        if (entry.cur != -1) ResetScreenObjPart(s_gm.plo, entry.cur);
        if (s_gm.gridScale != 1.0f) SetGadgetCellMatrix(s_gm.plo, entry, {1, 0, 0, 1, 0, 0});
    }
    s_gm.aent.clear();
    s_gm.gridScale = 1.0f;
}

void LayoutGadgetPage(GADGETMENU& menu)
{
    if (menu.custom.empty()) return;

    // Retail tables are row-major (5/5/5, 4/4/3, 3/3/2). The shorter final rows are
    // centered independently. Keep one extra column next to the stock items.
    // Subsequent pages use the same character's column pitch and three row centers.
    const int stockColumns = GadgetColumns();
    const int capacity = stockColumns * kGadgetRows;
    const int first = menu.page ? kGadgetRows + (menu.page - 1) * capacity : 0;
    const int count = std::min(int(menu.custom.size()) - first, menu.page ? capacity : kGadgetRows);
    const float firstX = menu.aent.front().x;
    const float pitch = menu.aent[1].x - firstX;
    const float left = firstX - 4.0f;
    const float rowY[] = {menu.aent[0].y, menu.aent[stockColumns].y, menu.aent[2 * stockColumns].y};
    if (menu.page) menu.aent.clear();
    const float scale = menu.gridScale = menu.page ? 0.9f : float(stockColumns) / float(stockColumns + 1);
    for (GADGETENT& entry : menu.aent)
    {
        // Apply the same left-anchored affine to the retail icons, selection frames, and navigation cells.
        const std::array<float, 6> matrix{scale, 0, 0, scale, (1.0f - scale) * left,
                                          (1.0f - scale) * (entry.y - kGadgetCenterY)};
        SetGadgetCellMatrix(menu.plo, entry, matrix);
        entry.x = left + scale * (entry.x - left);
    }
    for (int i = 0; i < count; ++i)
    {
        const float x = menu.page ? firstX + pitch * float(i / kGadgetRows) + (1 - scale) * kGadgetCenterX
                                  : left + scale * (firstX + pitch * float(stockColumns) - left);
        menu.aent.push_back({menu.custom[first + i], -1, -1, -1, -1, x, rowY[i % kGadgetRows], 7u});
    }
}

float GadgetCellCenterX(const GADGETENT& entry) { return entry.x + kGadgetCenterX * s_gm.gridScale; }
float GadgetCellCenterY(const GADGETENT& entry) { return (entry.y - 8.0f) / 1.1f; }

void DrawGadgetCell(const GADGETENT& entry, const sly3::MODGADGET& definition)
{
    const float x = GadgetCellCenterX(entry), y = GadgetCellCenterY(entry), scale = s_gm.gridScale;
    float depth = g_zScreenBase;
    const auto draw = [=, &depth](glm::vec4 color, const glm::vec2* points, unsigned length) {
        std::array<glm::vec2, 18> vertices;
        const auto place = [=](glm::vec2 point) { return glm::vec2(x, y) + scale * point; };
        int count = 0;
        for (auto corner = points + 1; corner + 1 != points + length; ++corner)
        {
            vertices[count++] = place(*points);
            vertices[count++] = place(*corner);
            vertices[count++] = place(*(corner + 1));
        }
        depth += 16.0f;
        g_hud.FillScreenTris(vertices.data(), count, color, depth / 16777216.0f);
    };
    if (s_gm.key == entry.key)
    {
        const float edge = 3.0f * scale, dx = 41.0f * scale, dy = 38.0f * scale;
        constexpr glm::vec4 yellow(255, 242, 0, 128);
        g_hud.FillScreenRect(x - dx, y - dy, x + dx, y - dy + edge, yellow, depth / 16777216.0f);
        g_hud.FillScreenRect(x - dx, y + dy - edge, x + dx, y + dy, yellow, depth / 16777216.0f);
        g_hud.FillScreenRect(x - dx, y - dy, x - dx + edge, y + dy, yellow, depth / 16777216.0f);
        g_hud.FillScreenRect(x + dx - edge, y - dy, x + dx, y + dy, yellow, depth / 16777216.0f);
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (definition.usesGuestActions())
    {
        const auto* style = definition.menu ? sly3::GuestMenuStyle(definition) : slyforge::currentStyle(definition.key);
        if (!style) {
            // Keep an unstyled item selectable without borrowing another
            // gadget's icon. An explicit empty style stays empty.
            const glm::vec2 diamond[] = {{0, -20}, {20, 0}, {0, 20}, {-20, 0}};
            draw(glm::vec4(146, 175, 219, 128), diamond, 4);
            return;
        }
        for (unsigned i = 0; i < style->count; ++i) {
            const auto& layer = style->layers[i];
            glm::vec2 points[7];
            for (unsigned j = 0; j < layer.count; ++j)
                points[j] = glm::vec2(layer.corners[j].x, layer.corners[j].y);
            const auto c = layer.rgba;
            draw(glm::vec4(c >> 24, (c >> 16) & 255, (c >> 8) & 255, ((c & 255) + 1) >> 1), points, layer.count);
        }
        return;
    }
#endif
#if SLY_LEGACY_GADGETS
    sly3::legacy::paintIcon([&](glm::vec4 color, std::initializer_list<glm::vec2> corners) {
        draw(color, corners.begin(), unsigned(corners.size()));
    });
#endif
}

std::string FormatGadgetButton(const SW* world, int discId, std::string_view button)
{
    const std::string format = StrLocalized(world, sly3::Item3(discId).fmt);
    std::string text;
    for (std::size_t i = 0; i < format.size(); ++i)
    {
        if (format[i] == '%' && i + 1 < format.size() && format[i + 1] == 's') { text += button; ++i; }
        else text += format[i];
    }
    return text;
}

void SetGmMsg(int n, int id)
{
    s_gm.idMsg = id;
    s_gm.msg = n;
    s_gm.tMsg = n == 0 ? FLT_MAX : n == -1 ? -10.0f : g_clock.tReal + 5.0f;
    if (n != -1) PsndStartSound(n == 0 ? 0x29 : 0x36);  // (0x1DA950: 0x1FBB90 + 0x1FB2F8)
}
GADGETENT* PgeFind(int key)
{
    for (GADGETENT& e : s_gm.aent)
        if (e.key == key) return &e;
    return nullptr;
}
int IslotAssigned(int key)
{
    if (s_gm.ichar < 0) return -1;
    if (auto* actor = GadgetMenuActor())
    {
        // The live slots already include character-specific overrides and temporary disables.
        for (int j = 0; j < 3; ++j)
            if (IdActorAbilitySlot(actor, j) == key) return j;
        return -1;
    }
    if (key >= sly3::MODGADGET_FIRST) return -1;
    const int stock = sly3::Item3FromItem2(key);
    for (int j = 0; j < 3; ++j)
        if (stock >= 0 && NRef(RefGetProgress({s_aszChar[s_gm.ichar], "apukCur", std::to_string(j)})) == stock) return j;
    return -1;
}

// orig 0x001DB390 (orig3: 0x21F948, the same C in the Sly 3 decomp)
void SelectGadget(int key)
{
    GADGETMENU& p = s_gm;
    p.key = key;
    for (GADGETENT& e : p.aent)
    {
        const int v = e.key == key ? e.idSel : (e.grf & 4) ? e.idOwned : (e.grf & 2) ? e.idOpen : -1;
        if (v == e.cur) continue;
        if (p.plo && e.cur != -1) ResetScreenObjPart(p.plo, e.cur);
        e.cur = v;
        if (p.plo && v != -1) SelectScreenObjPart(p.plo, v);
    }
}

// orig 0x001DB010: the entries open (bit 2) and owned (bit 4)
void UpdateGadgetFlags()
{
    for (GADGETENT& e : s_gm.aent)
    {
        if (e.key >= sly3::MODGADGET_FIRST) e.grf = FPowerupOwned(e.key) ? 7u : 0u;
        // Offer the stock grid in the isolated sandbox without writing any
        // unlocks into progress or changing gameplay checks in campaign worlds.
        else if (sly3::FModTestWorld(s_gm.psw)) e.grf |= 6u;
        else e.grf = (e.grf & ~6u) | (FItemOpen(e.key) ? 2u : 0u) | (FPowerupOwned(e.key) ? 4u : 0u);
    }
}

// Turn an existing screen in place. Never reopen the screen or unpause the game.
void ShowGadgetPage(int page, int step = 0);

void TurnGadgetPage(int step)
{
    const int page = (s_gm.page + step + s_gm.pages) % s_gm.pages;
    ShowGadgetPage(page, step);
    SetGmMsg(-1, -1);
    PsndStartSound(0x35);
}

constexpr float kPagerX = 365, kPagerY = 80;
float GadgetArrowX(int side)
{
    return kPagerX + side * (26.0f + 12.0f * float(std::to_string(s_gm.pages).size()));
}

int GadgetPageArrow()
{
    float x, y;
    if (s_gm.pages > 1 && FMenuCursor(&x, &y) && std::fabs(y - kPagerY) < 12)
        for (const int side : {-1, 1})
            if (std::fabs(x - GadgetArrowX(side)) < 17) return side;
    return 0;
}

void DrawGadgetPages(const FONTBRX& font)
{
    if (s_gm.pages <= 1) return;
    const auto text = std::to_string(s_gm.page + 1) + " / " + std::to_string(s_gm.pages);
    const float depth = g_zScreenBase + 512.0f;
    g_hud.DrawTextBox(font, nullptr, text, kPagerX - 320, (kPagerY - 7 - 224) * 1.1f, 20, 1, 1, 0, 0, 1, 0,
                      glm::vec4(230, 242, 255, 0), glm::vec4(1), glm::vec4(0), depth, false);
    const int hover = GadgetPageArrow();
    for (const int side : {-1, 1})
    {
        const float x = GadgetArrowX(side), w = side * (side == hover ? 7.0f : 5.5f);
        const glm::vec2 points[] = {{x - w, kPagerY - 7}, {x + w, kPagerY}, {x - w, kPagerY + 7}};
        const glm::vec4 color = side == hover ? glm::vec4(255, 242, 0, 128) : glm::vec4(255, 168, 0, 128);
        g_hud.FillScreenTris(points, 3, color, depth / 16777216.0f);
    }
}

// orig 0x001DB0C8 (vt slot 14): the stick's direction picks the nearest owned gadget along it
void StepGadget(int dir, float x, float y)
{
    GADGETMENU& p = s_gm;
    if (dir == p.dir) return;
    p.dir = dir;
    if (dir == -1 || p.key == -1) return;
    const GADGETENT* pcur = PgeFind(p.key);
    if (!pcur) return;
    const glm::vec2 p0(pcur->x, pcur->y);
    glm::vec2 d(x, -y);
    if (glm::length(d) < 1e-6f) return;
    d = glm::normalize(d);
    // At a page edge even a tiny vertical stick offset would let the retail
    // fallback ray select a cell in the same column instead of turning.
    if (p.pages > 1 && (dir == 0 || dir == 4)) d = glm::vec2(dir == 0 ? 1.f : -1.f, 0.f);
    float best = FLT_MAX;
    int keyBest = -1;
    for (const GADGETENT& e : p.aent)
    {
        if (&e == pcur || !(e.grf & 4)) continue;
        const glm::vec2 c(e.x, e.y), w = c - p0;
        const float t = glm::dot(w, d);
        const float dist = glm::length(w - d * t);
        float score = FLT_MAX;
        if (t > 0.0f && t <= 750.0f && dist <= 40.0f) score = (t - std::sqrt(std::max(0.0f, 1600.0f - dist * dist)));   // (0x14C748: the hit along the ray)
        else if (t > 0.0f && dist < 200.0f) score = t + dist;                                                      // (0x11EE08: t x 750 + distance)
        if (score < best) { best = score; keyBest = e.key; }
    }
    if (keyBest != -1)
    {
        SelectGadget(keyBest);
        PsndStartSound(0x35);  // (0x1DB0C8)
    }
    else if (p.pages > 1 && (dir == 0 || dir == 4)) TurnGadgetPage(dir == 0 ? 1 : -1);
}
}  // namespace

// orig 0x001DB520
void SetGadgetMenu(int s)
{
    GADGETMENU& p = s_gm;
    if (s == p.ichar || s < -1 || s > 2) return;
    if (p.ichar == -1) SetClockFactor(&g_clock, 0, 0.0f);
    if (p.pages > 1)
    {
        // A numeric slot may be recycled after a package reload.
        if (const auto* def = sly3::FindGadgetDefinition(p.key)) p.lastGadget[p.character] = def->key;
        else p.lastGadget.erase(p.character);
    }
    ClearGadgetPage();
    if (p.plo) HideScreenObj(p.plo);
    p.character.clear();
    p.custom.clear();
    p.page = 0;
    p.pages = 1;
    p.key = -1;
    p.dir = -1;
    p.ichar = s;
    switch (s)
    {
    case -1:
        SetClockFactor(&g_clock, 0, 1.0f);
        SetGmMsg(-1, -1);
        p.plo = nullptr;
        p.oid = -1;
        return;
    // (orig3 0x21FAE0: Sly 3's screen objects 0x426..0x428 and entry tables 0x348BE0 / 0x348DC0 / 0x348F20 of 15 /
    // 11 / 8, the same 0x20-byte entries with Sly 3's item ids)
    case 0: p.oid = 0x426; break;
    case 1: p.oid = 0x427; break;
    case 2: p.oid = 0x428; break;
    default: return;
    }
    p.plo = p.psw ? PloFindSwObjectByOid(p.psw, p.oid) : nullptr;
    if (!p.plo) { SetGadgetMenu(-1); return; }
    ShowScreenObj(p.plo, 0x37F);   // (orig3 0x21FAE0; Sly 2's 0x318)
    RefreshGadgetMenu();
    // Sly 3's screens ask their own script strings (screen3.cpp): 1114 / 1115 the menu's text (orig3 0x2207E8)
    static const bool s_fReg = [] {
        SetScriptString3(1114, [] { return StrGadgetScript(1114); });
        SetScriptString3(1115, [] { return StrGadgetScript(1115); });
        return true;
    }();
    (void)s_fReg;
}

void RefreshGadgetMenu()
{
    auto& p = s_gm;
    if (p.ichar < 0 || !p.plo) return;
    const auto character = ActorGadgetCharacter(GadgetMenuActor());
    if (p.character != character) p.key = -1;
    p.character = character;
    p.custom.clear();
    const auto& definitions = sly3::GadgetDefinitions();
    if (!character.empty() && p.psw->nScreenMode3 != 2)
        for (int i = 0; i < int(definitions.size()); ++i)
            if (definitions[i].allowsCharacter(character)) p.custom.push_back(sly3::MODGADGET_FIRST + i);
    const int capacity = GadgetColumns() * kGadgetRows;
    const int extra = int(p.custom.size()) - kGadgetRows;
    p.pages = extra > 0 ? 2 + (extra - 1) / capacity : 1;
    if (p.pages > 1 && p.key == -1)
    {
        if (const auto it = p.lastGadget.find(p.character); it != p.lastGadget.end())
            p.key = sly3::GadgetDefinitionId(it->second);
    }
    const auto selected = std::lower_bound(p.custom.begin(), p.custom.end(), p.key);
    const int index = selected != p.custom.end() && *selected == p.key ? int(selected - p.custom.begin()) : -1;
    ShowGadgetPage(index < kGadgetRows ? 0 : 1 + (index - kGadgetRows) / capacity);
}

namespace
{
void ShowGadgetPage(int page, int step)
{
    auto& p = s_gm;
    const int s = p.ichar;
    const auto* previous = PgeFind(p.key);
    const float row = previous ? previous->y : 0;
    ClearGadgetPage();
    p.page = page;
    static const uint32_t s_ava[3] = {0x348BE0, 0x348DC0, 0x348F20};
    for (int i = 0; i < kStockCount[s]; ++i)
    {
        const uint32_t v = s_ava[s] + 0x20 * uint32_t(i);
        GADGETENT e;
        e.key = sly3::Item2FromItem3(NElf(v)); e.idOpen = NElf(v + 4); e.idOwned = NElf(v + 8); e.idSel = NElf(v + 0xC); e.cur = -1;
        int32_t n;
        n = NElf(v + 0x14); std::memcpy(&e.x, &n, 4);
        n = NElf(v + 0x18); std::memcpy(&e.y, &n, 4);
        e.grf = uint32_t(NElf(v + 0x1C));
        p.aent.push_back(e);
    }
    LayoutGadgetPage(p);
    UpdateGadgetFlags();
    // On a turn enter from the opposite edge, preserving the row when possible.
    // A refresh while the menu is open follows the same key across page boundaries.
    float best = FLT_MAX;
    int key = -1;
    for (const GADGETENT& e : p.aent)
    {
        if (!(e.grf & 4)) continue;
        const float score = step ? step * e.x + std::fabs(row - e.y) * 10 : e.x + e.y;
        if (score < best) { best = score; key = e.key; }
    }
    if (!step)
    {
        if (const auto* selected = PgeFind(p.key); selected && (selected->grf & 4)) key = p.key;
        else if (!page && !p.custom.empty()) key = p.custom.front();
    }
    SelectGadget(key);
    if (std::getenv("SLY2N_GADGETPRINT"))
    {
        if (p.pages > 1) std::printf("gadget: page %d/%d selected %d\n", page + 1, p.pages, p.key);
        for (const GADGETENT& e : p.aent) std::printf("gadget: key %d at %.1f %.1f grf %u\n", e.key, e.x, e.y, e.grf);
    }
}
}  // namespace

bool FGadgetMenuShown() { return s_gm.ichar != -1; }

// orig 0x001DB490 (the player's Select): the menu of the current character
void OpenGadgetMenu(SW* psw, LO* ploPlayer)
{
    s_gm.psw = psw;
    if (const int index = GadgetMenuIndex(ploPlayer); index >= 0) SetGadgetMenu(index);
    else if (std::getenv("SLY2N_GADGETPRINT") && FActorGadgetsLocked3(ploPlayer))
        std::printf("gadget: player %d menu locked by script\n", ploPlayer->oid);
}

// orig 0x001DAA90
void UpdateGadgetMenu(SW* psw, LO* ploPlayer)
{
    GADGETMENU& p = s_gm;
    p.psw = psw;
    if (p.tMsg <= g_clock.tReal) SetGmMsg(-1, -1);
    if (!p.plo || p.ichar == -1) return;
    // If a mapped slot shares a navigation button, equip the selected gadget.
    const bool fAssign = sly2actions::profile.enabled && GrfbtnPressed(0x7);
    if (!fAssign && p.msg != 0 && GrfbtnTakePressed(BtnMenuBack()))
    {
        // The HUD runs while actor input is paused. Carry the consumed edge across
        // resume so a held Back button cannot start a second action (e.g. Triangle).
        if (auto* pad = ploPlayer ? PpadctlOfSo3(ploPlayer) : nullptr)
        {
            const auto used = BtnMenuBack() | (GrfbtnHeld() & 7u);
            pad->grfbtnPrev |= used;
            ForgetPadctlPresses(pad, used);
        }
        SetGadgetMenu(-1);
        return;
    }
    if (GadgetMenuIndex(ploPlayer) != p.ichar) { SetGadgetMenu(-1); return; }
    UpdateGadgetFlags();
    // orig 0x001DA858 with the d-pad as the stick
    if (!fAssign) {
        float x = g_joy.xLeft, y = g_joy.yLeft;
        const uint32_t grf = GrfbtnHeld();
        if (grf & 0x1000) y = 1;
        if (grf & 0x4000) y = -1;
        if (grf & 0x8000) x = -1;
        if (grf & 0x2000) x = 1;
        const float g = std::sqrt(x * x + y * y);
        if (p.dir == -1) { if (g > 0.8f) StepGadget(int(std::atan2(y, x) * 1.2732395f + 8.5f) % 8, x, y); }
        else if (g < 0.5f) StepGadget(-1, x, y);
    }
    // (PC menus) the mouse: an owned gadget under the cursor is selected when the cursor moves onto it or it is
    // clicked (a click on the selected one confirms, as Cross) (its cell: 80 x 80 grid units around (x + 26.5, y - 8), the grid's y in the HUD's 1.1 scale); the wheel
    // steps as the d-pad (pcinput.cpp)
    if (const int turn = GadgetPageArrow(); !fAssign && turn)
    {
        SetMenuMouseTarget();
        if (FMenuClick()) TurnGadgetPage(turn);
    }
    else if (float xc = 0, yc = 0; !fAssign && FMenuCursor(&xc, &yc))
        for (const GADGETENT& e : p.aent)
        {
            const float x = p.gridScale == 1.0f ? e.x + 26.5f : GadgetCellCenterX(e);
            const float halfSize = 40.0f * p.gridScale;
            if (!(e.grf & 4) || std::fabs(xc - x) >= halfSize || std::fabs(yc - GadgetCellCenterY(e)) >= halfSize / 1.1f) continue;
            if (e.key == p.key) break;   // (a click on the selected one: the confirm button, as before)
            SetMenuMouseTarget();
            if (FMenuCursorMoved() || FMenuClick())
            {
                SelectGadget(e.key);
                PsndStartSound(0x35);  // (as a step: 0x1DB0C8)
            }
            break;
        }
    if (!fAssign && GrfbtnTakePressed(0x7F8 & ~BtnMenuBack()))
    {
        const GADGETENT* r = PgeFind(p.key);
        SetGmMsg(1, r && (r->grf & 1) ? 0x40 : 0x137);   // (orig3 0x21EEF8: Sly 3's texts; Sly 2's 0x31 / 0xE2)
    }
    static const uint32_t s_agrfSlot[3] = {4, 1, 2};   // (0x2C3258: L1, L2, R2)
    for (int i = 0; i < 3; ++i)
    {
        if (!GrfbtnTakePressed(s_agrfSlot[i])) continue;
        const GADGETENT* r = PgeFind(p.key);
        if (!r || !(r->grf & 4)) SetGmMsg(1, 0x41);       // (Sly 3: "Must purchase a powerup ..."; Sly 2's 0x32)
        else if (!(r->grf & 1)) SetGmMsg(1, 0x42);  // ("This powerup does not need to be assigned ..."; 0x33)
        else
        {
            // orig 0x00141FC8 on the player (gadget.cpp): slot i takes it (another slot holding it emptied), the
            // progress "<character> apukCur"
            if (ACTOR* pa = GadgetMenuActor())
            {
                if (!UnbindCustomAbility(pa, i, p.key)) SetActorAbilitySlot(pa, i, p.key);
                PsndStartSound(0x34);  // (0x1DAA90)
                continue;
            }
            if (p.key >= sly3::MODGADGET_FIRST || p.psw->nScreenMode3 == 2) continue;
            for (int j = 0; j < 3; ++j)
            {
                const std::vector<std::string> apath{s_aszChar[p.ichar], "apukCur", std::to_string(j)};
                CRef ref;
                if (j == i) ref.SetS32(sly3::Item3FromItem2(p.key));   // (the progress keeps Sly 3's ids)
                else if (NRef(RefGetProgress(apath)) == sly3::Item3FromItem2(p.key)) ref.SetS32(-1);
                else continue;
                FSetProgress(apath, ref);
            }
            PsndStartSound(0x34);  // (0x1DAA90)
        }
    }
}

int IdGadgetText()
{
    if (s_gm.ichar == -1 || s_gm.key == -1) return -1;
    if (s_gm.msg != -1) return IdText(s_gm.idMsg);
    if (sly3::FindGadgetDefinition(s_gm.key)) return -1;
    // (the item's button line; a move with none, e.g. a Spin Attack, names its buttons in its description)
    const int idUse = sly3::Item3(sly3::Item3FromItem2(s_gm.key)).fmt;
    const GADGETENT* po = PgeFind(s_gm.key);
    if (po && (po->grf & 1) && IslotAssigned(s_gm.key) < 0) return IdText(0x136);   // ("Press L1, L2 or R2 to assign")
    return idUse > 0 ? idUse : ItemDesc(s_gm.key);
}

std::string StrGadgetScript(int id)
{
    // orig 0x001DC598 (0x37A / 0x37B): the message, else the selected gadget's name, description and its button
    // (orig3 0x2207E8: Sly 3's script strings 1114 / 1115, the callback table 0x26A310's init)
    if ((id != 1114 && id != 1115) || s_gm.ichar == -1) return "";
    const SW* psw = s_gm.psw;
    if (s_gm.msg != -1) return StrLocalized(psw, IdText(s_gm.idMsg));   // (USA ids: 0x40..0x42, 0x137)
    if (s_gm.key == -1) return StrLocalized(psw, IdText(0x132));   // (orig3 0x2207E8; Sly 2's 0xDD)
    const GADGETENT* po = PgeFind(s_gm.key);
    const int v = IslotAssigned(s_gm.key);
    const auto* def = sly3::FindGadgetDefinition(s_gm.key);
    const int discId = def ? kRocketBootsDiscId : sly3::Item3FromItem2(s_gm.key);
    std::string button = v >= 0 ? s_slotRichGlyphs[v] : "";
    if (def && v >= 0)
    {
        // Read the current binding. The native grid's text box may use a different font for inline icons.
        const char glyph = s_slotGlyphs[v];
        std::string label = PromptGlyphFor(glyph).kind == PROMPTGLYPH::Original ? s_slotLabels[v] : PromptLabelFor(glyph);
        if (label.empty()) label = s_slotLabels[v];
        if (!FWideText()) label = GameTextOfUtf8(label);
        button.clear();
        for (const char ch : label)
        {
            if (ch == '&') button += '&';
            button += ch;
        }
    }
    std::string prompt = po && (po->grf & 1) && v < 0 ? StrLocalized(psw, IdText(0x136)) :
                         FormatGadgetButton(psw, discId, button);
    if (def)
    {
        if (v < 0 && po && (po->grf & 1))
        {
            // Preserve the localized assignment prompt within the stock caption area.
            const std::string exit = StrLocalized(psw, IdText(0x137));
            if (!exit.empty() && prompt.ends_with(exit))
            {
                prompt.resize(prompt.size() - exit.size());
                while (!prompt.empty() && prompt.back() == ' ') prompt.pop_back();
            }
        }
        if (v >= 0)
        {
            static const char* const remove[LANG_Max] = {
                "Unequip", "Retirer", "Rimuovi", "Ablegen", "Quitar", "Loskoppelen", "Remover",
                "Fjern", "Poista", "Fjern", "Ta bort", "外す", "해제", "卸下"
            };
            const auto lang = LangText();
            const auto* action = remove[unsigned(lang) < LANG_Max ? lang : LANG_English];
            prompt = button + " - " + (FWideText() ? std::string(action) : GameTextOfUtf8(action));
        }
        const auto& text = sly3::GadgetText(*def);
        const auto label = !FWideText() ? GameTextOfUtf8(text.name) : text.name;
        const auto description = !FWideText() ? GameTextOfUtf8(text.description) : text.description;
        return label + ": " + description + (prompt.empty() ? "" : " " + prompt);
    }
    const std::string desc = StrLocalized(psw, ItemDesc(s_gm.key));
    return StrLocalized(psw, ItemName(s_gm.key)) + (desc.empty() ? "" : ": ") + desc + ". " + prompt;
}

// The three native caption strips fit four lines at the disc's default size.
// Measure localized controller prompts too, retaining the largest size that fits.
bool FitGuestGadgetCaption(const FONTBRX& font, const FONTBRX* icons, std::string& text, float width, float& size)
{
    const auto* def = sly3::FindGadgetDefinition(s_gm.key);
    if (!def || s_gm.msg != -1 || width <= 0 || size <= 0) return false;
    const auto caption = icons ? StrPromptFallbackText(text) : text;
    for (int step = 20; step >= 1; --step)
    {
        const float candidate = size * (float(step) / 20.f);
        const float scale = candidate / 51.2f;
        auto wrapped = StrWrapped(font, icons, caption, scale, width);
        // The native word wrapper only breaks at spaces. A long mod name or a
        // language without spaces may need a break at a complete glyph instead.
        const FONTBRX* face = &font;
        int lines = 1;
        float x = 0;
        for (size_t i = 0; i < wrapped.size();)
        {
            const auto start = i;
            if (wrapped[i] == '\n') { ++lines; x = 0; ++i; continue; }
            if (wrapped[i] == '&' && i + 1 < wrapped.size())
            {
                if (wrapped[++i] != '&')
                {
                    face = wrapped[i++] == '.' || !icons ? &font : icons;
                    continue;
                }
            }
            size_t bytes = 1;
            const float dx = face->DxFromCh(ChDecode(wrapped, i, &bytes)) * scale;
            if (x + dx > width && x > 0)
            {
                wrapped.insert(start, 1, '\n');
                ++i;
                ++lines;
                x = 0;
            }
            x += dx;
            i += bytes;
        }
        if (lines * step > 4 * 20) continue;
        size = candidate;
        text = std::move(wrapped);
        return true;
    }
    return false;
}

#ifdef SLY_RUNTIME_BEHAVIOR
// Draw an immutable, validated panel in the game's existing HUD pass. UI
// coordinates use the native 640 x 448 canvas, regardless of render resolution.
bool slyforge::drawPanel(behavior::Kind kind, std::string_view key, const FONTBRX& font,
                         const FONTBRX* icons, int button)
{
    const auto* panel = currentPanel(kind, key);
    if (!panel) return false;
    for (unsigned i = 0; i < panel->count; ++i) {
        const auto& item = panel->items[i];
        const float depth = 16748000.f + i * 64.f;
        const float x = float(item.x), y = float(item.y);
        const auto c = item.rgba;
        const glm::vec4 rgba(c >> 24, (c >> 16) & 255, (c >> 8) & 255, c & 255);
        if (item.op == behavior::Rect || item.op == behavior::Bar) {
            float width = float(item.width);
            if (item.op == behavior::Bar) width *= float(item.value) / 100.f;
            if (width > 0) g_hud.FillScreenRect(x, y, x + width, y + item.height, glm::vec4(rgba.r, rgba.g, rgba.b, rgba.a * (128.f / 255.f)), depth / 16777216.f);
            continue;
        }
        const bool glyph = item.op == behavior::Button;
        if (glyph && (button < 0 || button > 2)) continue;
        if (glyph && icons && icons->PglyphFromCh(uint8_t(s_slotGlyphs[button]))) {
            g_hud.DrawIconGlyph(*icons, s_slotGlyphs[button], x + 12, y + 8, 12.f, depth);
            continue;
        }
        std::string text = glyph ? s_slotLabels[button] : item.text;
        // The game font interprets ampersands as control prefixes.
        for (size_t pos = 0; (pos = text.find('&', pos)) != text.npos; pos += 2)
            text.insert(pos, 1, '&');
        g_hud.DrawTextBox(font, nullptr, text, x - 320, (y - 224) * (15.f / 14.f),
            glyph ? 12.f : float(item.height), 1, 1, 0, 0, 0, 0,
            glm::vec4(rgba.r, rgba.g, rgba.b, 0), glm::vec4(1,1,1,rgba.a / 255.f), glm::vec4(0), depth, false);
    }
    return true;
}
#endif

// orig 0x001DAC58: on each entry assigned to the player's slot j, that slot's button ("&2L&." L1, "&2l&." L2,
// "&2r&." R2: D_002C3268) in the icon font at scale 0.66 (D_002C3264), a 32 x 32 box at the entry's +0x14 / +0x18,
// colour 0x80808080, left / top (0x2163B0 at priority 0x13)
void DrawGadgetIcons(const FONTBRX* pfont, const FONTBRX* picons)
{
    if (!pfont) return;
    if (s_gm.ichar < 0 || !s_gm.plo || !FScreenObjVisible(s_gm.plo))
    {
        if (!s_gm.psw || FTitleShown() || FMenuShown() || FShopShown() || FJobHelpShown()) return;
        LO* player = PloPoCurrent(s_gm.psw);
        sly3::GadgetMeter meter;
        if (!player || !sly3::FGadgetHud(PactorFromLo(player), meter)) return;
#ifdef SLY_RUNTIME_BEHAVIOR
        if (const auto* def = sly3::PEquippedGadget(PactorFromLo(player)); def && def->usesGuestActions()) {
            // No hud.panel permission or no submitted panel means no instrument.
            slyforge::drawPanel(slyforge::behavior::Ability, def->key, *pfont, picons, meter.slot);
            return;
        }
#endif
#if SLY_LEGACY_GADGETS
        constexpr float depth = 16748000.0f;
        constexpr float left = 499.0f, right = 581.0f;
        const float barY = meter.showHeatMeter ? 411.0f : 413.0f;
        const float trackRight = meter.showFuelPercent ? right : 614.0f;
        const float fill = (trackRight - left) * float(meter.fuel) / 100.0f;
        const auto rect = [&](float x0, float y0, float x1, float y1, glm::vec4 color, float layer) {
            g_hud.FillScreenRect(x0, y0, x1, y1, color, (depth + layer) / 16777216.0f);
        };
        // The extra meter uses the same HUD canvas and bevel treatment as the player's gauges.
        // It has its own bounds and does not change any health or power screen-object parts.
        const glm::vec4 outline(6, 8, 14, 128);
        const glm::vec4 edge(55, 62, 82, 124);
        const glm::vec4 fuel = meter.firing ? glm::vec4(61, 107, 128, 128) : glm::vec4(48, 77, 117, 128);
        rect(left - 2, barY - 5, trackRight + 2, barY + 5, outline, 0);
        rect(left - 1, barY - 4, trackRight + 1, barY + 4, edge, 100);
        rect(left, barY - 3, trackRight, barY + 3, glm::vec4(11, 16, 29, 128), 200);
        if (fill > 0)
        {
            rect(left, barY - 3, left + fill, barY + 3, fuel, 300);
            rect(left, barY - 3, left + fill, barY - 2, glm::vec4(93, 118, 128, 128), 400);
        }
        if (meter.showHeatMeter)
        {
            const float heat = (trackRight - left) * float(meter.heat) / 100.0f;
            rect(left - 1, barY + 7, trackRight + 1, barY + 10, outline, 0);
            if (heat > 0)
                rect(left, barY + 7.5f, left + heat, barY + 9.5f,
                     meter.overheated ? glm::vec4(128, 48, 20, 128) : glm::vec4(128, 85, 32, 128), 200);
        }
        constexpr glm::vec4 ink(224, 231, 244, 0);
        if (picons && picons->PglyphFromCh(uint8_t(s_slotGlyphs[meter.slot])))
            g_hud.DrawIconGlyph(*picons, s_slotGlyphs[meter.slot], left - 12.0f, barY, 12.0f, depth + 500);
        else
            g_hud.DrawTextBox(*pfont, nullptr, s_slotLabels[meter.slot], left - 30.0f - 320.0f, (barY - 8 - 224.0f) * 1.1f,
                              13.0f, 1, 1, 22.0f, 16.0f, 2, 0, ink, glm::vec4(1), glm::vec4(0), depth + 500, false);
        if (meter.showFuelPercent)
            g_hud.DrawTextBox(*pfont, nullptr, std::to_string(meter.fuel) + "%", right + 8.0f - 320.0f, (barY - 13 - 224.0f) * 1.1f,
                              15.0f, 1, 1, 36.0f, 16.0f, 2, 0, ink, glm::vec4(1), glm::vec4(0), depth + 500, false);
#endif
        return;
    }
    DrawGadgetPages(*pfont);
    const float size = 0.66f * 51.2f * s_gm.gridScale;
    for (const GADGETENT& e : s_gm.aent)
    {
        const int j = IslotAssigned(e.key);
        if (const auto* def = sly3::FindGadgetDefinition(e.key); def && (e.grf & 4)) DrawGadgetCell(e, *def);
        if (j < 0) continue;
        g_hud.DrawTextBox(*pfont, picons, s_slotRichGlyphs[j], e.x - 320.0f, e.y - 246.4f, size, 1.0f, 1.0f, 32.0f, 32.0f, 0, 0,
                          glm::vec4(128.0f, 128.0f, 128.0f, 0.0f), glm::vec4(1.0f), glm::vec4(128.0f, 128.0f, 128.0f, 0.0f),
                          g_zScreenBase + (s_gm.gridScale != 1.0f ? 512.0f : 0.0f));
    }
}

// ------------------------------------------------------------ the job help (Sly 3: the widget 0x46FAA0 on screen 1389
// (0x56D); orig3 0x220DE0 / 0x220E58 (start), 0x220E80 (update), 0x2214F0 (the state), 0x221108 (the rows), 0x221400 (the
// rows' look), 0x21EC30 (the stick), 0x1D5228 (the pause menu's Job Help), the strings 0x222488..0x222690 (1449..1465).
// Sly 2's 0x3DA3C0 on 0x4E0 with Sly 3's numbers: the parts +0x8D (the rows' +0x8E), the jobs / tasks of task3.h)
namespace
{
struct JOBHELP
{
    SW* psw = nullptr;
    LO* plo = nullptr;          // +0x34 (1389)
    int dir = -1;               // +0x38
    int page = -1;              // +0x50 (0 the jobs, 1 the job's goals, 2 a challenge's)
    float tPage = 0;            // +0x54
    struct ENT { const void* p = nullptr; int idA = -1, idB = -1; };
    std::vector<ENT> aent;      // +0x58 / +0x5C (0x10 at most)
    int cMax = 10;              // +0x11C
    const JOB3* pjob = nullptr; // +0x120 the job shown on page 1 (D_0046FBC0)
    bool fFromJobs = false;     // +0x124
    int isel = 0;               // +0x128
};
JOBHELP s_jh;
// (PC menus) the rows' text as last drawn (NoteJobHelpText: HUD units, x from the canvas centre, y x 1.1 from it)
struct JHROW { float x = 0, y = 0, size = 0; int frame = -100; };
JHROW s_ajhrow[10];
constexpr int OID_JOBHELP3 = 0x56D;
constexpr int STR_ROW0 = 1452, STR_GOAL0 = 1462;   // (Sly 2's 0x51E / 0x528)

int NOptJh(const LO* plo, int eopid, int nDefault)
{
    if (plo)
        for (const OPT& o : plo->aopt)
            if (o.eopid == eopid && !o.aval.empty()) return o.aval[0].n;
    return nDefault;
}
// the texts: a job's name (+0x60, EOPID 1370) / description (+0x64, 1371); a task's goal (+0x60, 1399) and its hint
// (+0x4C, 1392)
int IdJobName3(const JOB3* p) { return p ? NOptJh(p->plo, 1370, -1) : -1; }
int IdJobDesc3(const JOB3* p) { return p ? NOptJh(p->plo, 1371, -1) : -1; }
int IdTaskGoal3(const TASK3* p) { return p ? NOptJh(p->plo, 1399, -1) : -1; }
int IdTaskHint3(const TASK3* p) { return p ? NOptJh(p->plo, 1392, -1) : -1; }

// orig3: 0x00187D00: a job open (its first task's state, else its last's, at least 1)
int NJobOpen3(const JOB3* p)
{
    if (!p || !p->ptaskFirst) return 0;
    const int n = p->ptaskFirst->nState;
    return n < 2 ? n : std::max(p->ptaskLast ? p->ptaskLast->nState : 1, 1);
}

// orig3: 0x0018A900 + 0x00165C28: the world's tasks in order (by their job's depth and oid, then their own depth and
// oid; the depth: the longest chain of prerequisites)
std::vector<const TASK3*> AptaskInOrder3()
{
    std::vector<const TASK3*> a;
    std::unordered_map<const TASK3*, int> mpdepth;
    std::function<int(const TASK3*, int)> depth = [&](const TASK3* p, int guard) -> int {
        if (auto it = mpdepth.find(p); it != mpdepth.end()) return it->second;
        int d = 0;
        if (guard < 64)
            for (const TASK3* q : p->aprereq) d = std::max(d, depth(q, guard + 1) + 1);
        mpdepth[p] = d;
        return d;
    };
    for (const auto& pt : g_tasks3.atask) a.push_back(pt.get());
    auto jdepth = [&](const TASK3* p) { return p->pjob && p->pjob->ptaskFirst ? depth(p->pjob->ptaskFirst, 0) : 0; };
    std::stable_sort(a.begin(), a.end(), [&](const TASK3* x, const TASK3* y) {
        const int jx = jdepth(x), jy = jdepth(y);
        if (jx != jy) return jx < jy;
        const int n1 = x->pjob ? x->pjob->oid : -1, n2 = y->pjob ? y->pjob->oid : -1;
        if (n1 != n2) return n1 < n2;
        const int dx = depth(x, 0), dy = depth(y, 0);
        if (dx != dy) return dx < dy;
        return x->oid < y->oid;
    });
    return a;
}

// orig3: 0x00221108: the page's rows
void BuildJobHelp()
{
    JOBHELP& p = s_jh;
    for (JOBHELP::ENT& e : p.aent)
    {
        if (e.idA != -1) ResetScreenObjPart(p.plo, e.idA);
        if (e.idB != -1) ResetScreenObjPart(p.plo, e.idB);
    }
    p.aent.clear();
    p.isel = 0;
    const std::vector<const TASK3*> a = AptaskInOrder3();
    if (p.page == 0)
    {
        const JOB3* plast = nullptr;
        for (const TASK3* pt : a)
        {
            const JOB3* pj = pt->pjob;
            if (!pj || pj == plast) continue;
            plast = pj;
            if (NJobOpen3(pj) > 0 && IdJobName3(pj) != -1)
            {
                if (p.pjob == pj) p.isel = int(p.aent.size());
                p.aent.push_back({pj});
            }
        }
    }
    else if (p.page == 1)
    {
        bool f = false;
        for (const TASK3* pt : a)
        {
            if (pt->pjob != p.pjob || IdTaskHint3(pt) == -1) continue;
            if (f && pt->nState == 0) break;
            p.aent.push_back({pt});
            if (pt->nState == 1) f = true;
            if (pt->nState == 0) break;
        }
    }
    if (int(p.aent.size()) > p.cMax)
    {
        const int d = int(p.aent.size()) - p.cMax;
        p.aent.erase(p.aent.begin(), p.aent.begin() + d);
        p.isel = d < p.isel ? p.isel - d : 0;
    }
    p.isel = p.aent.empty() ? -1 : std::clamp(p.isel, 0, int(p.aent.size()) - 1);   // (0x2210C0)
    if (std::getenv("SLY3_JHPRINT"))
        for (const JOBHELP::ENT& e : p.aent)
            std::printf("jobhelp3: page %d row %s %d text %d / %d\n", p.page, p.page == 0 ? "job" : "task",
                        p.page == 0 ? static_cast<const JOB3*>(e.p)->oid : static_cast<const TASK3*>(e.p)->oid,
                        p.page == 0 ? IdJobName3(static_cast<const JOB3*>(e.p)) : IdTaskGoal3(static_cast<const TASK3*>(e.p)),
                        p.page == 0 ? -1 : IdTaskHint3(static_cast<const TASK3*>(e.p)));
}

// orig3: 0x00221400: the rows' bars (selected 0x58B + i, else 0x577 + i) and checks (0x595 + i when done)
void UpdateJobHelpLook()
{
    JOBHELP& p = s_jh;
    if (!p.plo || NScreenObjState(p.plo) != 2) return;
    for (size_t i = 0; i < p.aent.size(); ++i)
    {
        JOBHELP::ENT& e = p.aent[i];
        SelectScreenObjPartHandle(p.plo, int(i) == p.isel ? int(i) + 0x58B : int(i) + 0x577, &e.idA);
        bool f = false;
        if (p.page == 0)
        {
            const JOB3* pj = static_cast<const JOB3*>(e.p);
            f = pj->ptaskLast && FTaskDone3(pj->ptaskLast);   // (0x187CD0)
        }
        else if (p.page == 1) f = FTaskDone3(static_cast<const TASK3*>(e.p));   // (0x188A38)
        SelectScreenObjPartHandle(p.plo, f ? int(i) + 0x595 : -1, &e.idB);
    }
}
}  // namespace

// orig3: 0x002214F0
void SetJobHelpPage(int s)
{
    JOBHELP& p = s_jh;
    if (!p.plo) s = -1;
    if (s == p.page) return;
    const int old = p.page;
    if (old == -1) PauseGame(0);   // (0x1A93C8(GAME, -1, 0))
    p.page = s;
    p.tPage = g_clock.tReal;
    switch (s)
    {
    case -1:
        ResumeGame(0);   // (0x1A9420)
        if (p.plo && NScreenObjState(p.plo) > 0) SetScreenObjTimers(p.plo, 1);
        if (p.plo) HideScreenObj(p.plo);
        break;
    case 0:
        p.cMax = 10;
        SetScreenObjParts(p.plo, old == 1 ? 0x575 : 0x56E, 0x570, 0x56F);
        SetScreenObjState(p.plo, 1);
        SetScreenObjTimers(p.plo, 2);
        break;
    case 1:
        // (+0x128 the row chosen on the jobs page (its rows are still the jobs), else the current job SW +0x4044)
        if (old == 0 && p.isel >= 0 && p.isel < int(p.aent.size())) p.pjob = static_cast<const JOB3*>(p.aent[size_t(p.isel)].p);
        else p.pjob = g_tasks3.pjobCur;
        p.fFromJobs = old == 0;
        p.cMax = 4;
        SetScreenObjParts(p.plo, old == 0 ? 0x574 : 0x571, 0x573, 0x572);
        SetScreenObjState(p.plo, 1);
        SetScreenObjTimers(p.plo, 2);
        // (no challenge runs: the part 0x576, "Back" / "more jobs" on the page)
        if (!FChallengeRunning3() && NScreenObjState(p.plo) > 0) SelectScreenObjPart(p.plo, 0x576);
        break;
    case 2:   // (a challenge's page: its rules 0x4BC230 are not ported (challenge3.h); the page shows its texts)
        p.pjob = nullptr;
        p.fFromJobs = false;
        p.cMax = 0;
        SetScreenObjParts(p.plo, 0x639, 0x63A, 0x63B);
        SetScreenObjState(p.plo, 1);
        SetScreenObjTimers(p.plo, 2);
        break;
    default: break;
    }
    BuildJobHelp();
    p.dir = -1;
}

void InitJobHelp(SW* psw)
{
    s_jh = JOBHELP{};
    s_jh.psw = psw;
    // (orig3 0x220DE0: +0x20 0x56D, the world's screen object found by the widget list's start 0x21D770)
    s_jh.plo = psw ? PloFindSwObjectByOid(psw, OID_JOBHELP3) : nullptr;
    if (s_jh.plo)
    {
        s_jh.plo->SetField(0, 0xB0, 1);
        SetScreenObjPauses(s_jh.plo, true);
    }
}
bool FJobHelpShown() { return s_jh.page != -1; }
// orig3: 0x001D48D0's 0x7A: offered with the widget's screen object outside dvd_menu (0x25E150: the world)
bool FJobHelpAvailable3() { return s_jh.plo && s_jh.psw && g_transition.iwrecCur != 0; }
// orig3: 0x001D5228 (the pause menu's Job Help): the event 0x3D, then a job's goals (a challenge's page while one runs),
// else the jobs
void OpenJobHelp3()
{
    if (g_tasks3.pjobCur) SetJobHelpPage(FChallengeRunning3() ? 2 : 1);
    else SetJobHelpPage(0);
}

// orig3: 0x00220E80
void UpdateJobHelp(SW* psw)
{
    JOBHELP& p = s_jh;
    p.psw = psw;
    if (p.page == -1 || !p.plo) return;
    if (GrfbtnTakePressed(0x800)) { SetJobHelpPage(-1); return; }
    switch (p.page)
    {
    case 0:
        if (GrfbtnTakePressed(BtnMenuBack())) { SetJobHelpPage(-1); return; }
        if (!p.aent.empty() && GrfbtnTakePressed(0xF0 & ~BtnMenuBack())) { SetJobHelpPage(1); return; }
        break;
    case 1:
        if (!p.fFromJobs && GrfbtnTakePressed(BtnMenuBack())) { SetJobHelpPage(-1); return; }
        if (!FChallengeRunning3() && GrfbtnTakePressed(0xF0)) { SetJobHelpPage(0); return; }
        break;
    case 2:
        if (GrfbtnTakePressed(BtnMenuBack())) { SetJobHelpPage(-1); return; }
        break;
    default: break;
    }
    // (PC menus) the mouse: on the jobs page the row under the cursor is selected when the cursor moves onto it,
    // and a click opens it (as Cross / right); on a job's page a click on "< more jobs" goes back to the jobs (as
    // left). The wheel steps as the d-pad, the right button goes back (pcinput.cpp).
    if (float xc = 0, yc = 0; FMenuCursor(&xc, &yc) && NScreenObjState(p.plo) == 2)
    {
        if (p.page == 0)
        {
            for (int i = 0; i < int(p.aent.size()) && i < 10; ++i)
            {
                const JHROW& r = s_ajhrow[i];
                if (g_frameJoy - r.frame > 8) continue;   // (not drawn lately)
                const float yTop = r.y / 1.1f + 224.0f - 6.0f, xLeft = r.x + 320.0f - 45.0f;
                if (xc < xLeft || xc >= 600.0f || yc < yTop || yc >= yTop + 35.0f / 1.1f) continue;
                SetMenuMouseTarget();
                if ((FMenuCursorMoved() || FMenuClick()) && i != p.isel)
                {
                    p.isel = i;
                    PsndStartSound(0x35);
                }
                if (FMenuClick()) { SetJobHelpPage(1); return; }
                break;
            }
        }
        else if (p.page == 1 && xc >= 60.0f && xc < 230.0f && yc >= 400.0f && yc < 440.0f)
        {
            SetMenuMouseTarget();
            if (FMenuClick()) { SetJobHelpPage(0); return; }
        }
    }
    // orig3 0x0021EC30 / the stick's slot 14 (the d-pad as the stick)
    float x = g_joy.xLeft, y = g_joy.yLeft;
    const uint32_t grf = GrfbtnHeld();
    if (grf & 0x1000) y = 1;
    if (grf & 0x4000) y = -1;
    if (grf & 0x8000) x = -1;
    if (grf & 0x2000) x = 1;
    const float g = std::sqrt(x * x + y * y);
    int n = p.dir;
    if (p.dir == -1) { if (g > 0.8f) n = int(std::atan2(y, x) * 1.2732395f + 8.5f) % 8; }
    else if (g < 0.5f) n = -1;
    if (n != p.dir)
    {
        p.dir = n;
        switch (n)
        {
        case 0: if (p.page == 0 && !p.aent.empty()) SetJobHelpPage(1); break;
        case 4: if (p.page == 1 && !FChallengeRunning3()) SetJobHelpPage(0); break;
        case 1: case 2: case 3: if (p.isel > 0) { --p.isel; PsndStartSound(0x35); } break;
        case 5: case 6: case 7: if (p.isel < int(p.aent.size()) - 1) { ++p.isel; PsndStartSound(0x35); } break;
        default: break;
        }
    }
    UpdateJobHelpLook();
}

void NoteJobHelpText(int kind, int id, float x, float y, float size)
{
    if (s_jh.page == -1 || kind != 1 || id < STR_ROW0 || id > STR_ROW0 + 9) return;
    JHROW& r = s_ajhrow[id - STR_ROW0];
    if (std::getenv("SLY2N_JHPRINT") && r.frame != g_frameJoy) std::printf("jobhelp: row %d at %.1f %.1f size %.1f\n", id - STR_ROW0, x, y, size);
    r = JHROW{x, y, size, g_frameJoy};
}

// orig3: 0x00222488 (1449 the episode's name: 0x222410 of the current episode 0x4798A0), 0x00222588 / 0x002224E0 (1450 /
// 1451 the job shown's name / description), 0x00222630 (1452..1461 the rows' texts), 0x00222690 (1462..1465 the goals'
// hints)
int IdJobHelpText(int id)
{
    const JOBHELP& p = s_jh;
    if (p.page == -1) return -1;
    if (id == 1450) return IdJobName3(p.pjob);
    if (id == 1451) return IdJobDesc3(p.pjob);
    const bool fGoal = id >= STR_GOAL0 && id <= STR_GOAL0 + 3;
    if (!fGoal && !(id >= STR_ROW0 && id <= STR_ROW0 + 9)) return -1;
    const size_t i = size_t(id - (fGoal ? STR_GOAL0 : STR_ROW0));
    if (i >= p.aent.size() || (fGoal && p.page != 1)) return -1;
    if (p.page == 0) return IdJobName3(static_cast<const JOB3*>(p.aent[i].p));
    const TASK3* pt = static_cast<const TASK3*>(p.aent[i].p);
    return fGoal ? IdTaskHint3(pt) : IdTaskGoal3(pt);
}

std::string StrJobHelpScript(int id)
{
    const JOBHELP& p = s_jh;
    const SW* psw = p.psw;
    if (id == 1449)
    {
        static const int s_aid[9] = {0xAA, 0xA3, 0xAB, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9};
        const int iep = IepisodeMenuCur3();
        return iep >= 0 && iep < 9 ? StrText3(psw, IdText(s_aid[iep])) : std::string();
    }
    if (p.page == -1) return "";
    const int idText = IdJobHelpText(id);
    return idText != -1 ? StrText3(psw, idText) : "";
}

// (debug harness, autoplay.cpp: the buy page's selected item (-1: another page / none) and its message (-1 none,
// 0 the confirmation, 1 too few coins))
int ShopItemSelected(int* pmsg)
{
    if (pmsg) *pmsg = s_shop.msg;
    return s_shop.page == 0 ? s_shop.itemBuy : -1;
}
