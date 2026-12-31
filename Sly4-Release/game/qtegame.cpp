// The QTE minigame: see qtegame.h for the EBOOT functions.
#include "qtegame.h"

#include "player.h"
#include "audio/soundmgr.h"
#include "director.h"
#include "world/hud.h"
#include "world/hud3d.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace cane::sly4 {

namespace audio = ape::audio;

namespace {

constexpr const char* kHud = "DanceMenu";   // 0x56c50372
constexpr const char* kShakeHud = "FX_Shake";   // 0x3d865d39 (the shake step's prompt)
// the lifetime's states (FUN_004cfa08 by hash; DanceMiniGameLifetime's own names). 0xb7719fe1 (the last button),
// 0x90cf063d / 0x3be24304 / 0xfea6543b (the shake's) name no state of the shipped lifetime: sent as nothing
struct StateName {
    uint32_t hash;
    const char* name;
};
constexpr uint32_t kOnStartMusic = 0x7d6c0222u, kButtonSuccess = 0x32221471u, kRewardButton = 0x84fcb5a2u,
                   kButtonFail = 0x32510150u, kRewardSeq = 0x9228eb33u, kSequenceStart = 0x1c2b4da2u, kLastButton = 0xb7719fe1u;
const StateName kNames[] = {
    {kOnStartMusic, "OnStartMusic"}, {kButtonSuccess, "buttonSuccess"}, {kRewardButton, "rewardButtonSuccess"},
    {kButtonFail, "buttonFail"}, {kRewardSeq, "rewardSeqSuccess"}, {kSequenceStart, "onSequenceStart"},
    {0x35367a84u, "FromHighToLowMood"}, {0x580080fcu, "FromHighToMedMood"}, {0x757db1deu, "FromLowToHighMood"},
    {0x3f1c7fbeu, "FromLowToMedMood"}, {0x0a16fe56u, "FromMedToHighMood"}, {0x31a1bdceu, "FromMedToLowMood"},
    {0x342de5a9u, "StartLowMood"}, {0x56f7ec21u, "StartMedMood"}, {0x590fd1dbu, "StartHighMood"}};
// the button copies' lifetimes (FUN_003d3fd0: by the button, Gold* for a group's event)
const char* const kButtonLifetime[4] = {"DanceButton_Triangle_Lifetime", "DanceButton_X_Lifetime", "DanceButton_Circle_Lifetime",
                                        "DanceButton_Square_Lifetime"};
const char* const kGoldLifetime[4] = {"GoldDanceButton_Triangle_Lifetime", "GoldDanceButton_X_Lifetime",
                                      "GoldDanceButton_Circle_Lifetime", "GoldDanceButton_Square_Lifetime"};
// FUN_003d7310: the edge of a button alone -> 1 triangle, 2 cross, 4 circle, 8 square (held: x 0x10)
constexpr int kCode[4] = {1, 2, 4, 8};

std::string str(const ape::XmbNode& n, uint32_t key) {
    const char* v = n.GetString(key);
    return v ? v : "";
}
int intAttr(const ape::XmbNode& n, uint32_t key, int def) {   // (an int, or its text)
    int v = def;
    if (n.GetInt(key, &v, def) == 0) return v;
    const char* t = n.GetString(key);
    return t && *t ? std::atoi(t) : def;
}
int buttonIndex(uint32_t h) {   // FUN_0033a520 (h_ec9b1fcd)
    if (h == 0x767fb0d0u) return 2;   // circle
    if (h == 0x03d6a020u) return 1;   // cross
    if (h == 0x923f4d1du) return 3;   // square
    if (h == 0x87ebfa08u) return 0;   // triangle
    return -1;
}
// a scene instance's name by its hash (the HUD's parts: FUN_004a5b68 finds them by hash)
std::string instanceName(const world::World& w, uint32_t hash) {
    const auto it = w.Scene().instanceByName.find(hash);
    return it == w.Scene().instanceByName.end() ? std::string() : w.Scene().instances[size_t(it->second)].name;
}

}  // namespace

