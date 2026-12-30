#pragma once
// The ShadowNet page's Trophies tab (docs/TROPHIES.md): per trophy game (Sly 1, 2 and 3, Bentley's Hackpack, Sly 4) the
// earned and locked trophies, from the game's local file (<user>/Saves/trophies.json, shadownet/trophies.h) when signed out, and
// the account's synced set when signed in: the tab syncs each game's file with the account (union: the earliest unlock
// kept, nothing lost) and shows the result, which the game then also has offline. The sets of Sly 1, 2 and 3 come with
// the launcher (assets/trophies) and show whether the game is installed or not; the others' names, details and icons come
// from the game's install (installations/<game>/trophies/, converted from the user's own TROPHY.TRP); without them the
// trophies are listed by number.
#include <array>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "shadownet/tasks.h"
#include "shadownet/trophies.h"
#include "ape-common/trophies/sly_trophies.h"
#include "../l10n.h"
#include "widgets.h"

namespace cane::ui {

// (main.cpp: a PNG file as a texture, cached; nullptr when it cannot. "sheet:sly1": the pictures of a set that comes with
// the launcher, 128 x 128 per trophy, six in a row)
inline std::function<ImTextureID(const std::string& file)>& trophyIconLoader() {
    static std::function<ImTextureID(const std::string&)> f;
    return f;
}

// The names and texts of Sly 1, 2 and 3's trophies in a language, for the fonts (l10n::moreText).
inline std::string trophyTexts(const std::string& code) {
    std::string all;
    for (const auto& g : shadownet::trophies::kGameSets) {
        const cane::trophies::Set set = cane::trophies::SetOf(g.game);
        if (!set.json) continue;
        const auto j = nlohmann::json::parse(set.json, set.json + set.jsonSize, nullptr, false);
        if (!j.is_object() || !j.contains("trophies")) continue;
        for (const auto& t : j["trophies"])
            for (const char* key : { "name", "detail" })
                if (t.contains(key) && t[key].is_object()) all += t[key].value(code, "");
    }
    return all;
}

class TrophiesView {
public:
    using json = shadownet::json;
    struct Trophy {
        int id = 0;
        std::string grade = "bronze", icon;
        bool hidden = false;
        ImVec2 uv0{ 0, 0 }, uv1{ 1, 1 };
        std::map<std::string, std::string> name, detail;
    };
    struct GameData {
        const char* key;
        GameId id;
        bool installed = false, haveData = false, builtIn = false;
        std::string title;
        std::vector<Trophy> trophies;
        shadownet::trophies::Set earned;
        bool synced = false, pending = false;
    };

    TrophiesView(LauncherBackend& backend, shadownet::Client& client) : m_backend(backend), m_client(client) {}

    // (re)read the installs and the local files; signed in: sync every game with the account on a worker
    void load(bool signedIn) {
        if (m_fixture) return;
        m_games.clear();
        for (const auto& g : shadownet::trophies::kGameSets) {
            if (!shown(g.game)) continue;
            GameData d{g.game, idOf(g.game)};
            readSet(d, g);
            readLocal(d);
            m_games.push_back(std::move(d));
        }
        m_selected = std::clamp(m_selected, 0, int(m_games.size()) - 1);
        if (signedIn && shadownet::trophies::canSync(m_client)) syncAll();
    }
    // after sign-in (the launcher's sync on sign-in) and when the tab opens signed in
    void syncAll() {
        if (m_fixture || m_task.running()) return;
        std::vector<std::pair<std::string, fs::path>> files;
        for (const auto& g : shadownet::trophies::kGameSets)
            if (shown(g.game)) files.push_back({g.game, fileOf(g.game)});
        m_syncing = true;
        m_task.start([this, files] {
            std::string error;
            for (const auto& [game, file] : files) {
                auto r = shadownet::trophies::sync(m_client, file, game);
                if (!r.ok() && error.empty()) error = r.error.code == "network" ? "network" : r.error.message;
            }
            return error;
        });
    }
    void poll() {
        if (!m_task.ready()) return;
        m_error = m_task.take();
        m_syncing = false;
        for (auto& d : m_games) readLocal(d);
    }

