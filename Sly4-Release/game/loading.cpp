// The loading screen between two levels: see loading.h.
#include "loading.h"
#include "progress.h"

#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "name_hash.h"
#include "world/hud.h"
#include "world/hud3d.h"

#include <cmath>
#include <cstdio>

namespace cane::sly4 {
namespace {

constexpr auto kHud = "LevelWipe";
constexpr float kInMax = 4.0f;    // (the intro's clip ends first: the DeathWipe's is 1 s)
constexpr float kHold = 1.0f;     // the new level's page before its outro (the original's is its load time; ours loads at once)
constexpr int kGeneralHints = 48; // $HINT_GENERAL_001 .. 048 in Strings_English.str

// a hint (FUN_00373c38 in the Hackpack; Sly 4's jobs give their own: $HINT_<episode abbrev>_<job abbrev>_%03d)
std::string pickHint(const std::string& job, unsigned seed) {
    char key[96];
    if (progress::Ready())
        if (const progress::JobInfo* j = progress::Data().Job(job); j && j->hints > 0 && !j->abbrev.empty()) {
            const progress::EpisodeInfo& e = progress::Data().episodes[size_t(j->episode)];
            const float roll = float(seed % 1000u) / 1000.0f;
            if (roll < j->hintChance && !e.abbrev.empty()) {
                std::snprintf(key, sizeof key, "$HINT_%s_%s_%03d", e.abbrev.c_str(), j->abbrev.c_str(), int(seed % unsigned(j->hints)) + 1);
                return key;
            }
        }
    std::snprintf(key, sizeof key, "$HINT_GENERAL_%03d", int(seed % unsigned(kGeneralHints)) + 1);
    return key;
}

}  // namespace

void WipeStatsHidden(const char* hud, bool hide) {
    const ape::Hud* h = ape::Hud_Find(hud);
    bool flag = false;
    if (h && h->node) h->node.GetBool(0x2ec1584cu, &flag, false);
    if (!flag) return;
    static const char* const handles[] = {"STATIC_DWBottleHandle", "STATIC_DWHintHandle", "STATIC_DWMaskHandle", "STATIC_DWSafeHandle",
                                          "STATIC_DWTreasureHandle", "STATIC_DWTrophyHandle"};
    for (const char* part : handles) world::Hud3D_SetPartHidden(hud, part, hide, true);
}

void LoadingScreen::texts() {
    if (m_hud != kHud) return WipeStatsHidden(m_hud.c_str(), true);
    ape::Hud* h = ape::Hud_Find(kHud);
    if (!h) return;
    progress::Completion c;
    if (progress::Loaded()) c = progress::Percentages(progress::Current());
    auto pct = [](float v) { return std::to_string(int(std::lround(v))) + "%"; };
    const std::pair<const char*, std::string> values[] = {{".Hint", m_hint},
                                                          {".Bottles", pct(c.bottles)},
                                                          {".Treasures", pct(c.treasures)},
                                                          {".Safes", pct(c.safes)},
                                                          {".Masks", pct(c.masks)},
                                                          {".Trophies", "0%"},   // (the PS3's trophies: none here)
                                                          {".Progress", ""}};
    for (ape::HudText& t : h->texts) {
        if (!t.frame || t.text2D.empty()) continue;
        for (const auto& [suffix, value] : values) {
            const std::string s(suffix);
            if (t.parentFrame.size() < s.size() || t.parentFrame.compare(t.parentFrame.size() - s.size(), s.size(), s) != 0) continue;
            if (gui::Widget* label = t.frame->Find(t.text2D)) label->SetString(value);
        }
    }
}

bool LoadingScreen::Begin(const std::string& job, unsigned seed, const char* hud) {
    if (m_phase != Phase::Off || !ape::Hud_Find(hud ? hud : kHud)) return false;
    m_hud = hud ? hud : kHud;
    m_hold = hud ? 0.0f : kHold;
    m_hint = pickHint(job, seed);
    ape::Hud_Show(m_hud, {}, 0);
    texts();
    m_phase = Phase::In, m_time = 0;
    return true;
}

bool LoadingScreen::Covering(float dt) {
    if (m_phase != Phase::In) return true;
    m_time += dt;
    ape::Hud_Update(dt);
    const int p = world::Hud3D_Phase(m_hud);
    return p == 3 || p <= 0 || m_time > kInMax;
}

void LoadingScreen::Loaded() {
    if (m_phase != Phase::In) return;
    m_phase = Phase::Hold, m_time = 0;
    if (!ape::Hud_Find(m_hud)) {
        m_phase = Phase::Off;
        return;
    }
    ape::Hud_Show(m_hud, {}, 0);
    world::Hud3D_HoldAtOutroStart(m_hud, true);
    texts();
}

bool LoadingScreen::Holding(float dt) {
    if (m_phase != Phase::Hold) return false;
    m_time += dt;
    ape::Hud_Update(dt);
    if (m_time < m_hold) return true;
    world::Hud3D_HoldAtOutroStart(m_hud, false);
    ape::Hud_Hide(m_hud);
    m_phase = Phase::Off;
    return false;
}

}  // namespace cane::sly4