void QteGame::read(const ape::XmbNode& element) {
    // FUN_0033a520's defaults
    float appear = 1.5f, window = 0.01f, offset = 0, accumulated = 0;
    m_heal = 5, m_damage = 20, m_start = 0, m_endDelay = 0, m_fadeOut = 8;
    m_music.clear(), m_missAnim.clear(), m_lifetime.clear(), m_sequence.clear();
    for (Idle& i : m_idles) i = {};
    for (Button& b : m_buttons) b = {};
    m_events.clear(), m_groups.clear(), m_combos.clear();
    for (auto n = element.FirstChild(); n; n = n.NextSibling()) {
        switch (n.NameHash()) {
        case 0x260494c8u:   // the settings
            m_music = str(n, 0x20e850e0u);                 // BGMusic
            m_missAnim = str(n, 0xde167b50u);
            m_lifetime = str(n, ape::HashName("LifetimeScript"));
            m_sequence = str(n, 0x603299cau);
            n.GetFloat(0x07d1ddf0u, &m_heal, 5.0f);
            n.GetFloat(0x30f444c4u, &m_damage, 20.0f);
            n.GetFloat(0x845b099bu, &appear, 1.5f);
            n.GetFloat(0xec216027u, &window, 0.01f);
            n.GetFloat(0xe4bddb03u, &m_start, 0.0f);
            n.GetFloat(0x5e29e81fu, &offset, 0.0f);
            n.GetFloat(ape::HashName("FadeOutTime"), &m_fadeOut, 8.0f);
            n.GetFloat(0xde42b855u, &m_endDelay, 0.0f);
            break;
        case 0x1050bf9au: {   // an offset added to the StartTime of the events after it (Arabia's bellydance)
            // (FUN_0033a520: h_f836df55 sets it -- none in the shipped goals -- and h_d5223054 adds to it)
            n.GetFloat(0xf836df55u, &accumulated, accumulated);
            float add = 0;
            n.GetFloat(0xd5223054u, &add, 0.0f);
            accumulated += add;
            break;
        }
        case 0x002432f7u: {   // an idle: h_87e35a52 low / med / high
            const uint32_t which = ape::HashName(str(n, 0x87e35a52u));
            const int i = which == ape::HashName("low") ? 0 : which == ape::HashName("med") ? 1 : which == ape::HashName("high") ? 2 : -1;
            if (i < 0) break;
            m_idles[i].anim = str(n, 0x31f8e7e5u);   // IdleAnim
            n.GetFloat(ape::HashName("Threshold"), &m_idles[i].threshold, 0.0f);
            break;
        }
        case 0x32528ee0u: {   // a button's names
            const int i = buttonIndex(ape::HashName(str(n, 0xec9b1fcdu)));
            if (i < 0) break;
            m_buttons[i].lifetime = str(n, 0x410d6de1u);
            m_buttons[i].gold = str(n, 0xdb054a33u);
            m_buttons[i].param = str(n, 0xe955c5c0u);
            break;
        }
        case 0xeb697ab0u: {   // a group
            const int id = intAttr(n, 0x0000091bu, -1);   // (iD)
            if (id < 0) break;
            Group& g = m_groups[id];
            g.good = str(n, 0x34c0dc74u), g.bad = str(n, 0x56e6ca2fu);
            break;
        }
        case 0x03d5396eu: {   // a combo: its streak and its state
            const int count = intAttr(n, 0xa3549dbdu, -1);
            if (count >= 0) m_combos[count] = str(n, 0x6e824e86u);
            break;
        }
        case 0x03f47a7au: {   // Event
            Event e;
            const uint32_t t = ape::HashName(str(n, 0x0000091bu));
            if (t == 0x7f1667c1u) e.type = 2;        // Sequence
            else if (t == 0x75751b32u) e.type = 0;   // Button
            else if (t == 0x2bb3c007u) e.type = 6;
            else if (t == 0x1ed012c1u) e.type = 4;
            else if (t == 0x04b356e6u) e.type = 1;
            else if (t == 0xa60408bau) e.type = 5;
            else if (t == 0x9178c4cbu) e.type = 3;
            else break;
            n.GetFloat(0x273c260fu, &e.time, 0.0f);   // StartTime
            e.time += accumulated;
            e.group = intAttr(n, 0xb6f597cbu, -1);
            if (e.group >= 0 && m_groups.count(e.group)) ++m_groups[e.group].total;
            e.altGroup = intAttr(n, 0xb4a2d71cu, -1);
            if (e.type == 0) {
                e.button = buttonIndex(ape::HashName(str(n, 0xec9b1fcdu)));
                if (e.button < 0) break;
                e.good = str(n, 0x34c0dc74u), e.bad = str(n, 0x56e6ca2fu);
            } else if (e.type == 2) {
                e.good = str(n, 0x3b526af9u), e.bad = str(n, 0xec8d68e5u);
                n.GetFloat(0xb16c2a48u, &e.heal, 0.0f);
                n.GetFloat(ape::HashName("Threshold"), &e.threshold, 0.0f);
                e.threshold = std::clamp(e.threshold, 0.0f, 1.0f);
                if (e.good.empty() && e.bad.empty()) break;
            } else if (e.type == 3 || e.type == 4) {
                e.name = str(n, ape::HashName("Name"));
                if (e.name.empty()) break;
            } else if (e.type == 6) {
                n.GetBool(ape::HashName("enable"), &e.enable, false);
            } else if (e.type == 1) {
                // the shake (FUN_0033a520's type 1 fields; [11] / [12] after the parse, below)
                n.GetFloat(0xcb0d8208u, &e.end, 0.0f);
                e.end += accumulated;
                e.shakeAnim = str(n, 0x3be02df7u), e.intoAnim = str(n, 0xa3da62b5u);
                e.camIn = str(n, 0x97a319b0u), e.camLoop = str(n, 0x3f79c61cu), e.camOut = str(n, 0x97fad54fu);
                e.good = str(n, 0x34c0dc74u), e.bad = str(n, 0x56e6ca2fu);
                n.GetFloat(0x65b86615u, &e.lead, 0.0f);
                n.GetFloat(0x9e548bc7u, &e.gap, 0.0f);
                n.GetFloat(0x04a30025u, &e.threshold2, 0.0f);
                n.GetFloat(0x4361dd4cu, &e.speedLo, 0.0f);
                n.GetFloat(0x42eed845u, &e.speedHi, 0.0f);
            }
            m_events.push_back(e);
            break;
        }
        default:
            break;
        }
    }
    // developers: SLY4_QTE_START=<seconds> starts the dance there (the settings' own start time h_e4bddb03: the events
    // before it are over, FUN_003d75a8 at the music's start)
    if (const char* at = std::getenv("SLY4_QTE_START")) m_start = float(std::atof(at));
    // (the parser's last pass: the time offset on every event, a button's window)
    for (Event& e : m_events) {
        e.time += offset;
        if (e.type == 0) e.appear = e.time - appear, e.open = e.time - window, e.close = e.time + window;
        if (e.type == 1) e.deadline = e.time + e.lead, e.detect = e.time + e.lead - appear;
    }
}