    // --screenshot fixture: two sets with names (no game data: made-up texts), some earned
    void fixture(bool signedIn, int selected = 0) {
        m_fixture = true;
        m_selected = selected;
        m_games.clear();
        const char* grades[] = {"platinum", "gold", "silver", "bronze", "bronze", "bronze", "bronze", "silver", "bronze", "bronze"};
        for (const auto& g : shadownet::trophies::kGameSets) {
            if (!shown(g.game)) continue;
            GameData d{g.game, idOf(g.game)};
            d.title = game(d.id).title;
            d.synced = signedIn;
            d.pending = !signedIn;
            if (cane::trophies::SetOf(g.game).json) {   // (the set that comes with the launcher)
                readSet(d, g);
                for (const Trophy& t : d.trophies)
                    if (t.id && t.id % 3 != 1) d.earned[t.id] = 1796000000 + t.id * 86400;
                m_games.push_back(std::move(d));
                continue;
            }
            d.installed = d.haveData = true;
            for (int i = 0; i < 10; ++i) {
                Trophy t;
                t.id = i;
                t.grade = g.platinum < 0 && i == 0 ? "gold" : grades[i];
                t.hidden = i == 7;
                t.name["default"] = std::string("Trophy ") + char('A' + i);
                t.detail["default"] = "Fixture text: what the trophy asks for, from the game's own trophy set.";
                d.trophies.push_back(t);
                if (i % 3 != 1) d.earned[i] = 1796000000 + i * 86400;
            }
            m_games.push_back(std::move(d));
        }
    }

