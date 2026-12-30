#pragma once
// The ShadowNet page of the Switch's launcher, in the look of its Mods page (mods.h): sign in or create an account with
// the console's keyboard, each game's cloud save, the leaderboards of Bentley's Hackpack, the trophies, sign out. What it
// knows, asks and says is launcher/shadownet_account.h and launcher/trophy_list.h, the same as on the other platforms.
//
// Nothing is asked before the page is opened, and a page or a game never waits for an answer: launcher.cpp ends what is
// under way (shadownet::spy::refuse) before it goes on. A password is kept only until it is sent or the page is left.
#include "mods.h"
#include "../../../launcher/shadownet_account.h"

#include <array>
#include <map>
#include <string>
#include <vector>

namespace CaneSwitch
{
class ShadowNetPage : public cane::ShadowNetAccount
{
public:
    explicit ShadowNetPage(const cane::fs::path& base)
        : ShadowNetAccount(base / "shadownet", Folders(base)), m_trophies(Folders(base), m_client)
    {
    }
    ~ShadowNetPage()
    {
        Wipe();
        for (const auto& [name, texture] : m_icons) if (texture) glDeleteTextures(1, &texture);
    }
    ShadowNetPage(const ShadowNetPage&) = delete;
    ShadowNetPage& operator=(const ShadowNetPage&) = delete;

    // Until the player goes back (true) or closes SafeHouse (false).
    bool Run(Ui& ui)
    {
        Open();
        while (ui.Begin())
        {
            const bool stay = Frame(ui.Pressed());
            ui.End();
            if (m_typing >= 0) Type();
            if (stay) continue;
            Wipe();
            clearMessages();
            return true;
        }
        return false;
    }

protected:
    enum Tab { Saves, Boards, Trophies, Account, kTabs };
    enum Field { Tag, Password, Repeat, kFields };
    static constexpr int kRows = 6, kBoardRows = 10, kTrophyRows = 5;

    static cane::GameFolders Folders(const cane::fs::path& base)
    {
        return {[base](cane::GameId id) { return base / "user" / cane::game(id).key; },
                [base](cane::GameId id) { return base / cane::game(id).key; }};
    }

    void Open()
    {
        loadLocal();
        checkAccount();
        m_trophies.load(m_signedIn);   // (signed in: each game's trophies synced with the account)
        if (m_signedIn) OpenTab(m_tab);
    }
    void OpenTab(int tab)
    {
        m_tab = tab;
        m_choosing = false;
        if (tab == Saves) loadSaves();
        if (tab == Boards) ShowBoard();
    }

    bool Frame(u64 pressed)
    {
        poll();
        m_trophies.poll();
        ImGui::GetForegroundDrawList()->AddRectFilled({0, 0}, {1280, 720}, IM_COL32(14, 20, 32, 255));
        if (m_ask != Op::None) return Ask(pressed);
        if (m_signedIn) return m_choosing ? ChooseSave(pressed) : SignedIn(pressed);
        return m_listing ? TrophiesHere(pressed) : SignedOut(pressed);
    }

    void finished(Op op, const R& r) override
    {
        m_ask = Op::None;
        if (!r.ok())
        {
            // the cloud save changed meanwhile: the new one is shown, and the player asked again
            if (op == Op::Upload && r.error.code == "save_conflict") m_ask = Op::Upload;
            return;
        }
        if (op == Op::Upload) m_choosing = false;
        if (op != Op::SignIn && op != Op::Register) return;
        Wipe();
        m_creating = m_listing = false;
        m_row = 0;
        m_trophies.load(true);
        m_checked = true;   // (the account was just checked)
        m_lastCheck = std::chrono::steady_clock::now();
        OpenTab(Saves);
    }