void QteGame::Start(const ape::XmbNode& element, Host host) {
    Stop();
    m_host = std::move(host);
    for (const StateName& s : kNames)
        if (ape::HashName(s.name) != s.hash && m_host.trace) m_host.trace(std::string("qte: state name ") + s.name + " does not hash to its code's value");
    read(element);
    world::World& w = *m_host.world;
    m_active = true;
    m_completeSent = false;
    // FUN_003d3fd0
    audio::StopMusic(false);
    audio::StopNonMusic();   // (FUN_00449970: every sound released)
    m_streak = 0;
    m_timer = m_prev = m_start;
    m_mood = 2;
    m_lastButton = -1;
    m_armed = true, m_hit = m_miss = false, m_musicOn = false, m_groupAnim = false;
    m_shakingNow = m_shakeActive = m_camLoopNext = m_seqNext = m_shaken = false;
    m_rt.assign(m_events.size(), Runtime{});
    for (auto& [id, g] : m_groups) g.hits = 0, g.state = 0;
    for (int i = int(m_events.size()) - 1; i >= 0; --i)
        if (m_events[size_t(i)].type < 2) {
            m_lastButton = i;
            break;
        }
    // Mechanic.QTEGame.* (FUN_004227f0)
    if (m_host.tuning) {
        m_spm = m_host.tuning("Mechanic.QTEGame.SecondsPerMeasure", 2.0f);
        m_pre = int(m_host.tuning("Mechanic.QTEGame.NumPreMeasures", 3.0f));
        m_post = int(m_host.tuning("Mechanic.QTEGame.NumPostMeasures", 2.0f));
        m_mpm = m_host.tuning("Mechanic.QTEGame.MetersPerMeasure", 3.5f);
        m_detect = m_host.tuning("Mechanic.QTEGame.DetectionOffset", 0.25f);
        m_beat = m_host.tuning("Mechanic.QTEGame.BeatOffset", 0.1f);
        m_zbuf = m_host.tuning("Mechanic.QTEGame.ButtonUIZBuffer", 0.15f);
        m_cheat = m_host.tuning("Mechanic.QTEGame.CheatAlwaysSucceedInput", 0.0f) != 0;
    }
    // (the player: the goal's associatedDef already switched it, the job's spawnPlayer = FUN_00488138; held by the
    // job while the minigame runs, +0xb8 |= 0x40000000)
    // the lifetime director (+0x20, the base's start 0x490ba0)
    m_director = m_lifetime.empty() || !m_host.startScript ? nullptr : m_host.startScript(m_lifetime);
    setState(1);
    // the HUD and its parts (FUN_004a5b68 by hash), the button prefabs (FUN_0058025c)
    m_anchor = instanceName(w, 0x33977211u);
    const uint32_t rows[4] = {0x330a7e73u, 0x330a7e74u, 0x330a7e75u, 0x330a7e76u};   // triangle, square, circle, cross
    for (int k = 0; k < 4; ++k) m_rows[k] = instanceName(w, rows[k]);
    const char* prefab[4] = {"STATIC_DanceMenuT", "STATIC_DanceMenuX", "STATIC_DanceMenuO", "STATIC_DanceMenuS"};
    // (the Gold lifetimes' SpawnObject: STATIC_DanceMenuTGold / XGold / CGold / SGold, attached to the button)
    const char* gold[4] = {"STATIC_DanceMenuTGold", "STATIC_DanceMenuXGold", "STATIC_DanceMenuCGold", "STATIC_DanceMenuSGold"};
    for (int k = 0; k < 4; ++k) {
        m_prefab[k] = w.Scene().instanceByName.count(ape::HashName(prefab[k])) ? prefab[k] : "";
        m_goldPrefab[k] = w.Scene().instanceByName.count(ape::HashName(gold[k])) ? gold[k] : "";
    }
    showMenu();
    if (m_host.trace) {
        char line[512];
        std::snprintf(line, sizeof line, "qte: start (%zu events, %zu groups, music %s, lifetime %s%s, anchor %s, rows %s %s %s %s, prefabs %s %s %s %s)",
                      m_events.size(), m_groups.size(), m_music.c_str(), m_lifetime.c_str(), m_director ? "" : " (none)",
                      m_anchor.c_str(), m_rows[0].c_str(), m_rows[1].c_str(), m_rows[2].c_str(), m_rows[3].c_str(),
                      m_prefab[0].c_str(), m_prefab[1].c_str(), m_prefab[2].c_str(), m_prefab[3].c_str());
        m_host.trace(line);
    }
    if (m_host.trace)
        for (size_t i = 0; i < m_events.size(); ++i)
            if (m_events[i].type == 1) {
                char line[160];
                std::snprintf(line, sizeof line, "qte: shake event %zu at %.3f (counted from %.3f, fails from %.3f, done at %.3f)", i,
                              m_events[i].time, m_events[i].detect, m_events[i].deadline, m_events[i].end);
                m_host.trace(line);
            }
}