    void draw(bool signedIn) {
        poll();
        if (m_games.empty()) load(signedIn);
        if (m_games.empty()) return;
        std::vector<const char*> labels;
        for (const auto& d : m_games) labels.push_back(game(d.id).shortName);
        int sel = m_selected;
        if (segmented("sn-trophy-games", &sel, labels, std::min(ImGui::GetContentRegionAvail().x, px(560)))) m_selected = sel;
        gap(10);
        const GameData& d = m_games[size_t(m_selected)];
        const float w = std::min(ImGui::GetContentRegionAvail().x, px(1000));
        beginCard("sn-trophy-head", { w, 0 }, 18);
        const int total = int(d.trophies.size()), got = earnedCount(d);
        text(trf("%d of %d trophies", got, total).c_str(), fonts().heading);
        {   // the progress bar and the grade counts
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float bw = std::min(ImGui::GetContentRegionAvail().x, px(520)), bh = px(8);
            dl->AddRectFilled(p, { p.x + bw, p.y + bh }, ink(color::borderStrong), bh / 2);
            if (total) dl->AddRectFilled(p, { p.x + bw * float(got) / float(total), p.y + bh }, ink(color::accent), bh / 2);
            ImGui::Dummy({ bw, bh + px(6) });
            int byGrade[4] = {}, gotGrade[4] = {};
            for (const auto& t : d.trophies) {
                const int g = gradeIndex(t.grade);
                ++byGrade[g];
                gotGrade[g] += d.earned.count(t.id) ? 1 : 0;
            }
            bool first = true;
            for (int g = 3; g >= 0; --g) {
                if (!byGrade[g]) continue;
                if (!first) ImGui::SameLine(0, px(18));
                first = false;
                cup(g, px(18), true);
                ImGui::SameLine(0, px(6));
                text((std::to_string(gotGrade[g]) + "/" + std::to_string(byGrade[g])).c_str(), fonts().body, color::text2);
            }
        }
        gap(4);
        const char* state = !d.installed && !d.builtIn ? tr("Install the game to see its trophies.")
                            : m_syncing  ? tr("Syncing with your ShadowNet account…")
                            : signedIn && d.synced && !d.pending ? tr("Synced with your ShadowNet account.")
                            : signedIn ? tr("Saved on this device; syncs with your ShadowNet account when you are online.")
                                       : tr("Saved on this device. Sign in to sync your trophies across devices.");
        caption(state, color::text2);
        if (d.installed && !d.haveData)
            caption(tr("Trophy names and icons come from your game files: start the game once from SafeHouse to add them."), color::muted);
        if (!m_error.empty() && signedIn) caption(m_error == "network" ? tr("Cannot reach ShadowNet. Check your internet connection and try again.")
                                                                       : m_error.c_str(), color::warning);
        endCard();
        gap(8);
        beginCard("sn-trophy-list", { w, 0 }, 10);
        const std::string lang = trophyLanguage(d);
        for (const auto& t : d.trophies) {
            ImGui::PushID(t.id);
            const bool earned = d.earned.count(t.id) != 0, secret = t.hidden && !earned;
            const float iconS = px(52);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float rw = ImGui::GetContentRegionAvail().x;
            // (a long text goes on in a second line in a narrow window: the row is higher then)
            const std::string detail = secret ? std::string() : pick(t.detail, lang);
            const float room = std::max(px(80), rw - px(6) - iconS - px(14) - px(230));
            const float detailH = fonts().caption->CalcTextSizeA(fonts().caption->FontSize, FLT_MAX, room, detail.c_str()).y;
            const float rowH = std::max(px(64), px(36) + detailH + px(10));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImTextureID tex = !secret && !t.icon.empty() && trophyIconLoader() ? trophyIconLoader()(t.icon) : nullptr;
            const ImVec2 i0{ p.x + px(6), p.y + (rowH - iconS) / 2 }, i1{ i0.x + iconS, i0.y + iconS };
            if (tex) dl->AddImageRounded(tex, i0, i1, t.uv0, t.uv1, earned ? IM_COL32_WHITE : IM_COL32(96, 96, 104, 255), px(6));
            else {
                dl->AddRectFilled(i0, i1, ink(color::borderStrong), px(6));
                const char* mark = secret ? "?" : "";
                const auto ts = fonts().heading->CalcTextSizeA(fonts().heading->FontSize, FLT_MAX, 0, mark);
                dl->AddText(fonts().heading, fonts().heading->FontSize, { i0.x + (iconS - ts.x) / 2, i0.y + (iconS - ts.y) / 2 }, ink(color::text2), mark);
            }
            std::string name = secret ? std::string(tr("Hidden trophy")) : pick(t.name, lang);
            if (name.empty()) name = "#" + std::to_string(t.id);
            const float tx = i1.x + px(14);
            dl->AddText(fonts().tab, fonts().tab->FontSize, { tx, p.y + px(10) }, ink(earned ? color::text : color::text2), name.c_str());
            if (!secret) {
                dl->AddText(fonts().caption, fonts().caption->FontSize, { tx, p.y + px(36) }, ink(color::muted), detail.c_str(), nullptr, room);
            }
            const std::string when = earned ? shadownet::formatTime(d.earned.at(t.id)) : std::string(tr("Locked"));
            const auto ws = fonts().body->CalcTextSizeA(fonts().body->FontSize, FLT_MAX, 0, when.c_str());
            const float cupS = px(20), rx = p.x + rw - px(10);
            ImGui::SetCursorScreenPos({ rx - cupS, p.y + (rowH - cupS) / 2 });
            cup(gradeIndex(t.grade), cupS, earned);
            dl->AddText(fonts().body, fonts().body->FontSize, { rx - cupS - px(10) - ws.x, p.y + (rowH - ws.y) / 2 },
                        ink(earned ? color::cta : color::muted), when.c_str());
            ImGui::SetCursorScreenPos(p);
            ImGui::Dummy({ rw, rowH });
            dl->AddLine({ p.x, p.y + rowH }, { p.x + rw, p.y + rowH }, ink(color::border));
            ImGui::PopID();
        }
        endCard();
    }

private:
    // (Sly 4 only with SAFEHOUSE_SLY4=1: platform/games.h sly4Open; its file stays as it is)
    static bool shown(const std::string& game) { return game != "sly4" || sly4Open(); }
    static GameId idOf(const std::string& game) {
        for (const auto& g : games())
            if (game == g.key) return g.id;
        return GameId::Sly4;
    }
    static int gradeIndex(const std::string& g) { return g == "platinum" ? 3 : g == "gold" ? 2 : g == "silver" ? 1 : 0; }
    // a small cup (a circle with the grade colour: no trophy art of the game's in the launcher's own look)
    static void cup(int grade, float size, bool bright) {
        static const uint32_t c[4] = { 0xCD7F32, 0xC8CDD6, 0xF0C430, 0x96C4EC };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float a = bright ? 1.0f : 0.4f;
        const ImU32 col = u32(c[grade], a);
        // bowl, stem, base
        dl->AddRectFilled({ p.x + size * 0.22f, p.y + size * 0.08f }, { p.x + size * 0.78f, p.y + size * 0.5f }, col, size * 0.28f,
                          ImDrawFlags_RoundCornersBottom);
        dl->AddRectFilled({ p.x + size * 0.44f, p.y + size * 0.45f }, { p.x + size * 0.56f, p.y + size * 0.78f }, col);
        dl->AddRectFilled({ p.x + size * 0.26f, p.y + size * 0.76f }, { p.x + size * 0.74f, p.y + size * 0.92f }, col, size * 0.05f);
        dl->AddCircle({ p.x + size * 0.2f, p.y + size * 0.26f }, size * 0.12f, col, 12, size * 0.07f);
        dl->AddCircle({ p.x + size * 0.8f, p.y + size * 0.26f }, size * 0.12f, col, 12, size * 0.07f);
        ImGui::Dummy({ size, size });
    }
    static std::string pick(const std::map<std::string, std::string>& m, const std::string& lang) {
        if (m.empty()) return {};
        if (auto it = m.find(lang); it != m.end()) return it->second;
        const std::string base = lang.substr(0, lang.find('-'));
        if (auto it = m.find(base); it != m.end()) return it->second;
        for (const auto& [k, v] : m)
            if (k.rfind(base + "-", 0) == 0) return v;
        if (auto it = m.find("default"); it != m.end()) return it->second;
        if (auto it = m.find("en"); it != m.end()) return it->second;
        return m.begin()->second;
    }
    // the launcher's language in a set (Norwegian is "no" in the packs, "nb" in the sets that come with the launcher; the
    // packs have no Japanese / Korean: their default, English)
    static std::string trophyLanguage(const GameData& d) {
        const std::string c = l10n::current();
        return !d.builtIn && (c == "nb" || c == "nn") ? "no" : c;
    }
    static int earnedCount(const GameData& d) {
        int n = 0;
        for (const auto& t : d.trophies) n += d.earned.count(t.id) ? 1 : 0;
        return n;
    }
    fs::path fileOf(const std::string& game) const {
        return shadownet::trophies::file(shadownet::trophies::directory(m_backend.userDir(idOf(game))));
    }
    void readSet(GameData& d, const shadownet::trophies::GameSet& g) {
        const fs::path install = d.id == GameId::Hackpack ? m_backend.hackpackDir() : m_backend.baseDir(d.id);
        std::error_code ec;
        d.installed = fs::is_regular_file(install / "installation.json", ec);
        d.title = game(d.id).title;
        d.trophies.clear();
        json j;
        const cane::trophies::Set set = cane::trophies::SetOf(d.key);
        d.builtIn = set.json != nullptr;
        if (d.builtIn) j = json::parse(set.json, set.json + set.jsonSize, nullptr, false);
        else if (std::ifstream f(install / "trophies" / "trophies.json", std::ios::binary); f) j = json::parse(f, nullptr, false);
        if (j.is_object() && j.value("npcommid", "") == g.npcommid && j.contains("trophies") && j["trophies"].is_array()) {
            for (const auto& e : j["trophies"]) {
                if (!e.is_object() || !e.contains("id")) continue;
                Trophy t;
                t.id = e.value("id", 0);
                t.grade = e.value("grade", "bronze");
                t.hidden = e.value("hidden", false);
                if (e.contains("icon") && e["icon"].is_string()) t.icon = utf8(install / "trophies" / fs::path(e["icon"].get<std::string>()));
                if (d.builtIn) {
                    t.icon = std::string("sheet:") + d.key;
                    const float cell = 1.0f / cane::trophies::kSheetRow;
                    t.uv0 = { float(t.id % cane::trophies::kSheetRow) * cell, float(t.id / cane::trophies::kSheetRow) * cell };
                    t.uv1 = { t.uv0.x + cell, t.uv0.y + cell };
                }
                for (const char* key : { "name", "detail" })
                    if (e.contains(key) && e[key].is_object())
                        for (const auto& [code, v] : e[key].items())
                            if (v.is_string()) (key[0] == 'n' ? t.name : t.detail)[code] = v.get<std::string>();
                d.trophies.push_back(std::move(t));
            }
            d.haveData = !d.trophies.empty();
        }
        if (!d.haveData)
            for (int i = 0; i < g.count; ++i) {
                Trophy t;
                t.id = i;
                t.grade = i == g.platinum ? "platinum" : "bronze";
                d.trophies.push_back(t);
            }
    }
    void readLocal(GameData& d) {
        const auto l = shadownet::trophies::load(fileOf(d.key));
        d.earned = l.unlocked;
        d.synced = l.syncedAt > 0;
        d.pending = l.dirty;
    }

    LauncherBackend& m_backend;
    shadownet::Client& m_client;
    std::vector<GameData> m_games;
    int m_selected = 0;
    shadownet::Task<std::string> m_task;
    bool m_syncing = false, m_fixture = false;
    std::string m_error;
};

} // namespace cane::ui