    // ---- pieces
    using Button = Mods::Button;
    static constexpr ImU32 kInk = Mods::kInk, kMuted = Mods::kMuted, kAmber = Mods::kAmber, kGreen = Mods::kGreen,
                           kAlert = Mods::kAlert, kCard = Mods::kCard;
    static void Label(float x, float y, float width, float size, ImU32 color, const std::string& text, bool center = false)
    {
        Mods::Label(x, y, width, size, color, text, center);
    }
    static float Width(float size, const std::string& text) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text.c_str()).x; }
    static void Right(float right, float y, float width, float size, ImU32 color, const std::string& text)
    {
        Label(right - std::min(width, Width(size, text)), y, width, size, color, text);
    }
    static void Card(float x, float y, float w, float h, bool focus = false)
    {
        auto* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled({x, y}, {x + w, y + h}, focus ? IM_COL32(57, 57, 59, 255) : kCard, 9);
        if (focus) dl->AddRect({x, y}, {x + w, y + h}, kAmber, 9, 0, 2);
    }
    static void PoweredBy() { Right(1224, 48, 400, 19, kMuted, "powered by WarriorSpy"); }
    // The line above the buttons: the error, the good news, or that something is under way
    void Message(const char* under_way = nullptr) const
    {
        if (!m_error.empty()) Label(56, 599, 1168, 19, kAlert, m_error, true);
        else if (busy() || under_way) Label(56, 599, 1168, 19, kMuted, busy() ? "Working..." : under_way, true);
        else if (!m_notice.empty()) Label(56, 599, 1168, 19, kGreen, m_notice, true);
    }
    // One button of the line at the bottom: drawn, and whether it was used (its key, or a finger)
    static bool Use(u64 pressed, u64 key, const Button& button, const char* text, bool enabled, bool primary = false, ImU32 color = kInk)
    {
        button.Draw(text, primary && enabled, enabled ? color : IM_COL32(94, 104, 122, 255));
        return enabled && ((pressed & key) || button.Touched());
    }

    // ---- signed out
    void Wipe()
    {
        for (auto& text : m_text)
            for (volatile char& c : text) c = 0;
    }
    // The console's keyboard for one of the fields (between two frames: it takes the screen)
    void Type()
    {
        const int field = std::exchange(m_typing, -1);
        const bool password = field != Tag;
        SwkbdConfig keyboard;
        if (R_FAILED(swkbdCreate(&keyboard, 0))) return;
        if (password) swkbdConfigMakePresetPassword(&keyboard);
        else
        {
            swkbdConfigMakePresetDefault(&keyboard);
            swkbdConfigSetType(&keyboard, SwkbdType_QWERTY);
            swkbdConfigSetKeySetDisableBitmask(&keyboard, SwkbdKeyDisableBitmask_Space | SwkbdKeyDisableBitmask_At |
                                               SwkbdKeyDisableBitmask_Percent | SwkbdKeyDisableBitmask_ForwardSlash | SwkbdKeyDisableBitmask_Backslash);
            swkbdConfigSetInitialText(&keyboard, m_text[Tag].data());
        }
        swkbdConfigSetHeaderText(&keyboard, field == Tag ? "ThiefTag" : field == Password ? "Password" : "Repeat the password");
        swkbdConfigSetGuideText(&keyboard, field == Tag ? "3 to 16 letters or digits" : "8 to 30 characters");
        swkbdConfigSetStringLenMin(&keyboard, field == Tag ? 3 : 8);
        swkbdConfigSetStringLenMax(&keyboard, field == Tag ? 16 : 30);
        std::array<char, 128> typed{};
        if (R_SUCCEEDED(swkbdShow(&keyboard, typed.data(), typed.size())) && typed[0])
        {
            m_text[size_t(field)] = {};
            std::snprintf(m_text[size_t(field)].data(), m_text[size_t(field)].size(), "%s", typed.data());
            m_row = std::min(m_row + 1, Last());
        }
        for (volatile char& c : typed) c = 0;
        swkbdClose(&keyboard);
        clearMessages();
    }
    int Last() const { return m_creating ? int(kFields) : int(Repeat); }   // (the button under the fields)
    bool SignedOut(u64 pressed)
    {
        Label(56, 34, 640, 36, kInk, "ShadowNet");
        PoweredBy();
        Label(56, 88, 1168, 20, kMuted, "Your SafeHouse account: Cross-Saves and trophies on all your devices, and the leaderboards of Bentley's Hackpack.");

        Card(56, 134, 642, 446);
        Label(84, 156, 586, 25, kInk, m_creating ? "Create your ShadowNet account" : "Sign in to ShadowNet");
        const int before = m_row;
        if (pressed & HidNpadButton_AnyUp) m_row = std::max(0, m_row - 1);
        if (pressed & HidNpadButton_AnyDown) m_row = std::min(Last(), m_row + 1);
        bool activate = (pressed & HidNpadButton_A) && m_row == before;
        static constexpr const char* kLabels[kFields] = {"ThiefTag", "Password", "Repeat the password"};
        for (int i = 0; i < Last(); ++i)
        {
            const Button row{84, 206.0f + float(i) * 74.0f, 586, 64};
            if (row.Touched()) m_row = i, activate = true;
            Card(row.x, row.y, row.w, row.h, i == m_row);
            Label(row.x + 20, row.y + 21, 210, 20, i == m_row ? kAmber : kInk, kLabels[i]);
            const char* text = m_text[size_t(i)].data();
            if (*text) Label(row.x + 240, row.y + 20, row.w - 260, 22, kInk, i == Tag ? std::string(text) : std::string(std::strlen(text), '*'));
            else Label(row.x + 240, row.y + 21, row.w - 260, 19, kMuted, i == Tag ? "3 to 16 letters or digits" : "8 to 30 characters");
        }
        const bool same = !m_creating || !std::strcmp(m_text[Password].data(), m_text[Repeat].data());
        const bool ready = m_text[Tag][0] && m_text[Password][0] && (same || !m_text[Repeat][0]) && (!m_creating || m_text[Repeat][0]);
        const Button go{84, 206.0f + float(Last()) * 74.0f, 586, 56};
        if (go.Touched()) m_row = Last(), activate = true;
        go.Draw(m_creating ? "Create account" : "Sign in", ready && !busy(), kMuted);
        if (m_row == Last()) ImGui::GetForegroundDrawList()->AddRect({go.x - 4, go.y - 4}, {go.x + go.w + 4, go.y + go.h + 4}, kAmber, 11, 0, 2);
        const float under = go.y + go.h + 14;
        if (!same && m_text[Repeat][0]) Label(84, under, 586, 19, kAlert, "The passwords do not match.");
        else if (m_creating) Mods::Paragraph(84, under, 586, 2, kMuted, "Keep your password safe: ShadowNet cannot send you a new one yet.");

        Card(730, 134, 494, 446);
        Label(758, 156, 438, 22, kAmber, "Trophies on this device");
        float y = 204;
        for (const auto& game : m_trophies.games())
        {
            Label(758, y, 280, 20, kInk, cane::game(game.id).shortName);
            Right(1196, y, 160, 20, kMuted, cane::trf("%d of %d", m_trophies.earnedCount(game), int(game.trophies.size())));
            y += 34;
        }
        Mods::Paragraph(758, 372, 438, 6, kMuted, "ShadowNet is optional: every game works without an account. Your saves stay on this device until "
                                                  "you upload them, your trophies until you sign in.");
        Message();

        const bool back = Use(pressed, HidNpadButton_B, {1032, 628, 192}, "(B)  Back", true);
        if (Use(pressed, HidNpadButton_X, {286, 628, 300}, m_creating ? "(X)  Sign in instead" : "(X)  Create account", !busy()))
        {
            m_creating = !m_creating;
            m_row = 0;
            Wipe();
            clearMessages();
            return true;
        }
        if (Use(pressed, HidNpadButton_Y, {602, 628, 214}, "(Y)  Trophies", !m_trophies.games().empty()))
        {
            clearMessages();
            m_listing = true;
            return true;
        }
        const Button choose{56, 628, 214};
        choose.Draw(m_row == Last() ? "(A)  Send" : "(A)  Type", true);
        activate = activate || choose.Touched();
        if (activate && !busy())
        {
            if (m_row < Last()) m_typing = m_row;
            else if (ready) m_creating ? createAccount(m_text[Tag].data(), m_text[Password].data()) : signIn(m_text[Tag].data(), m_text[Password].data());
        }
        return !back;
    }
    bool TrophiesHere(u64 pressed)
    {
        Label(56, 34, 640, 36, kInk, "Trophies on this device");
        PoweredBy();
        TrophyPage(pressed);
        if (Use(pressed, HidNpadButton_B, {1032, 628, 192}, "(B)  Back", true)) m_listing = false;
        return true;
    }

    // ---- signed in
    bool SignedIn(u64 pressed)
    {
        Label(56, 34, 560, 36, kInk, "ShadowNet");
        Right(1224, 42, 560, 24, kAmber, m_account.value("thieftag", ""));
        static constexpr const char* kNames[kTabs] = {"Cross-Saves", "Leaderboards", "Trophies", "Account"};
        int tab = m_tab;
        if (pressed & HidNpadButton_L) tab = (tab + kTabs - 1) % kTabs;
        if (pressed & HidNpadButton_R) tab = (tab + 1) % kTabs;
        Label(56, 98, 40, 20, kMuted, "(L)");
        Right(1224, 98, 40, 20, kMuted, "(R)");
        for (int i = 0; i < kTabs; ++i)
        {
            const Button button{101.0f + float(i) * 272.0f, 86, 262, 44};
            if (button.Touched()) tab = i;
            button.Draw(kNames[i], i == tab);
        }
        if (tab != m_tab)
        {
            clearMessages();
            OpenTab(tab);
            pressed = 0;
        }
        switch (m_tab)
        {
        case Saves: SavesTab(pressed); break;
        case Boards: BoardsTab(pressed); break;
        case Trophies: TrophyPage(pressed); break;
        default: AccountTab(pressed); break;
        }
        return !Use(pressed, HidNpadButton_B, {1032, 628, 192}, "(B)  Back", true);
    }

    void SavesTab(u64 pressed)
    {
        const auto rows = gameRows();
        const int count = int(rows.size());
        if (pressed & HidNpadButton_AnyUp) m_game = (m_game + count - 1) % count;
        if (pressed & HidNpadButton_AnyDown) m_game = (m_game + 1) % count;
        for (int i = 0; i < count; ++i)
        {
            const Button row{56, 150.0f + float(i) * 82.0f, 642, 74};
            if (row.Touched()) m_game = i;
            const std::string key = rows[size_t(i)].key;
            const auto cloud = m_cloud.find(key);
            Card(row.x, row.y, row.w, row.h, i == m_game);
            Label(row.x + 20, row.y + 13, 602, 22, i == m_game ? kAmber : kInk, cane::game(rows[size_t(i)].id).title);
            Label(row.x + 20, row.y + 43, 602, 18, kMuted, cloud == m_cloud.end() ? NoCloud() : Summary(cloud->second));
        }
        const auto& row = rows[size_t(m_game)];
        const std::string key = row.key;
        const auto cloud = m_cloud.find(key);
        const int here = int(m_local[key].size());   // (its saves on this device)
        const bool has = cloud != m_cloud.end(), free = !busy() && m_savesLoaded;
        Card(730, 150, 494, 430);
        Label(758, 172, 438, 24, kInk, cane::game(row.id).shortName);
        if (has)
        {
            Mods::Paragraph(758, 222, 438, 2, kInk, Summary(cloud->second));
            Mods::Paragraph(758, 288, 438, 3, kMuted, cloudLine(cloud->second));
        }
        else Label(758, 222, 438, 20, kMuted, NoCloud());
        Mods::Paragraph(758, 396, 438, 2, kMuted, here ? cane::trf("Local saves on this device: %d", here) : "No local saves on this device");
        if (Use(pressed, HidNpadButton_Minus, {758, 508, 438}, "(-)  Refresh", !busy() && !m_savesLoading))
        {
            clearMessages();
            loadSaves();
        }
        Message(m_savesLoading ? "Loading..." : nullptr);

        const bool upload = Use(pressed, HidNpadButton_A, {56, 628, 290}, "(A)  Upload a save", free && here, true);
        const bool download = Use(pressed, HidNpadButton_X, {362, 628, 214}, "(X)  Download", free && has);
        const bool remove = Use(pressed, HidNpadButton_Y, {592, 628, 300}, "(Y)  Delete cloud save", free && has, false, kAlert);
        if (!upload && !download && !remove) return;
        clearMessages();
        m_saveGame = key;
        m_uploadSlot = 0;
        m_choosing = upload;
        if (!upload) m_ask = download ? Op::Download : Op::DeleteSave;
    }
    const char* NoCloud() const { return m_savesLoading ? "Loading..." : m_savesLoaded ? "No cloud save" : "Cloud save not checked yet"; }
    static std::string Summary(const json& save)
    {
        const std::string summary = save.value("summary", "");
        return summary.empty() ? "Cloud save" : summary;
    }

    // the saves of m_saveGame on this device: which one goes to the cloud
    bool ChooseSave(u64 pressed)
    {
        const auto& local = m_local[m_saveGame];
        const int count = int(local.size());
        Label(56, 34, 1168, 36, kInk, cane::trf("Upload a %s save", cane::game(*cane::gameFromKey(m_saveGame)).shortName));
        Label(56, 92, 1168, 20, kMuted, "Choose the save to upload. Each game has one cloud save.");
        if (pressed & HidNpadButton_AnyUp) m_uploadSlot = (m_uploadSlot + count - 1) % count;
        if (pressed & HidNpadButton_AnyDown) m_uploadSlot = (m_uploadSlot + 1) % count;
        const int page = m_uploadSlot / kRows;
        const bool prev = Use(pressed, HidNpadButton_L, {592, 628, 200}, "(L)  Previous", page > 0);
        const bool next = Use(pressed, HidNpadButton_R, {808, 628, 200}, "(R)  Next", (page + 1) * kRows < count);
        if (prev) m_uploadSlot -= kRows;
        if (next) m_uploadSlot = std::min(count - 1, m_uploadSlot + kRows);
        const int first = m_uploadSlot / kRows * kRows;
        bool chosen = false;
        for (int i = first; i < std::min(first + kRows, count); ++i)
        {
            const auto& slot = local[size_t(i)];
            const Button row{56, 138.0f + float(i - first) * 74.0f, 1168, 66};
            if (row.Touched()) chosen = m_uploadSlot == i, m_uploadSlot = i;   // (a second tap takes it)
            const bool focus = i == m_uploadSlot;
            Card(row.x, row.y, row.w, row.h, focus);
            Label(row.x + 20, row.y + 22, 220, 22, focus ? kAmber : kInk, localName(m_saveGame, slot));
            Label(row.x + 250, row.y + 22, 640, 21, kInk, slot.summary);
            Right(row.x + row.w - 20, row.y + 23, 250, 19, kMuted, shadownet::formatTime(slot.modified));
        }
        Message();
        const bool upload = Use(pressed, HidNpadButton_A, {56, 628, 214}, "(A)  Upload", !busy(), true) || (chosen && !busy());
        if (upload)
        {
            if (m_cloud.count(m_saveGame)) m_ask = Op::Upload;
            else this->upload();
        }
        else if (Use(pressed, HidNpadButton_B, {1032, 628, 192}, "(B)  Back", true)) m_choosing = false;
        return true;
    }

    // "Replace / download / delete?" over an empty page
    bool Ask(u64 pressed)
    {
        const std::string game = cane::game(*cane::gameFromKey(m_saveGame)).shortName;
        const auto cloud = m_cloud.find(m_saveGame);
        const int slot = m_ask == Op::Download ? FreeSlot() : 0;
        Card(200, 134, 880, 446);
        std::string title, more;
        const char* yes = "";
        switch (m_ask)
        {
        case Op::Upload:
            title = "Replace the " + game + " cloud save?";
            more = "This replaces your cloud save with " + localName(m_saveGame, m_local[m_saveGame][size_t(m_uploadSlot)]) + " of this device.";
            yes = "(A)  Replace";
            break;
        case Op::Download:
            title = "Download the " + game + " cloud save?";
            more = slot >= 0 ? cane::trf("It goes into %s, a free slot: none of your saves is replaced.", slotName(m_saveGame, slot).c_str())
                             : cane::trf("All 30 save slots are in use: this overwrites %s (a backup copy is kept). Delete another save in the game first "
                                         "to keep it.", slotName(m_saveGame, 0).c_str());
            yes = "(A)  Download";
            break;
        default:
            title = "Delete the " + game + " cloud save?";
            more = "Only the cloud copy is deleted; the saves on your devices stay.";
            yes = "(A)  Delete";
            break;
        }
        const bool careful = m_ask != Op::Download || slot < 0;
        Label(240, 166, 800, 30, careful ? kAlert : kInk, title);
        if (cloud != m_cloud.end())
        {
            Card(240, 222, 800, 92);
            ImGui::GetForegroundDrawList()->AddRect({240, 222}, {1040, 314}, IM_COL32(83, 98, 121, 255), 9);
            Label(264, 238, 752, 22, kInk, Summary(cloud->second));
            Label(264, 274, 752, 18, kMuted, cloudLine(cloud->second));
        }
        Mods::Paragraph(240, 344, 800, 3, kInk, more);
        if (!m_error.empty()) Label(240, 446, 800, 19, kAlert, m_error);
        else if (busy()) Label(240, 446, 800, 19, kMuted, "Working...");
        const bool go = Use(pressed, HidNpadButton_A, {240, 500, 300}, yes, !busy() && cloud != m_cloud.end(), !careful, careful ? kAlert : kInk);
        const bool cancel = Use(pressed, HidNpadButton_B, {740, 500, 300}, "(B)  Cancel", true, careful);
        if (cancel) m_ask = Op::None, m_error.clear();   // (also while the server is asked: its answer is then shown on the page)
        else if (go) m_ask == Op::Upload ? upload() : m_ask == Op::Download ? download() : deleteSave();
        return true;
    }
    int FreeSlot() const { return shadownet::saves::freeSlot(m_saveGame, m_folders.user(*cane::gameFromKey(m_saveGame))); }

    // ---- leaderboards
    void ShowBoard()
    {
        m_boardOffset = m_boardTop = 0;
        clearMessages();
        loadBoard();
    }
    void BoardsTab(u64 pressed)
    {
        static constexpr const char* kViews[] = {"Global", "Friends", "Around me"};
        const int stage = m_boardStage;
        const bool arcade = Use(pressed, HidNpadButton_X, {56, 144, 300, 46}, (std::string("(X)  ") + kArcadeNames[m_boardArcade]).c_str(), true);
        const Button less{372, 144, 52, 46}, more{580, 144, 52, 46};
        if ((pressed & HidNpadButton_AnyLeft) || less.Touched()) m_boardStage = (m_boardStage + shadownet::kStages - 1) % shadownet::kStages;
        if ((pressed & HidNpadButton_AnyRight) || more.Touched()) m_boardStage = (m_boardStage + 1) % shadownet::kStages;
        less.Draw("<");
        more.Draw(">");
        Label(428, 157, 148, 20, kInk, cane::trf("Stage %d", m_boardStage + 1), true);
        const bool view = Use(pressed, HidNpadButton_Y, {648, 144, 250, 46}, (std::string("(Y)  ") + kViews[m_boardView]).c_str(), true);
        if (arcade) m_boardArcade = (m_boardArcade + 1) % int(std::size(kArcadeNames));
        if (view) m_boardView = (m_boardView + 1) % int(std::size(kViews));
        if (arcade || view || stage != m_boardStage) ShowBoard();
        if (m_myBest.is_object() && m_myBest.contains("value"))
            Right(1224, 157, 310, 19, kGreen, cane::trf("Your best: %s (rank %d)", std::to_string(m_myBest.value("value", int64_t(0))).c_str(), m_myBest.value("rank", 0)));

        const auto found = m_board.find("entries");
        const int count = found != m_board.end() && found->is_array() ? int(found->size()) : 0, total = m_board.value("total", 0);
        const bool around = m_boardView == int(shadownet::View::Around);
        const bool asked = m_boardTask.running();
        const bool moreBefore = !around && m_boardOffset > 0, moreAfter = !around && m_boardOffset + count < total && count > 0;
        if (Use(pressed, HidNpadButton_ZL | HidNpadButton_AnyUp, {56, 628, 230}, "(ZL)  Previous", !asked && (m_boardTop > 0 || moreBefore)))
        {
            const int step = pressed & HidNpadButton_AnyUp ? 1 : kBoardRows;
            if (m_boardTop > 0) m_boardTop = std::max(0, m_boardTop - step);
            else Board(m_boardOffset - 50, 50 - kBoardRows);
        }
        else if (Use(pressed, HidNpadButton_ZR | HidNpadButton_AnyDown, {302, 628, 230}, "(ZR)  Next", !asked && (m_boardTop + kBoardRows < count || moreAfter)))
        {
            const int step = pressed & HidNpadButton_AnyDown ? 1 : kBoardRows;
            if (m_boardTop + kBoardRows < count) m_boardTop = std::min(count - kBoardRows, m_boardTop + step);
            else Board(m_boardOffset + 50, 0);
        }
        if (total) Label(548, 644, 460, 20, kMuted, cane::trf("%d – %d of %d", m_boardOffset + m_boardTop + 1,
                                                              m_boardOffset + std::min(count, m_boardTop + kBoardRows), total));

        struct { const char* name; float x, w; } columns[] = {{"Rank", 76, 80}, {"Player", 170, 290}, {"Score", 470, 170},
                                                               {"Version", 650, 130}, {"Platform", 790, 180}, {"Date", 980, 224}};
        for (const auto& c : columns) Label(c.x, 204, c.w, 18, kMuted, c.name);
        for (int i = m_boardTop; i < std::min(count, m_boardTop + kBoardRows); ++i)
        {
            const json& e = (*found)[size_t(i)];
            const float y = 232.0f + float(i - m_boardTop) * 36.0f;
            if ((i - m_boardTop) % 2 == 0) ImGui::GetForegroundDrawList()->AddRectFilled({56, y}, {1224, y + 36}, kCard, 6);
            const bool me = e.value("account_id", int64_t(-1)) == m_account.value("id", int64_t(0));
            const int rank = e.value("rank", 0);
            const std::string texts[] = {"#" + std::to_string(rank), e.value("thieftag", ""), std::to_string(e.value("value", int64_t(0))),
                                         e.value("safehouse_version", ""), platformName(e.value("platform", "")),
                                         shadownet::formatTime(e.value("created_at", int64_t(0)))};
            for (size_t c = 0; c < std::size(columns); ++c)
                Label(columns[c].x, y + 8, columns[c].w, 20, c == 0 && rank == 1 ? kAmber : c == 1 && me ? kGreen : c < 3 ? kInk : kMuted, texts[c]);
        }
        if (!count && (asked || m_boardLoaded))
            Label(56, 380, 1168, 21, kMuted, asked ? "Loading..." : m_boardView == int(shadownet::View::Global) ? "No entries yet. Be the first!"
                                                                                                                : "You have no score on this board yet.", true);
        Message();
    }
    void Board(int offset, int top)
    {
        m_boardOffset = std::max(0, offset);
        m_boardTop = top;
        loadBoard();
    }

    // ---- trophies: one game's at a time
    void TrophyPage(u64 pressed)
    {
        const auto& games = m_trophies.games();
        if (games.empty()) return;
        if (Use(pressed, HidNpadButton_X, {56, 628, 230}, "(X)  Next game", true)) m_trophyGame = (m_trophyGame + 1) % int(games.size()), m_trophyTop = 0;
        const auto& game = games[size_t(std::min(m_trophyGame, int(games.size()) - 1))];
        const int count = int(game.trophies.size()), last = std::max(0, count - kTrophyRows);
        if (Use(pressed, HidNpadButton_ZL, {302, 628, 230}, "(ZL)  Previous", m_trophyTop > 0)) m_trophyTop -= kTrophyRows;
        if (Use(pressed, HidNpadButton_ZR, {548, 628, 230}, "(ZR)  Next", m_trophyTop < last)) m_trophyTop += kTrophyRows;
        if (pressed & HidNpadButton_AnyUp) --m_trophyTop;
        if (pressed & HidNpadButton_AnyDown) ++m_trophyTop;
        m_trophyTop = std::clamp(m_trophyTop, 0, last);

        Label(56, 146, 760, 25, kInk, game.title);
        Right(1224, 148, 380, 22, kAmber, cane::trf("%d of %d trophies", m_trophies.earnedCount(game), count));
        Label(56, 180, 1168, 19, kMuted, m_trophies.stateText(game, m_signedIn));
        const std::string language = m_trophies.trophyLanguage(game);
        for (int i = m_trophyTop; i < std::min(count, m_trophyTop + kTrophyRows); ++i)
        {
            static constexpr ImU32 kGrades[] = {IM_COL32(205, 127, 50, 255), IM_COL32(200, 205, 214, 255), IM_COL32(240, 196, 48, 255), IM_COL32(150, 196, 236, 255)};
            static constexpr const char* kGradeNames[] = {"Bronze", "Silver", "Gold", "Platinum"};
            const auto& t = game.trophies[size_t(i)];
            const bool earned = game.earned.count(t.id) != 0, secret = t.hidden && !earned;
            const float y = 214.0f + float(i - m_trophyTop) * 76.0f;
            auto* dl = ImGui::GetForegroundDrawList();
            Card(56, y, 1168, 70);
            const GLuint icon = secret || t.icon.empty() ? 0 : Icon(t.icon);
            if (icon)
            {
                const float cell = 1.0f / float(cane::trophies::kSheetRow);
                const ImVec2 from = t.cell < 0 ? ImVec2(0, 0)
                                               : ImVec2(float(t.cell % cane::trophies::kSheetRow) * cell, float(t.cell / cane::trophies::kSheetRow) * cell);
                const ImVec2 to = t.cell < 0 ? ImVec2(1, 1) : ImVec2(from.x + cell, from.y + cell);
                dl->AddImageRounded(Ui::Id(icon), {63, y + 7}, {119, y + 63}, from, to, earned ? IM_COL32_WHITE : IM_COL32(96, 96, 104, 255), 6);
            }
            else
            {
                dl->AddRectFilled({63, y + 7}, {119, y + 63}, IM_COL32(52, 63, 84, 255), 6);
                Label(63, y + 22, 56, 26, kMuted, secret ? "?" : "", true);
            }
            std::string name = secret ? "Hidden trophy" : m_trophies.pick(t.name, language);
            if (name.empty()) name = "#" + std::to_string(t.id);
            Label(138, y + 12, 790, 22, earned ? kInk : kMuted, name);
            if (!secret) Label(138, y + 41, 790, 18, kMuted, m_trophies.pick(t.detail, language));
            const int grade = m_trophies.gradeIndex(t.grade);
            dl->AddCircleFilled({1190, y + 25}, 8, earned ? kGrades[grade] : IM_COL32(83, 98, 121, 255));
            Right(1172, y + 15, 220, 19, earned ? kInk : kMuted, kGradeNames[grade]);
            Right(1200, y + 42, 250, 18, earned ? kAmber : kMuted, earned ? shadownet::formatTime(game.earned.at(t.id)) : "Locked");
        }
        if (m_signedIn && m_error.empty() && !m_trophies.errorText().empty()) Label(56, 599, 1168, 19, kAlert, m_trophies.errorText(), true);
        else Message();
    }
    // a picture of the list ("sheet:<game>": the set that came with the game's program, else a file of the installation)
    GLuint Icon(const std::string& name)
    {
        const auto known = m_icons.find(name);
        if (known != m_icons.end()) return known->second;
        GLuint texture = 0;
        if (name.rfind("sheet:", 0) == 0)
        {
            const cane::trophies::Set set = cane::trophies::SetOf(name.substr(6));
            if (set.sheet) texture = Ui::Texture(set.sheet, set.sheetSize);
        }
        else if (std::string bytes; shadownet::saves::readFile(name, bytes) && !bytes.empty())
            texture = Ui::Texture(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
        m_icons.emplace(name, texture);
        return texture;
    }

    // ---- the account
    void AccountTab(u64 pressed)
    {
        Card(56, 150, 1168, 430);
        Label(84, 178, 1112, 26, kInk, cane::trf("Signed in as %s.", m_account.value("thieftag", "").c_str()));
        Mods::Paragraph(84, 232, 1112, 3, kMuted, "Your saves stay on this console until you upload them, and a sign-out deletes none of them.");
        Mods::Paragraph(84, 300, 1112, 3, kMuted, "The same account works in SafeHouse on every device. There you can also change your password, sign out "
                                                  "everywhere or delete the account.");
        Label(84, 534, 1112, 19, kMuted, "powered by WarriorSpy");
        Message();
        if (Use(pressed, HidNpadButton_A, {56, 628, 230}, "(A)  Sign out", !busy(), true))
        {
            clearMessages();
            signOut();
        }
    }

    cane::TrophyList m_trophies;
    std::map<std::string, GLuint> m_icons;
    // signed out
    std::array<std::array<char, 32>, kFields> m_text{};
    int m_row = 0, m_typing = -1;   // the chosen line; the field that the keyboard is asked for
    bool m_creating = false, m_listing = false;
    // signed in
    int m_tab = Saves, m_game = 0, m_boardTop = 0, m_trophyGame = 0, m_trophyTop = 0;
    bool m_choosing = false;
    Op m_ask = Op::None;
};
}  // namespace CaneSwitch