void QteGame::Stop() {
    if (!m_active) return;
    m_active = false;
    // FUN_003d4934: the buttons' copies and their lifetimes ("end"), the HUD, the player let go, the in-game sequence
    // ended, every sound released
    hideButtons();
    ape::Hud_Hide(kHud);
    if (const ape::Hud* h = ape::Hud_Find(kShakeHud); h && h->shown) ape::Hud_Hide(kShakeHud);
    m_shakingNow = m_shakeActive = m_camLoopNext = m_seqNext = false;
    if (m_host.endSequence && !m_sequence.empty()) m_host.endSequence(m_sequence);
    // (FUN_00449970 releases every sound; only the dance's music here: the goal's success IGC starts in the same
    // frame and keeps its own)
    if (m_musicHandle) audio::Stop(m_musicHandle), m_musicHandle = 0;
    if (m_director) m_director->ended = true, m_director = nullptr;
    if (m_host.trace) m_host.trace("qte: stop");
}

void QteGame::setState(int s) {
    m_state = s;
    m_stateTime = 0;
}

void QteGame::send(uint32_t state) {
    const char* name = nullptr;
    for (const StateName& s : kNames)
        if (s.hash == state) name = s.name;
    if (!name)
        for (const auto& [count, combo] : m_combos)
            if (ape::HashName(combo) == state) name = combo.c_str();
    if (!name) return;
    if (m_director) m_director->ChangeState(name);
    if (m_host.trace) m_host.trace(std::string("qte: ") + name);
}

void QteGame::playerAnim(const std::string& clip) {
    if (clip.empty() || m_groupAnim || !m_host.playerEntity) return;
    if (world::Entity* e = m_host.playerEntity()) {
        float duration = 0;
        const bool ok = m_host.world->PlayAnim(*e, clip, 1.0f, 0.25f, world::EndState::Authored, false, &duration);
        if (m_host.trace) {
            char line[160];
            std::snprintf(line, sizeof line, "qte: player anim %s %s (%.2f s) at %.2f", clip.c_str(), ok ? "plays" : "not found", duration, m_timer);
            m_host.trace(line);
        }
    }
}

float QteGame::ratio() const {
    if (!m_host.player || m_host.player->HealthMax() <= 0) return 0;
    return m_host.player->Health() / m_host.player->HealthMax();
}

void QteGame::moodCheck() {
    const int from = m_mood;
    const float r = ratio();
    for (int i = 0; i < 3; ++i)
        if (r <= m_idles[i].threshold) {
            m_mood = i;
            if (from != i) moodChange(from);
            break;
        }
}

void QteGame::heal(float amount) {
    if (!m_host.player) return;
    m_host.player->SetHealth(std::max(0.0f, m_host.player->Health() + amount));   // (vf 0x13c / vf 0x160)
    if (m_host.meter) m_host.meter();
    moodCheck();
}

// FUN_003d4c70: the mood changed from `from`
void QteGame::moodChange(int from) {
    uint32_t s = 0;
    if (m_mood == 0) s = from == 2 ? 0x35367a84u : 0x31a1bdceu;
    else if (m_mood == 1) s = from == 2 ? 0x580080fcu : 0x3f1c7fbeu;
    else if (m_mood == 2) s = from == 1 ? 0x0a16fe56u : 0x757db1deu;
    playerAnim(m_idles[m_mood].anim);
    audio::StopGroup(3);   // (FUN_0044cf08(3, 1): the sounds of group 3, Ambience)
    if (s) send(s);
}

// FUN_003d7408
void QteGame::moodStart() {
    const uint32_t s = m_mood == 0 ? 0x342de5a9u : m_mood == 1 ? 0x56f7ec21u : 0x590fd1dbu;
    playerAnim(m_idles[m_mood].anim);
    audio::StopGroup(3);
    send(s);
}

void QteGame::showMenu() {
    // FUN_0036735c(-1, hud, 0, 1): shown until hidden; shown already: again with the trigger
    showHud(kHud);
}

void QteGame::hideButtons() {
    for (size_t i = 0; i < m_events.size(); ++i)
        if (m_events[i].type == 0) dropCopy(m_rt[i]);
}

void QteGame::lifeState(Runtime& r, const char* state) {
    if (r.life && m_host.running && m_host.running(r.life)) r.life->ChangeState(state);
}

// (FUN_003d4934 for one button: its lifetime's "end", the copy released)
void QteGame::dropCopy(Runtime& r) {
    if (r.life && m_host.running && m_host.running(r.life)) {
        r.life->ChangeState("end");
        r.life->oneShot = true;
    }
    r.life = nullptr;
    if (r.copy >= 0 && m_host.world) m_host.world->Remove(r.copy);
    r.copy = -1;
}

void QteGame::lastCheck(int i) {
    if (i >= 0 && i >= int(m_events.size()) - 1 && m_state != 2) setState(2);
}

