// ShadowNet Cross-Saves on the data access pages (cloudsave.h).
#include "cloudsave.h"

#include "disc.h"
#include "frontend.h"
#include "porttext.h"
#include "region.h"
#include "savedata.h"
#include "sound.h"
#include "screen3.h"
#include "epmenu3.h"
#include "sw.h"
#include "../platform/platform.h"

#include "shadownet/crosssave.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace cloudsave
{
namespace
{
using namespace shadownet::crosssave;

enum class STEP { None, Wait, Menu, AskUpload, AskDownload, Message };
STEP s_step = STEP::None;
int s_islot = -1;        // the upload's slot (-1: Cross-Saves, a download)
int s_islotSel = -1;     // (Cross-Saves) the selected slot's game, offered for an upload (-1: an empty slot)
int s_revision = 0;      // the cloud save's revision the player saw (0: none)
int s_islotTarget = -1;  // the download's slot
Meta s_meta;
std::string s_text;

Session& session()
{
    static Session s("sly3", cane::userDirectory());
    return s;
}

std::string StrFill(PTX ptx, int a, int b)
{
    char ach[512];
    std::snprintf(ach, sizeof(ach), StrPort(ptx).c_str(), a, b);
    return ach;
}
// "Save 4 (page 2)": the slot as the pages show it
std::string StrSlotFill(PTX ptx, int islot) { return StrFill(ptx, islot + 1, islot / kSlotsPerPage + 1); }

// the cloud save in the game's words: its episode and percent as the slots show them (another platform's Sly 3 wrote
// the same fields), else its summary; the date, platform and version below
std::string StrMeta(const Meta& m)
{
    std::string line;
    const auto& p = m.progress;
    if (p.contains("episode") && p["episode"].is_number_integer() && p.contains("percent") && p["percent"].is_number_integer())
    {
        // (menu.cpp FStrMenuScript3's slot rows: the episode's name 0x222410, the percent)
        static const int s_aid[9] = {0xAA, 0xA3, 0xAB, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9};
        const int iep = std::clamp(p["episode"].get<int>(), 0, 8);
        char ach[64];
        std::snprintf(ach, sizeof(ach), "%d%%", std::clamp(p["percent"].get<int>(), 0, 100));
        line = StrText3(g_psw, s_aid[iep]) + " : " + ach;
    }
    else line = StrToGameText(m.summary);
    std::string detail = shadownet::formatTime(m.uploadedAt);
    if (!m.platform.empty()) detail += "   " + m.platform;
    if (!m.version.empty()) detail += " " + m.version;
    return line + "\n" + StrToGameText(detail);
}

std::string StrOutcome(Outcome o)
{
    switch (o)
    {
    case Outcome::NoSave: return StrPort(PTX_CloudNoSave);
    case Outcome::Network: return StrPort(PTX_CloudNetwork);
    case Outcome::SignedOut: return StrPort(PTX_CloudSignIn);
    case Outcome::Unverified: return StrPort(PTX_CloudVerify);
    case Outcome::Unavailable: return StrPort(PTX_CloudOfficial);
    case Outcome::Unreadable: return StrPort(PTX_CloudUnreadable);
    case Outcome::WriteFailed: return StrPort(PTX_CloudWriteFailed);
    default: return StrPort(PTX_CloudFailed);
    }
}

void Message(const std::string& text)
{
    s_step = STEP::Message;
    s_text = text;
}
void Wait()
{
    s_step = STEP::Wait;
    s_text = StrPort(PTX_CloudWait);
}
void AskUpload()
{
    s_step = STEP::AskUpload;
    s_text = s_meta.exists ? StrPort(PTX_CloudReplace) + "\n" + StrMeta(s_meta) + "\n" + StrPort(PTX_CloudUploadAsk) : StrPort(PTX_CloudUploadAsk);
}

// the first slot without a game (a slot's record with no play time is empty, as the pages show it: "New Game" / "Empty")
int IslotFree()
{
    for (int i = 0; i < kSlotMax; ++i)
    {
        const CRef r = RefProgressOfSlot(i, {"dt"});
        if (!g_aslot[i].fFile || r.m_tagk != TAGK_F32 || r.m_g == 0.0f) return i;
    }
    return -1;
}

// the slot's game for the cloud: the summary the launcher shows (English) and the fields the games show in their words
void Describe(int islot, std::string& summary, shadownet::json& progress, int64_t& savedAt)
{
    const GAMESAVE& gs = g_aslot[islot].save;
    const CRef r = RefProgressOfSlot(islot, {"episodeCurrent"});   // (as the slot rows show it)
    const int iep = std::clamp(r.m_tagk == TAGK_S32 ? r.m_n : 0, 0, 8), pct = NGamePercent3(gs);
    summary = "Episode " + std::to_string(iep) + " - " + std::to_string(pct) + "%";
    progress = {{"percent", pct}, {"episode", iep}};
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(cane::path(g_aslot[islot].path), ec);
    savedAt = ec ? int64_t(std::time(nullptr)) : shadownet::saves::unixTime(t);
}
}  // namespace

uint32_t BtnUpload() { return g_disc.Region() == DISCREGION::Japan ? 0x10 : 0x80; }
const char* SzUploadGlyph() { return g_disc.Region() == DISCREGION::Japan ? "&2T&." : "&2S&."; }
std::string StrHint() { return "&2_&." + StrPort(PTX_GlyphSep) + StrPort(PTX_CrossSaves); }

void Start(int islot, int islotSelected)
{
    s_islot = islot;
    s_islotSel = islotSelected;
    s_revision = 0;
    s_meta = Meta{};
    if (const Outcome o = session().readiness(); o != Outcome::Ok)
    {
        std::printf("shadownet: cross-saves not available (%d)\n", int(o));
        Message(StrOutcome(o));
        return;
    }
    Wait();
    session().fetchMeta();
}

bool FOpen() { return s_step != STEP::None; }

bool FUpdate(bool fYes, bool fNo, bool fAlt)
{
    if (s_step == STEP::None) return false;
    if (s_step == STEP::Wait)
    {
        Result r;
        if (!session().poll(r))
        {
            if (!fNo) return true;
            // (Back while waiting: the request is dropped, its result ignored)
            session().cancel();
            s_step = STEP::None;
            s_text.clear();
            return false;
        }
        if (!r.message.empty()) std::printf("shadownet: %s\n", r.message.c_str());
        switch (r.op)
        {
        case Op::Meta:
            if (!r.ok()) { Message(StrOutcome(r.outcome)); break; }
            s_meta = r.meta;
            if (s_islot >= 0)
            {
                s_revision = s_meta.exists ? s_meta.revision : 0;
                AskUpload();
            }
            else
            {
                // Cross-Saves: the cloud save and where it would go (Yes downloads it), or that there is none; Select
                // uploads the selected slot's game instead
                s_step = STEP::Menu;
                if (!s_meta.exists) s_text = StrPort(PTX_CloudNoSave);
                else
                {
                    s_islotTarget = IslotFree();
                    s_text = StrPort(PTX_CloudSave) + "\n" + StrMeta(s_meta) + "\n" +
                             (s_islotTarget >= 0 ? StrSlotFill(PTX_CloudDownloadAsk, s_islotTarget) : StrPort(PTX_CloudSlotsFull));
                    if (s_islotTarget < 0) s_islotTarget = 0;   // (all 30 in use: over Save 1, as the warning says; a backup kept)
                }
            }
            break;
        case Op::Upload:
            if (r.outcome == Outcome::Conflict)
            {
                // (the cloud save changed since the player saw it: shown again)
                s_meta = r.meta;
                s_revision = s_meta.revision;
                AskUpload();
            }
            else Message(r.ok() ? StrPort(PTX_CloudUploaded) : StrOutcome(r.outcome));
            if (r.ok()) std::printf("shadownet: save %d uploaded (revision %d)\n", s_islot + 1, r.meta.revision);
            break;
        case Op::Download:
            if (r.ok())
            {
                ReloadSaveSlot(r.slot);
                std::printf("shadownet: the cloud save downloaded into save %d\n", r.slot + 1);
                Message(StrSlotFill(PTX_CloudDownloaded, r.slot));
            }
            else Message(StrOutcome(r.outcome));
            break;
        default: Message(StrPort(PTX_CloudFailed)); break;
        }
        return true;
    }
    if (fAlt && s_step == STEP::Menu && s_islotSel >= 0)
    {
        // (Cross-Saves' Upload to Cloud: the selected slot's game over the cloud save just shown)
        s_islot = s_islotSel;
        s_revision = s_meta.exists ? s_meta.revision : 0;
        AskUpload();
        return true;
    }
    if (!fYes && !fNo) return true;
    if (fYes && s_step == STEP::AskUpload)
    {
        std::string summary;
        shadownet::json progress;
        int64_t savedAt = 0;
        Describe(s_islot, summary, progress, savedAt);
        Wait();
        session().upload(s_islot, summary, progress, savedAt, s_revision);
        return true;
    }
    if (fYes && (s_step == STEP::AskDownload || (s_step == STEP::Menu && s_meta.exists)))
    {
        Wait();
        session().download(s_islotTarget, s_meta);
        return true;
    }
    // (No, or OK on a message)
    s_step = STEP::None;
    s_text.clear();
    return false;
}

std::string StrMessage() { return s_text; }
std::string StrPrompt()
{
    // (the card's buttons, as screen3.cpp's card prompts: Square yes / OK, Triangle no; Select uploads)
    const std::string strYes = StrText3(g_psw, 0x45), strNo = StrText3(g_psw, 0x46), strOk = StrText3(g_psw, 0x47);
    const std::string strUpload = s_islotSel >= 0 ? "       " + StrPort(PTX_CloudUpload) + " : &2_&." : "";
    switch (s_step)
    {
    case STEP::Menu:
        if (!s_meta.exists) return "&2S&. : " + strOk + strUpload;
        return "&2S&. : " + strYes + "       " + strNo + " : &2T&." + strUpload;
    case STEP::AskUpload: case STEP::AskDownload: return "&2S&. : " + strYes + "       " + strNo + " : &2T&.";
    case STEP::Message: return "&2S&.: " + strOk;
    default: return "";
    }
}
int NPrompt()
{
    switch (s_step)
    {
    case STEP::Menu: case STEP::AskUpload: case STEP::AskDownload: return 2;
    case STEP::Message: return 1;
    default: return 0;
    }
}
}  // namespace cloudsave