// FUN_003d5100: a group's event done (true: the group took it over)
bool QteGame::groupProgress(int i) {
    if (i < 0 || size_t(i) >= m_events.size()) return false;
    const Event& e = m_events[size_t(i)];
    if (e.group < 0) return false;
    const auto it = m_groups.find(e.group);
    if (it == m_groups.end() || it->second.state == 3) return false;
    Group& g = it->second;
    if (g.state == 0) g.state = 1;
    const int st = m_rt[size_t(i)].state;
    if (st == 2) {
        if (++g.hits < g.total) {
            playerAnim(e.good);
        } else {
            playerAnim(g.good);
            g.state = 2;
            send(kRewardSeq);
            m_armed = false;
            m_groupAnim = true;   // (bit 26: the group's anim plays; the idle pass arms again after it)
        }
        return true;
    }
    if (st == 3) {
        playerAnim(g.bad);
        g.state = 3;
        // (FUN_003d4e34: the group's 2D clones, guiParentFrame / h_ed3af649; not ported, the Japan dance shows none)
        return true;
    }
    return false;
}

// FUN_003d58e8: the event's button pressed in its window
void QteGame::hit(int i) {
    const Event& e = m_events[size_t(i)];
    if (e.type == 0) {
        // (the button's lifetime "inputSuccess": DanceButton_*_Lifetime spawns its sparks / burst on the copy and hides
        // This / Button (and the gold ring))
        m_rt[size_t(i)].state = 2;
        m_rt[size_t(i)].shown = false;
        lifeState(m_rt[size_t(i)], "inputSuccess");
        if (m_host.trace) {
            char line[128];
            std::snprintf(line, sizeof line, "qte: hit %d at %.3f (window %.3f .. %.3f)", i, m_timer, e.open, e.close);
            m_host.trace(line);
        }
        uint32_t msg = kRewardButton;
        if (!groupProgress(i)) {
            playerAnim(e.good);   // (with the button's h_e955c5c0 as the anim's parameter: "" in the shipped data)
            msg = kButtonSuccess;
        }
        send(msg);
        ++m_streak;
        if (const auto c = m_combos.find(m_streak); c != m_combos.end()) send(ape::HashName(c->second));
        heal(m_heal);
    }
    lastCheck(i);
    m_hit = true;
}

// FUN_003d54d8: a miss (i < 0: a press with no button: h_de167b50)
void QteGame::miss(int i) {
    std::string anim = i < 0 ? m_missAnim : std::string();
    if (i >= 0 && m_events[size_t(i)].type == 0) {
        // (the lifetime's "inputFail": its Wrong particle on the copy, which stays shown)
        m_rt[size_t(i)].state = 3;
        lifeState(m_rt[size_t(i)], "inputFail");
        if (!groupProgress(i)) anim = m_events[size_t(i)].bad;
    }
    m_streak = 0;
    if (m_host.trace) {
        char line[128];
        std::snprintf(line, sizeof line, "qte: miss %d at %.3f (health %.0f)", i, m_timer, m_host.player ? m_host.player->Health() - m_damage : 0.0f);
        m_host.trace(line);
    }
    send(kButtonFail);
    if (m_host.player) {
        m_host.player->SetHealth(std::max(0.0f, m_host.player->Health() - m_damage));   // (vf 0x160)
        playerAnim(anim);
        moodCheck();
        if (m_host.meter) m_host.meter();
        // (FUN_004644a8(1, 1, the player's pad): its rumble; not ported)
    }
    m_miss = true;
    if (i >= 0) m_armed = true;
    m_groupAnim = false;
    lastCheck(i);
}

// FUN_003d5cc8: a sequence's IGC over
void QteGame::sequenceEnd(int i) {
    m_rt[size_t(i)].state = 2;
    groupProgress(i);
    heal(m_events[size_t(i)].heal);
    m_armed = true;
    if (m_host.pauseSequence && !m_sequence.empty()) m_host.pauseSequence(m_sequence, false);
    lastCheck(i);
}

// FUN_003d6c18
void QteGame::activate(int i) {
    const Event& e = m_events[size_t(i)];
    Runtime& r = m_rt[size_t(i)];
    bool done = false;
    if (e.altGroup >= 0)
        if (const auto g = m_groups.find(e.altGroup); g != m_groups.end() && g->second.state != 3) done = true;
    if (!done) {
        if (e.type == 0) {
            if (e.time - m_timer <= 0) done = true;
        } else if (e.type == 2) {
            const std::string& igc = ratio() >= e.threshold ? e.good : e.bad;
            send(kSequenceStart);
            if (igc.empty() || !m_host.startIgc) done = true;
            else r.igc = m_host.startIgc(igc);
            if (!r.igc) done = true;
            if (m_host.trace) m_host.trace("qte: sequence " + igc);
            m_armed = false;
            if (m_host.pauseSequence && !m_sequence.empty()) m_host.pauseSequence(m_sequence, true);
        } else if (e.type == 3) {
            if (m_host.startScript) m_host.startScript(e.name);   // (FUN_004a647c)
            done = true;
        } else if (e.type == 4) {
            send(ape::HashName(e.name));
            done = true;
        } else if (e.type == 6) {
            m_armed = e.enable;
            done = true;
        } else if (e.type == 5) {
            // (the next button's HUD back)
        } else if (e.type == 1) {
            // the shake: the DanceMenu goes, FX_Shake comes; the anim into it (else the mood's idle); the in-game
            // sequence held while the step's cameras play (the start's, then its loop: +0x1dc / +0x1e0)
            ape::Hud_Hide(kHud);
            m_shakingNow = m_shakeActive = true;
            showHud(kShakeHud);
            playerAnim(e.intoAnim.empty() ? m_idles[m_mood].anim : e.intoAnim);
            if (m_host.pauseSequence && !m_sequence.empty()) m_host.pauseSequence(m_sequence, true);
            cameraClip(e.camIn, false);
            m_camLoopNext = true;
            m_camLoop = e.camLoop;
            m_shakeThreshold = e.threshold2, m_shakeGap = e.gap, m_shakeTime = 0, m_shaken = false;
            send(0xfea6543bu);
            if (m_host.trace) {
                char line[192];
                std::snprintf(line, sizeof line, "qte: shake %d at %.3f (counted from %.3f, fails from %.3f, done at %.3f; threshold %.2f, gap %.2f s)",
                              i, m_timer, e.detect, e.deadline, e.end, e.threshold2, e.gap);
                m_host.trace(line);
            }
        }
    }
    if (done) {
        r.state = 2;
        groupProgress(i);
    } else {
        r.state = 1;
    }
}

// FUN_003d5ee8's shake (type 1)
void QteGame::shakeActive(int i, float dt) {
    const Event& e = m_events[size_t(i)];
    if (e.end < m_timer) {
        shakeOver(i, true);
        return;
    }
    if (m_timer < e.detect) return;
    // FUN_003d360c: while the last shake is under the gap old, a frame whose |channels| passes the threshold is a shake
    // (the time since restarts); else the time runs on. Once the gap has passed nothing counts any more.
    const bool was = m_shaken;
    if (m_shakeTime < m_shakeGap) {
        const float mag = std::sqrt(m_sixaxis[0] * m_sixaxis[0] + m_sixaxis[1] * m_sixaxis[1] + m_sixaxis[2] * m_sixaxis[2]);
        if (m_shakeThreshold < mag) m_shakeTime = 0, m_shaken = true;
        else m_shakeTime += dt;
    }
    if (!was && m_shaken) {
        playerAnim(e.shakeAnim);
        if (m_host.trace) {
            char line[96];
            std::snprintf(line, sizeof line, "qte: shaking at %.3f", m_timer);
            m_host.trace(line);
        }
    }
    m_shakingNow = m_shakeTime < m_shakeGap;
    if (m_shakingNow) {
        // the anim's speed over the step (h_4361dd4c .. h_42eed845)
        const float t = (m_timer - e.detect) / std::max(1e-6f, e.end - e.detect);
        if (m_host.animSpeed) m_host.animSpeed(t * (e.speedHi - e.speedLo) + e.speedLo);
    } else if (e.deadline <= m_timer) {
        shakeOver(i, false);
    }
}

// the shake's end: done (the heal, the good anim) or failed (a miss, the bad anim); the menu back if a button follows,
// FX_Shake gone; the end camera, then the in-game sequence (+0x1dd), or the sequence at once
void QteGame::shakeOver(int i, bool good) {
    const Event& e = m_events[size_t(i)];
    if (!good) send(0x3be24304u);
    m_shakingNow = m_shakeActive = false;
    if (!good) miss(-1);
    if (i == m_lastButton) send(kLastButton);
    m_rt[size_t(i)].state = good ? 2 : 3;
    if (!(m_host.blocked && m_host.blocked()))
        for (size_t k = size_t(i) + 1; k < m_events.size(); ++k) {
            const int t = m_events[k].type;
            if (t == 5 || t == 2 || t == 6) break;
            if (t == 0) {
                showMenu();
                break;
            }
        }
    if (const ape::Hud* h = ape::Hud_Find(kShakeHud); h && h->shown) ape::Hud_Hide(kShakeHud);
    if (good) {
        heal(m_heal);
        send(0x90cf063du);
        playerAnim(e.good.empty() ? m_idles[m_mood].anim : e.good);
    } else {
        playerAnim(e.bad);
    }
    m_camLoopNext = false;
    if (e.camOut.empty()) {
        if (m_host.pauseSequence && !m_sequence.empty()) m_host.pauseSequence(m_sequence, false);
    } else {
        m_seqNext = true;
        cameraClip(e.camOut, false);
    }
    if (m_host.trace) {
        char line[96];
        std::snprintf(line, sizeof line, "qte: shake %d %s at %.3f", i, good ? "done" : "failed", m_timer);
        m_host.trace(line);
    }
}

void QteGame::cameraClip(const std::string& clip, bool loop) {
    if (clip.empty() || !m_host.playCamera) return;
    const bool ok = m_host.playCamera(clip, loop);
    if (m_host.trace) m_host.trace("qte: camera " + clip + (ok ? "" : " (not found)"));
}

void QteGame::showHud(const char* hud) {
    const ape::Hud* h = ape::Hud_Find(hud);
    if (h && h->shown) ape::Hud_Retrigger(hud);
    else ape::Hud_Show(hud, {}, -1);
}

// FUN_003d5ee8
void QteGame::active(int i, float dt) {
    const Event& e = m_events[size_t(i)];
    if (e.type == 1) {
        shakeActive(i, dt);
        return;
    }
    if (e.type == 0 && e.close < m_timer) {
        miss(i);
        return;
    }
    if (e.type == 2) {
        ape::Director* d = m_rt[size_t(i)].igc;
        if (!d || !m_host.igcBusy || !m_host.igcBusy(d)) {
            sequenceEnd(i);
            return;
        }
    }
    if (e.type == 0 && m_current == -1) m_current = i;
    if (m_armed && e.type == 0 && m_current == i) {
        if (e.open <= m_timer && m_timer <= e.close && (m_cheat || m_pressed == kCode[e.button])) {
            hit(i);
            if (i == m_lastButton) send(kLastButton);
            return;
        }
        if (m_pressed != 0 && m_pressed < 0x10) {
            miss(i);
            if (i == m_lastButton) send(kLastButton);
            return;
        }
    }
}

// FUN_003d75a8's button pass: each button copy on its row, (its time - the window - now) / SecondsPerMeasure x
// MetersPerMeasure left of the anchor's DetectionOffset
void QteGame::placeButtons() {
    world::Mat4 anchor;
    if (m_anchor.empty() || !world::Hud3D_PartWorld(kHud, m_anchor, &anchor, true)) return;
    float rowY[4]{0, 0, 0, 0};
    bool rows[4]{false, false, false, false};
    // (the copies' rows by button: triangle +0x1f0, cross +0x1fc, circle +0x1f8, square +0x1f4)
    const int part[4] = {0, 3, 2, 1};
    for (int b = 0; b < 4; ++b) {
        world::Mat4 m;
        if (!m_rows[part[b]].empty() && world::Hud3D_PartWorld(kHud, m_rows[part[b]], &m, true)) rowY[b] = m.at(1, 3), rows[b] = true;
    }
    const bool igc = m_host.blocked && m_host.blocked();
    const float lo = m_timer - float(m_post) * m_spm, hi = m_timer + float(m_pre) * m_spm;
    const float z = anchor.at(2, 3) + m_zbuf;
    for (size_t i = 0; i < m_events.size(); ++i) {
        const Event& e = m_events[i];
        if (e.type != 0) continue;
        Runtime& r = m_rt[i];
        const std::string key = "qte" + std::to_string(i), goldKey = "qtegold" + std::to_string(i);
        bool show = !(e.open < lo || hi < e.open || igc) && rows[e.button] && !m_prefab[e.button].empty();
        if (show && e.altGroup >= 0)
            if (const auto g = m_groups.find(e.altGroup); g != m_groups.end() && g->second.state != 3) show = false;
        (void)key, (void)goldKey;
        world::World* w = m_host.world;
        if (!show) {
            // (vf 0x28(0): the copy and what its lifetime attached hidden while it is off the rows)
            if (world::Entity* ce = w && r.copy >= 0 ? w->Get(r.copy) : nullptr) w->SetVisible(*ce, false, true);
            continue;
        }
        world::Mat4 xf;
        xf.at(0, 3) = anchor.at(0, 3) - m_detect - (e.open - m_timer) / m_spm * m_mpm;
        xf.at(1, 3) = rowY[e.button];
        xf.at(2, 3) = z;
        // (FUN_0058025c: the button's copy, a HUD-pass prefab in the HUD camera's space, its lifetime by the button, the
        // Gold one for a group's event: it attaches the gold ring STATIC_Dance*Gold itself)
        world::Entity* ce = w && r.copy >= 0 ? w->Get(r.copy) : nullptr;
        if (!ce && w && r.copy < 0) {
            // (the copy's object name: the button's h_410d6de1 / a group's h_db054a33, "CrossButton" / "GoldCrossButtonClone")
            const bool gold = e.group >= 0;
            const std::string& named = gold ? m_buttons[e.button].gold : m_buttons[e.button].lifetime;
            ce = w->SpawnGeom(m_prefab[e.button], xf, (named.empty() ? std::string("qte") : named) + "_" + std::to_string(i));
            if (ce) {
                ce->hudPass = ce->hudSpace = true;
                r.copy = ce->id;
                const std::string script = gold ? kGoldLifetime[e.button] : kButtonLifetime[e.button];
                r.life = m_host.startBound ? m_host.startBound(script, ce->id) : nullptr;
                if (m_host.trace && !r.life) m_host.trace("qte: button lifetime " + script + " not found");
                r.shown = true;
            }
        }
        if (!ce) continue;
        // (vf 0x28(1): shown unless the event is over; a hit one stays hidden by its lifetime, a missed one moves on)
        if (r.state != 2 && r.state != 3) r.shown = true;
        if (r.state != 2 && r.shown && !ce->visible) w->SetVisible(*ce, true, true);
        w->SetTransform(*ce, xf);
    }
}

void QteGame::Update(float dt, uint32_t held, uint32_t pressed, const float sixaxis[3]) {
    if (!m_active) return;
    for (int k = 0; k < 3; ++k) m_sixaxis[k] = sixaxis ? sixaxis[k] : 0.0f;
    m_stateTime += dt;
    const bool blocked = m_host.blocked && m_host.blocked();
    if (m_state == 2) {
        if (m_endDelay <= m_stateTime) {
            hideButtons();
            ape::Hud_Hide(kHud);
            if (m_fadeOut > 0 && m_host.fade) m_host.fade(m_fadeOut, true);
            setState(3);
        }
    } else if (m_state == 3) {
        if (!m_host.fading || !m_host.fading()) {
            if (!m_completeSent) {
                m_completeSent = true;
                if (m_host.trace) m_host.trace("qte: complete");
                if (m_host.fade) m_host.fade(0.25f, false);
                if (m_host.complete) m_host.complete();
                return;
            }
        }
    } else if (m_state == 1) {
        // the music, once the streams are ready (FUN_004431c0): the music before it stopped (FUN_00443444 mode 1)
        if (!m_musicOn && !m_music.empty()) {
            audio::StopMusic(false);
            // (developers: SLY4_QTE_START plays no music, the timer runs on the frames: the stream would start at 0)
            m_musicHandle = std::getenv("SLY4_QTE_START") ? 0 : audio::PlayByName(m_music);
            m_musicOn = true;
            send(kOnStartMusic);
            moodStart();
            if (m_start > 0) {
                m_timer = m_prev = m_start;
                for (size_t i = 0; i < m_events.size(); ++i) {
                    const Event& e = m_events[i];
                    if (m_timer < e.time) m_rt[i].state = 0;
                    else if (e.type != 0 || m_timer < e.appear || e.time <= m_timer) m_rt[i].state = 2;
                    else activate(int(i));
                }
            }
            if (m_host.trace) m_host.trace("qte: music " + m_music + (m_musicHandle ? "" : " (not found)"));
        }
        if (m_host.player && m_host.player->Health() <= 0) {
            if (m_host.trace) m_host.trace("qte: failed (no health)");
            if (m_host.failed) m_host.failed();
            return;
        }
        // FUN_003d7310 (armed only)
        if (m_armed) {
            m_pressed = 0;
            const std::pair<uint32_t, int> map[] = {{0x80u, 2}, {0x40u, 4}, {0x10u, 1}, {0x20u, 8}};
            for (const auto& [bit, code] : map) {
                if (pressed & bit) m_pressed |= code;
                else if (held & bit) m_pressed |= code << 4;
            }
        }
        // the shake's cameras: its loop once the start's clip is over (+0x1dc), the in-game sequence on once the end's
        // is (+0x1dd)
        if (m_camLoopNext && (!m_host.cameraDone || m_host.cameraDone())) {
            cameraClip(m_camLoop, true);
            m_camLoopNext = false;
        }
        if (m_seqNext && (!m_host.cameraDone || m_host.cameraDone())) {
            if (m_host.pauseSequence && !m_sequence.empty()) m_host.pauseSequence(m_sequence, false);
            m_seqNext = false;
        }
        // the timer: the stream's position (and its loops) once the music plays, else the frame's dt
        m_prev = m_timer;
        float t = m_timer + dt;
        if (m_musicOn && m_musicHandle && audio::IsPlaying(m_musicHandle)) t = std::max(m_prev, audio::StreamPosition(m_musicHandle));
        m_timer = t;
        // an IGC's end brings the HUD back while a button is still to come (FUN_0035b984 took it away)
        if (blocked && !m_wasBlocked) ape::Hud_Hide(kHud);
        if (m_wasBlocked && !blocked)
            for (size_t i = 0; i < m_events.size(); ++i)
                if (m_rt[i].state < 2 && m_events[i].type == 0) {
                    showMenu();
                    break;
                }
        // the beat: each whole second of the timer (+ BeatOffset) pulses the menu and starts DanceMiniGame_OnBeat
        if (!blocked && int(m_prev + m_beat) < int(m_timer + m_beat) && !m_groupAnim && !m_shakeActive) {
            const ape::Hud* h = ape::Hud_Find(kHud);
            if (h && h->shown) {
                showMenu();
                if (m_host.startScript)
                    if (ape::Director* d = m_host.startScript("DanceMiniGame_OnBeat")) d->oneShot = true;
            }
        }
        m_wasBlocked = blocked;
        placeButtons();
        m_current = -1;
        m_hit = m_miss = false;
        for (size_t i = 0; i < m_events.size() && m_active; ++i) {
            Runtime& r = m_rt[i];
            const Event& e = m_events[i];
            if (r.state >= 2) {
                if (i == m_events.size() - 1 && m_state != 2) setState(2);
                continue;
            }
            if ((e.type == 2 && m_timer < e.time) || (e.type == 0 && m_timer < e.appear)) break;
            if (r.state == 0 && ((e.type == 0 && e.appear <= m_timer) || (e.type == 2 && e.time <= m_timer && m_armed) ||
                                 (e.type != 0 && e.type != 2 && e.time <= m_timer)))
                activate(int(i));
            if (r.state == 1) active(int(i), dt);
        }
        if (m_armed && !m_miss && !m_hit && m_pressed != 0 && m_pressed < 0x10) miss(-1);
    }
    // the idle pass (every state): the player's anim over -> the mood's idle (after a group's anim: armed again).
    // (While an IGC is queued its scope holds the character, FUN_0042c328: not the minigame's.)
    if (!blocked && m_host.playerEntity)
        if (world::Entity* e = m_host.playerEntity(); e && (!e->player.clip || e->player.done)) {
            if (m_groupAnim) m_armed = true, m_groupAnim = false;
            playerAnim(m_idles[m_mood].anim);
        }
}

}  // namespace cane::sly4
