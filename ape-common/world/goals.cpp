#include "goals.h"

#include <algorithm>
#include <cstdio>
#include <functional>

namespace world {

namespace {

const uint32_t kGoalSet = ape::HashName("GoalSet"), kGoalScore = ape::HashName("GoalScore"),
               kWait = ape::HashName("Wait"), kGoalTimer = ape::HashName("GoalTimer"), kScript = ape::HashName("script"),
               kEntity = ape::HashName("Entity"), kType = ape::HashName("Type"),
               kButtonGoal = 0x21c65c77u,   // <h_21c65c77 Button="Jump">: the player used an ability
               kActiveGoal = 0xc766004cu,   // <h_c766004c Op="active" target><Entity/>: the player used that entity (a teleporter)
               kPhotoGoal = 0x1a2767deu,    // <h_1a2767de msgFail><Entity Name angle DistMin DistMax .../>: a photo of each entity
                                            // (Sly 4 FUN_0032b358; done when every entity was photographed, FUN_0032bcd0)
               kButton = ape::HashName("Button"),
               kDisable = ape::HashName("Disable"),
               kAll = ape::HashName("ALL"), kOr = ape::HashName("OR"), kNor = ape::HashName("NOR"),
               kSequential = ape::HashName("SEQUENTIAL");
// script Types (the parser's table: OnActivate 0, onComplete .., the "AndResetComplete" variants also run when a
// later checkpoint skips the goal; "fromReset" ones only then)
const uint32_t kOnActivate = ape::HashName("onActivate"), kOnComplete = ape::HashName("onComplete"),
               kOnActivateReset = ape::HashName("onActivateAndResetComplete"),
               kOnCompleteReset = ape::HashName("onCompleteAndResetComplete"),
               kFromResetActivate = ape::HashName("fromResetActivate"),
               kFromResetComplete = ape::HashName("fromResetComplete");
const uint32_t kOnFail = ape::HashName("OnFail");
enum When : uint32_t { WhenActivate = 1, WhenComplete = 2, WhenSkipped = 3, WhenResetActivate = 4, WhenFail = 5 };
// a GoalSet's own script attributes (the parser FUN_00322d88 turns each into a script entry, FUN_00322ac0: type
// 0 activate / 1 fail / 2 complete / 3 reset complete; cutscene; the goal waits for it)
struct SetScript {
    uint32_t attr;
    When when;
    bool skipped;   // also when a later checkpoint skips the goal (ScriptComplete: types 3 and 2)
    bool cutscene, wait;
    bool playOnce = false;
};
const SetScript kSetScripts[] = {
    {ape::HashName("CutsceneActivate"), WhenActivate, false, true, true, true},
    {0x94fe720cu, WhenActivate, false, true, false},   // (the minigames' "AlterEgoBegin")
    {ape::HashName("CutsceneComplete"), WhenComplete, false, true, false},
    // (CutsceneFail: the host plays it and then puts the player back at the checkpoint, GoalHost::failed)
    {ape::HashName("ScriptActivate"), WhenActivate, false, false, false},
    {ape::HashName("ScriptComplete"), WhenComplete, true, false, false},
    {ape::HashName("ScriptFail"), WhenFail, false, false, false},
};

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(name);
    return v ? v : "";
}

}  // namespace

struct Goals::Node {
    enum Kind { Set, Score, Wait, Button, Timer, Element } kind = Set;
    bool started = false;   // (an Element: the host was told to start it)
    // (an Element that is a top-level goal kind of its own, Sly 4's QTE goal h_7a6e6b01: the goal's set holds it as its
    // one child on the same node; the set runs the node's scripts and entries, the element only plays)
    bool proxy = false;
    bool failed = false;    // (an Element: the host reported its failure, Goals::ElementFailed)
    ape::XmbNode xml;
    std::string name;
    uint32_t op = kAll;
    std::vector<std::unique_ptr<Node>> children;
    bool active = false, done = false;
    std::vector<std::pair<uint32_t, size_t>> playedScripts;
    // score
    std::string scoreType;
    std::string compare;
    int target = 0, count = 0;
    std::vector<std::string> entities, types;
    std::vector<bool> got;   // (a photo goal: which entities were photographed)
    // (Sly 4's counters, FUN_00322d88: CounterType +0x8a4, CounterOffset +0x8a8, Counted the flag 0x100 at +0x14 (default
    // on), h_28d7a4a5 +0x8b7 (default on: a score's total shown))
    std::string counterType;
    int counterOffset = 0;
    bool counted = true, counterTotal = true;
    // wait / timer
    float limit = 0, elapsed = 0;
    std::string button;
    size_t step = 0;   // SEQUENTIAL: the child being worked on
};

namespace {

std::unique_ptr<Goals::Node> parse(const ape::XmbNode& xml, const std::vector<uint32_t>& claimed) {
    auto n = std::make_unique<Goals::Node>();
    n->xml = xml;
    const uint32_t k = xml.NameHash();
    n->counterType = attr(xml, "CounterType");
    xml.GetInt(ape::HashName("CounterOffset"), &n->counterOffset, 0);
    xml.GetBool(ape::HashName("Counted"), &n->counted, true);
    xml.GetBool(0x28d7a4a5u, &n->counterTotal, true);
    if (k == kGoalSet) {
        n->kind = Goals::Node::Set;
        n->name = attr(xml, "Name");
        uint32_t op = kAll;
        xml.GetU32(ape::HashName("Op"), &op, kAll);
        n->op = op;
        for (ape::XmbNode c = xml.FirstChild(); c; c = c.NextSibling()) {
            const uint32_t ck = c.NameHash();
            if (ck == kGoalSet || ck == kGoalScore || ck == kWait || ck == kButtonGoal || ck == kGoalTimer || ck == kActiveGoal ||
                ck == kPhotoGoal || std::find(claimed.begin(), claimed.end(), ck) != claimed.end())
                n->children.push_back(parse(c, claimed));
        }
    } else if (k == kGoalScore || k == kActiveGoal) {
        n->kind = Goals::Node::Score;
        // (an "active" goal counts the player's uses of its entities: the event "active", reached at its target)
        n->scoreType = k == kActiveGoal ? "active" : attr(xml, "scoreType");
        n->compare = k == kActiveGoal ? "greater_equal" : attr(xml, "Op");
        // (an "active" goal without a target: one use, Spiked Sushi's poison plants)
        xml.GetInt(ape::HashName("target"), &n->target, k == kActiveGoal ? 1 : 0);
        for (ape::XmbNode e = xml.FirstChild(kEntity); e; e = e.NextSibling(kEntity)) n->entities.push_back(attr(e, "Name"));
        for (ape::XmbNode t = xml.FirstChild(kType); t; t = t.NextSibling(kType)) n->types.push_back(attr(t, "Name"));
        // (a custom score names its event: customData="KilledKeyRat", the directors' ScoreEvent Data)
        if (ape::HashName(n->scoreType) == ape::HashName("custom") && !attr(xml, "customData").empty())
            n->types.push_back(attr(xml, "customData"));
    } else if (k == kPhotoGoal) {
        // (each <Entity> once: the event "photo" with its name; the count is the entities photographed)
        n->kind = Goals::Node::Score;
        n->scoreType = "photo";
        n->compare = "greater_equal";
        for (ape::XmbNode e = xml.FirstChild(kEntity); e; e = e.NextSibling(kEntity)) n->entities.push_back(attr(e, "Name"));
        n->target = int(n->entities.size());
    } else if (k == kWait || k == kGoalTimer) {
        n->kind = k == kWait ? Goals::Node::Wait : Goals::Node::Timer;
        xml.GetFloat(ape::HashName(k == kWait ? "time" : "limit"), &n->limit, 0);
    } else if (std::find(claimed.begin(), claimed.end(), k) != claimed.end()) {
        n->kind = Goals::Node::Element;   // (the host's: met when it reports ElementDone)
    } else if (k == kButtonGoal) {
        n->kind = Goals::Node::Button;
        if (const char* b = xml.GetString(kButton)) n->button = b;
    }
    return n;
}

bool scoreMet(const Goals::Node& n) {
    const uint32_t c = ape::HashName(n.compare);
    if (c == ape::HashName("greater")) return n.count > n.target;
    if (c == ape::HashName("less")) return n.count < n.target;
    if (c == ape::HashName("less_equal")) return n.count <= n.target;
    if (c == ape::HashName("equal")) return n.count == n.target;
    return n.count >= n.target;   // greater_equal (the default)
}

// a child that is a fail condition (a NOR set) rather than something to complete
bool isCondition(const Goals::Node& n) { return n.kind == Goals::Node::Set && n.op == kNor; }

bool satisfied(const Goals::Node& n);
bool norTripped(const Goals::Node& n) {
    for (const auto& c : n.children)
        if (c->kind == Goals::Node::Score ? scoreMet(*c) : c->kind == Goals::Node::Timer ? c->elapsed >= c->limit && c->limit > 0
                                                                                           : satisfied(*c))
            return true;
    return false;
}

bool satisfied(const Goals::Node& n) {
    switch (n.kind) {
    case Goals::Node::Score: return scoreMet(n);
    case Goals::Node::Wait: return n.elapsed >= n.limit;
    case Goals::Node::Timer: return n.limit > 0 && n.elapsed >= n.limit;
    case Goals::Node::Button: return n.count > 0;
    case Goals::Node::Element: return n.count > 0;
    case Goals::Node::Set: break;
    }
    if (n.done) return true;
    size_t parts = 0, met = 0;
    for (const auto& c : n.children) {
        if (isCondition(*c)) continue;
        ++parts;
        met += satisfied(*c) ? 1 : 0;
    }
    if (n.op == kSequential) return n.step >= parts;
    if (n.op == kOr) return parts == 0 || met > 0;
    return met == parts;
}

template <class F>
void forActive(Goals::Node& n, F&& f) {
    if (!n.active || n.done) return;
    f(n);
    for (auto& c : n.children) forActive(*c, f);
}

}  // namespace

Goals::Goals() = default;
Goals::~Goals() = default;

void Goals::trace(const std::string& line) {
    if (m_host.trace) m_host.trace(line);
}

void Goals::Load(const ape::XmbNode& root) {
    Clear();
    for (ape::XmbNode g = root.FirstChild(); g; g = g.NextSibling()) {
        if (g.NameHash() == kGoalSet) {
            m_top.push_back(parse(g, m_claimed));
            continue;
        }
        // (Sly 4) a goal kind of its own at the top level that the host plays (the parser FUN_00322d88 makes every
        // kind a goal with the same common record: Name, Text, checkPoint, msgFail, its <script> / <SpawnerGroup>
        // children; Pretty in Pinker's "Play Dance MiniGame!" is the QTE goal h_7a6e6b01, FUN_0033a520). Other
        // unknown kinds stay out, as before.
        if (std::find(m_claimed.begin(), m_claimed.end(), g.NameHash()) == m_claimed.end()) continue;
        auto set = std::make_unique<Node>();
        set->xml = g;
        set->name = attr(g, "Name");
        set->counterType = attr(g, "CounterType");
        auto el = parse(g, m_claimed);
        el->proxy = true;
        set->children.push_back(std::move(el));
        m_top.push_back(std::move(set));
    }
}

void Goals::Clear() {
    m_top.clear();
    m_current = -1;
    m_started = m_waiting = m_tickerPending = false;
    m_cutscenes.clear();
    m_lists.clear();
    m_holds.clear();
    m_lifetime = nullptr;
}

std::string Goals::CurrentName() const {
    return m_current >= 0 && size_t(m_current) < m_top.size() ? m_top[size_t(m_current)]->name : std::string();
}

void Goals::runScripts(Node& set, uint32_t when, bool cutsceneWaits) {
    ScriptList list;
    size_t slot = 0;
    for (ape::XmbNode s = set.xml.FirstChild(kScript); s; s = s.NextSibling(kScript), ++slot) {
        const uint32_t type = ape::HashName(attr(s, "Type"));
        bool run = false;
        switch (when) {
        case WhenActivate: run = type == kOnActivate || type == kOnActivateReset; break;
        case WhenResetActivate: run = type == kOnActivate || type == kOnActivateReset || type == kFromResetActivate; break;
        case WhenComplete: run = type == kOnComplete || type == kOnCompleteReset; break;
        case WhenSkipped: run = type == kOnActivateReset || type == kOnCompleteReset || type == kFromResetComplete; break;
        }
        if (when == WhenFail) run = type == kOnFail;
        if (!run || !m_host.startScript) continue;
        ListItem it;
        it.node = &set;
        it.name = attr(s, "Name");
        it.slot = slot;
        s.GetBool(ape::HashName("IsCutscene"), &it.cutscene, false);
        // (a skipped goal's cutscenes are not replayed)
        if (it.cutscene && when == WhenSkipped) continue;
        s.GetBool(ape::HashName("PlayOnce"), &it.playOnce, false);
        it.event = when == WhenResetActivate && type != kFromResetActivate ? uint32_t(WhenActivate) : when;
        it.goalWaits = it.cutscene && cutsceneWaits && type == kOnComplete;
        list.items.push_back(std::move(it));
    }
    // the set's own attributes (CutsceneActivate="Breakout_Binocucom_ExtSweep", CutsceneComplete, ScriptActivate ...)
    if (m_host.startScript && (set.kind == Node::Set || set.kind == Node::Score))
        for (size_t i = 0; i < std::size(kSetScripts); ++i) {
            const SetScript& ss = kSetScripts[i];
            const bool run = ss.when == when || (when == WhenResetActivate && ss.when == WhenActivate) ||
                             (when == WhenSkipped && ss.skipped);
            if (!run) continue;
            const char* name = set.xml.GetString(ss.attr);
            if (!name || !*name) continue;
            ListItem it;
            it.node = &set;
            it.name = name;
            it.slot = slot + i;
            it.event = when == WhenResetActivate ? uint32_t(WhenActivate) : when;
            it.cutscene = ss.cutscene;
            it.playOnce = ss.playOnce;
            it.goalWaits = ss.cutscene && when == WhenComplete && cutsceneWaits;
            it.hold = ss.cutscene && ss.wait && (when == WhenActivate || when == WhenResetActivate);
            list.items.push_back(std::move(it));
        }
    if (!list.items.empty()) {
        const auto at = m_lists.insert(m_lists.end(), std::move(list));
        if (pump(*at)) m_lists.erase(at);
    }
    // the goal's LifetimeScript runs while it is active (a set's; a score's own LifetimeScript, which the original
    // drives with "Score" / "score<N>" states in FUN_0033f0c8, is not ported yet)
    if (set.kind == Node::Set && (when == WhenActivate || when == WhenResetActivate)) {
        if (const char* life = set.xml.GetString("LifetimeScript"); life && *life && !m_lifetime) {
            m_lifetime = m_host.startScript(life, false);
            trace(std::string("goal lifetime script ") + life);
        }
    }
}

bool Goals::pump(ScriptList& list) {
    for (;;) {
        if (list.running) {
            // FUN_003250a0: a cutscene holds the list while it is queued or plays (FUN_0046c770). (The original also
            // holds the list behind a started non-cutscene script until FUN_004cf6a0 calls its instance done and no
            // scope of its name has tasks (FUN_0042c22c); not ported: what FUN_004cf6a0's +0x32 counts as done is
            // unverified, and the director's Finished() kept Paris' TimeMachine_Setup 27 frames, not its 0.1 s.)
            if (list.runningCutscene && m_host.running && m_host.running(list.running)) return false;
            list.running = nullptr;
        }
        if (list.next >= list.items.size()) return true;
        const ListItem it = list.items[list.next++];
        Node& set = *it.node;
        // FUN_0032549c retains the started flag of PlayOnce descriptors through reset.
        const auto key = std::pair{it.event, it.slot};
        if (it.playOnce && std::find(set.playedScripts.begin(), set.playedScripts.end(), key) != set.playedScripts.end()) continue;
        if (it.playOnce) set.playedScripts.push_back(key);
        void* script = m_host.startScript(it.name, it.cutscene);
        trace("goal script " + it.name + (it.cutscene ? " (cutscene)" : ""));
        if (!script) continue;
        if (it.goalWaits) m_cutscenes.push_back(script);
        if (it.hold) m_holds.push_back(script);
        list.running = script;
        list.runningCutscene = it.cutscene;
    }
}

void Goals::pumpLists() {
    for (auto it = m_lists.begin(); it != m_lists.end();)
        if (pump(*it)) it = m_lists.erase(it);
        else ++it;
}

void Goals::endLifetime() {
    if (m_lifetime && m_host.stopScript) m_host.stopScript(m_lifetime);
    m_lifetime = nullptr;
    m_holds.clear();
}

namespace {

// A goal node's Trigger / Spawner / SpawnerGroup / teleporter entries (FUN_00322d88 builds them: Disable at +9,
// h_3b757a97 at +0xa). FUN_003260f0 applies them through FUN_003218b0 when the node becomes active (state 4: on) and
// again when it completes (state 5: off); Disable inverts the value, and an entry with h_3b757a97 acts once only (its
// +0xb is set the first time). So a plain <Trigger> is on while its goal runs and off after it; Paris' TriggerSlam_Sly01
// (h_3b757a97 Disable) goes off for good; most spawner groups (h_3b757a97) stay as their goal left them.
void enableChildren(Goals::Node& set, const GoalHost& host, bool activating) {
    if (!host.enable) return;
    static const uint32_t kinds[] = {ape::HashName("Spawner"), ape::HashName("SpawnerGroup"), ape::HashName("Trigger"),
                                     ape::HashName("teleporter")};
    for (ape::XmbNode c = set.xml.FirstChild(); c; c = c.NextSibling()) {
        const uint32_t k = c.NameHash();
        if (std::find(std::begin(kinds), std::end(kinds), k) == std::end(kinds)) continue;
        bool disable = false, once = false;
        c.GetBool(kDisable, &disable, false);
        c.GetBool(0x3b757a97u, &once, false);
        if (!activating && once) continue;
        host.enable(k, attr(c, "Name"), activating != disable, c);
    }
}

// a node that is done: its entries as its completion left them (activation, then completion)
void settleChildren(Goals::Node& set, const GoalHost& host) {
    enableChildren(set, host, true);
    enableChildren(set, host, false);
}

}  // namespace

// the elements the host plays (GoalHost::element) end with their goal
void Goals::endElements() {
    if (m_current < 0 || size_t(m_current) >= m_top.size()) return;
    std::function<void(Node&)> end = [&](Node& n) {
        if (n.kind == Node::Element && n.started) {
            n.started = false;
            if (m_host.element) m_host.element(&n, n.xml, false);
        }
        for (auto& c : n.children) end(*c);
    };
    end(*m_top[size_t(m_current)]);
}

void Goals::ElementDone(void* handle) {
    if (m_current < 0 || m_waiting) return;
    forActive(*m_top[size_t(m_current)], [&](Node& n) {
        if (&n == handle && n.kind == Node::Element) n.count = 1;
    });
}

void Goals::ElementFailed(void* handle) {
    if (m_current < 0 || m_waiting) return;
    forActive(*m_top[size_t(m_current)], [&](Node& n) {
        if (&n == handle && n.kind == Node::Element) n.failed = true;
    });
}

void Goals::activate(int index, bool fromReset) {
    endElements();
    if (index < 0 || size_t(index) >= m_top.size()) {
        endLifetime();
        m_current = -1;
        trace("goals done");
        return;
    }
    endLifetime();
    m_current = index;
    Node& g = *m_top[size_t(index)];
    trace("goal activate " + g.name);
    if (m_host.activated) m_host.activated(g.xml);
    // the set and its children (a SEQUENTIAL set only its current child)
    m_tickerPending = false;
    std::function<void(Node&)> on = [&](Node& n) {
        markTicker(n);
        n.active = true;
        n.done = false;
        n.count = 0;
        n.elapsed = 0;
        n.step = 0;
        n.started = false;
        n.got.assign(n.entities.size(), false);
        n.failed = false;
        if (n.proxy) return;   // (its node's scripts are the set's)
        // (every goal node has its own script lists, FUN_00322d88 -> FUN_00322ac0; the base goal's FUN_003252d8 runs
        // list 0 while the node is active: a score's or photo goal's onActivate as well as a set's)
        if (n.kind != Node::Set) return runScripts(n, WhenActivate, false);
        enableChildren(n, m_host, true);
        runScripts(n, fromReset && &n == &g ? WhenResetActivate : WhenActivate, false);
        for (size_t i = 0; i < n.children.size(); ++i) {
            Node& c = *n.children[i];
            if (n.op == kSequential && !isCondition(c) && i != n.step) continue;
            on(c);
        }
    };
    on(g);
}

void Goals::complete(int index) {
    Node& g = *m_top[size_t(index)];
    endElements();
    g.done = true;
    trace("goal complete " + g.name);
    enableChildren(g, m_host, false);
    endLifetime();
    runScripts(g, WhenComplete, true);
    m_waiting = !m_cutscenes.empty() || completeCutscenesPending();
    if (!m_waiting) activate(index + 1, false);
}

// FUN_00326a58, a child entering state 4: with its ticker flag (+0x99c, h_cbba30ad default 1) and its text (vf 0x30)
// not empty, the pending bit of its top-level goal (+0x998's entry in GameApp +0x10c0)
void Goals::markTicker(const Node& n) {
    int32_t flag = 1;
    n.xml.GetInt(0xcbba30adu, &flag, 1);
    if (flag && !attr(n.xml, "Text").empty()) m_tickerPending = true;
}

std::string Goals::TickerText() const {
    if (m_current < 0 || size_t(m_current) >= m_top.size()) return {};
    const auto text = [](const auto& self, const Node& n) -> std::string {
        if (n.kind == Node::Set && n.active && !n.done)
            for (const auto& c : n.children) {
                if (!c->active || c->done) continue;
                int32_t flag = 1;
                c->xml.GetInt(0xcbba30adu, &flag, 1);
                if (!flag) continue;
                if (std::string t = self(self, *c); !t.empty()) return t;
            }
        return attr(n.xml, "Text");
    };
    return text(text, *m_top[size_t(m_current)]);
}

bool Goals::TakeTicker(std::string* text) {
    if (!m_tickerPending) return false;
    m_tickerPending = false;
    text->clear();
    // (FUN_002e4aac: shown only while the goal is in state 4, active; FUN_002e2104: of the level that runs)
    if (m_current >= 0 && size_t(m_current) < m_top.size() && !m_top[size_t(m_current)]->done && !m_waiting) {
        int32_t flag = 1;
        m_top[size_t(m_current)]->xml.GetInt(0xcbba30adu, &flag, 1);
        if (flag) *text = TickerText();
    }
    return true;
}

bool Goals::CompleteCurrent() {
    if (!m_started || m_current < 0 || m_waiting || size_t(m_current) >= m_top.size()) return false;
    complete(m_current);
    return true;
}

bool Goals::Start(const std::string& goal) {
    m_started = true;
    int at = 0;
    if (!goal.empty()) {
        at = -1;
        for (size_t i = 0; i < m_top.size(); ++i)
            if (m_top[i]->name == goal) at = int(i);
        if (at < 0) return false;
        // the goals before it count as done: their persistent state (spawner groups, the "reset complete" scripts)
        // the nested sets' too, as the cutscene-skip replay below: Japan_OpAltSick's "Unlock the rollers"
        // keeps PadLock_A_Invisible / PadLock_B_Invisible fromResetComplete in its SEQUENTIAL children
        const auto skip = [this](const auto& recurse, Node& n) -> void {
            runScripts(n, WhenSkipped, false);
            for (auto& child : n.children)
                if (child->kind == Node::Set) recurse(recurse, *child);
        };
        for (int i = 0; i < at; ++i) {
            Node& g = *m_top[size_t(i)];
            settleChildren(g, m_host);
            skip(skip, g);
            g.done = true;
        }
    }
    activate(at, !goal.empty());
    return true;
}

Goals::ReloadState Goals::CaptureForReload() const {
    auto capture = [](const auto& recurse, const Node& n) -> ReloadState::NodeState {
        ReloadState::NodeState state{n.active, n.done, n.count, n.elapsed, n.step, n.got, n.playedScripts, {}};
        for (const auto& child : n.children) state.children.push_back(recurse(recurse, *child));
        return state;
    };
    ReloadState state{m_started, m_current, {}, m_tickerPending};
    for (const auto& goal : m_top) state.top.push_back(capture(capture, *goal));
    return state;
}

void Goals::ResumeAfterCutsceneSkip(const ReloadState& state) {
    // The goal document is reloaded from the same job. Only live director and element handles are rebuilt.
    const auto restore = [](const auto& recurse, Node& n, const ReloadState::NodeState& saved) -> void {
        n.active = saved.active;
        n.done = saved.done;
        n.count = saved.count;
        n.elapsed = saved.elapsed;
        n.step = saved.step;
        n.got = saved.photographed;
        n.playedScripts = saved.playedScripts;
        for (size_t i = 0; i < std::min(n.children.size(), saved.children.size()); ++i)
            recurse(recurse, *n.children[i], saved.children[i]);
    };
    for (size_t i = 0; i < std::min(m_top.size(), state.top.size()); ++i) restore(restore, *m_top[i], state.top[i]);
    m_started = state.started;
    m_current = state.current;
    m_tickerPending = state.tickerPending;
    if (!m_started || m_current < 0 || size_t(m_current) >= m_top.size()) {
        m_current = -1;
        return;
    }
    Node& current = *m_top[size_t(m_current)];
    const int resume = m_current + int(current.done);
    // A completed goal's cinematic no longer holds the next activation after the queue is cleared.
    // Rebuild the level's state from the completed goals' reset-complete events.
    const auto replay = [this](const auto& recurse, Node& n, uint32_t event) -> void {
        if (n.kind == Node::Set && n.done) settleChildren(n, m_host);
        else if (n.kind == Node::Set) enableChildren(n, m_host, true);
        runScripts(n, event, false);
        for (auto& child : n.children)
            if (child->active) recurse(recurse, *child, child->done || event == WhenSkipped ? WhenSkipped : WhenResetActivate);
    };
    for (int i = 0; i < resume; ++i) {
        Node& goal = *m_top[size_t(i)];
        if (goal.done) replay(replay, goal, WhenSkipped);
    }
    if (current.done) {
        activate(resume, true);
        return;
    }
    trace("goal restore " + current.name);
    if (m_host.activated) m_host.activated(current.xml);
    replay(replay, current, WhenResetActivate);
}

bool Goals::completeCutscenesPending() const {
    for (const ScriptList& l : m_lists)
        for (size_t i = l.next; i < l.items.size(); ++i)
            if (l.items[i].goalWaits) return true;
    return false;
}

void Goals::Update(float dt) {
    pumpLists();
    if (m_waiting) {
        m_cutscenes.erase(std::remove_if(m_cutscenes.begin(), m_cutscenes.end(),
                                         [&](void* s) { return !m_host.running || !m_host.running(s); }),
                          m_cutscenes.end());
        if (!m_cutscenes.empty() || completeCutscenesPending()) return;
        m_waiting = false;
        activate(m_current + 1, false);
        return;
    }
    if (m_current < 0) return;
    Node& g = *m_top[size_t(m_current)];
    // (the activation cutscene: the goal's scores and timers wait for it)
    if (!m_holds.empty()) {
        m_holds.erase(std::remove_if(m_holds.begin(), m_holds.end(), [&](void* s) { return !m_host.running || !m_host.running(s); }),
                      m_holds.end());
        if (!m_holds.empty()) return;
        trace("goal activation cutscene over: " + g.name);
    }
    // the host's elements start once the activation cutscene is over
    forActive(g, [&](Node& n) {
        if (n.kind == Node::Element && !n.started) {
            n.started = true;
            if (m_host.element) m_host.element(&n, n.xml, true);
        }
    });
    // timers
    forActive(g, [&](Node& n) {
        if (n.kind == Node::Wait || n.kind == Node::Timer) n.elapsed += dt;
    });
    // fail conditions (a NOR set's score met)
    bool failed = false;
    // (an element the host reports failed: the goal fails with its own msgFail, as the QTE goal's message 0xe sets
    // state 6 in FUN_00328a04; the set of a top-level element kind is that node)
    forActive(g, [&](Node& n) {
        for (auto& c : n.children)
            if (!failed && c->active && c->kind == Node::Element && c->failed) {
                failed = true;
                c->failed = false;
                trace("goal failed " + g.name);
                if (m_host.failed) m_host.failed(n.xml);
                runScripts(g, WhenFail, false);
            }
    });
    forActive(g, [&](Node& n) {
        for (auto& c : n.children)
            if (!failed && c->active && isCondition(*c) && norTripped(*c)) {
                failed = true;
                trace("goal failed " + g.name);
                if (m_host.failed) m_host.failed(c->xml);
                runScripts(*c, WhenFail, false);
                runScripts(g, WhenFail, false);
            }
    });
    if (failed) {
        activate(m_current, true);
        return;
    }
    // nested sets completing (deepest first), SEQUENTIAL sets advancing
    std::function<bool(Node&)> settle = [&](Node& n) -> bool {
        if (n.kind != Node::Set) return satisfied(n);
        if (n.done) return true;
        for (size_t i = 0; i < n.children.size(); ++i) {
            Node& c = *n.children[i];
            if (!c.active || isCondition(c)) continue;
            const bool met = settle(c);
            if (met && c.kind != Node::Set && !c.done) {
                // a met score / photo / ability goal / wait is complete (state 5: FUN_0033f0c8 stops counting) and
                // runs its own onComplete scripts (list 2, FUN_003252d8 -> FUN_003250a0), e.g. Paris' triggerEnter
                // score MurrayCombatEnd -> ScoreEvent MurrayCombatEndVar, which completes Basic Combat's OR set; the
                // attribute scripts too (Spiked Sushi's plants: CutsceneComplete SpikedSushi_IGC_Collect_Seed1)
                c.done = true;
                if (!c.proxy) runScripts(c, WhenComplete, false);
            }
            if (met && c.kind == Node::Set && !c.done && &c != &g) {
                c.done = true;
                trace("goal part complete " + (c.name.empty() ? g.name : c.name));
                enableChildren(c, m_host, false);
                runScripts(c, WhenComplete, false);
            }
            if (met && n.op == kSequential && i == n.step) {
                // the next child of a sequence
                for (++n.step; n.step < n.children.size() && isCondition(*n.children[n.step]); ++n.step) {}
                if (n.step < n.children.size()) {
                    Node& next = *n.children[n.step];
                    std::function<void(Node&)> on = [&](Node& x) {
                        markTicker(x);
                        x.active = true;
                        if (x.kind != Node::Set) return runScripts(x, WhenActivate, false);
                        enableChildren(x, m_host, true);
                        runScripts(x, WhenActivate, false);
                        for (size_t j = 0; j < x.children.size(); ++j)
                            if (!(x.op == kSequential && !isCondition(*x.children[j]) && j != x.step)) on(*x.children[j]);
                    };
                    on(next);
                }
            }
        }
        return satisfied(n);
    };
    if (settle(g)) complete(m_current);
}

void Goals::Event(const std::string& scoreType, const std::string& entity, const std::string& type, int amount) {
    if (m_current < 0 || m_waiting) return;
    const uint32_t st = ape::HashName(scoreType);
    forActive(*m_top[size_t(m_current)], [&](Node& n) {
        if (n.kind != Node::Score || ape::HashName(n.scoreType) != st) return;
        if (st == ape::HashName("photo")) {   // (each entity counts once)
            n.got.resize(n.entities.size(), false);
            for (size_t i = 0; i < n.entities.size(); ++i)
                if (!n.got[i] && ape::HashName(n.entities[i]) == ape::HashName(entity)) n.got[i] = true, ++n.count;
            return;
        }
        bool match = n.entities.empty() && n.types.empty();
        for (const std::string& e : n.entities) match |= ape::HashName(e) == ape::HashName(entity);
        for (const std::string& t : n.types) match |= ape::HashName(t) == ape::HashName(type);
        if (match) n.count += amount;
    });
}

std::vector<std::pair<std::string, std::string>> Goals::Wanted() const {
    std::vector<std::pair<std::string, std::string>> out;
    if (m_current < 0 || m_waiting) return out;
    std::function<void(const Node&, bool)> walk = [&](const Node& n, bool condition) {
        if (!n.active || n.done) return;
        if (n.kind == Node::Score && !condition && !scoreMet(n)) {
            for (size_t i = 0; i < n.entities.size(); ++i)
                if (i >= n.got.size() || !n.got[i]) out.emplace_back(n.scoreType, n.entities[i]);
            // (a score on definitions: "type:<Name>"; on anything: "")
            for (const std::string& t : n.types) out.emplace_back(n.scoreType, "type:" + t);
            if (n.entities.empty() && n.types.empty()) out.emplace_back(n.scoreType, std::string());
        }
        if (n.kind == Node::Button && !condition && n.count == 0) out.emplace_back("button", n.button);
        for (const auto& c : n.children) walk(*c, condition || isCondition(*c));
    };
    walk(*m_top[size_t(m_current)], false);
    return out;
}

namespace {
// the goal's vf 0x34 (FUN_00327928 for the GoalSet kinds, FUN_0033f8d0 for GoalScore, else FUN_00769afc: none)
bool nodeCounter(const Goals::Node& n, Goals::Counter* out) {
    if (n.kind == Goals::Node::Set) {
        if (n.counterType.empty()) {
            for (const auto& c : n.children)
                if (nodeCounter(*c, out)) return true;
            return false;
        }
        out->type = n.counterType;
        out->done = out->total = n.counterOffset;
        for (const auto& c : n.children) {
            if (!c->counted) continue;
            if (c->done) ++out->done;   // (vf 0x38: the child completed, state 5)
            ++out->total;
        }
        return true;
    }
    if (n.kind != Goals::Node::Score || n.xml.NameHash() != kGoalScore || n.counterType.empty()) return false;
    out->type = n.counterType;
    out->done = n.done ? n.target : n.count + n.counterOffset;
    out->total = n.counterTotal ? n.target + n.counterOffset : 0;
    return true;
}
}  // namespace

bool Goals::ActiveCounter(Counter* out) const {
    if (m_current < 0 || m_waiting) return false;
    const Node& g = *m_top[size_t(m_current)];
    if (!g.active || g.done) return false;
    Counter c;
    if (!nodeCounter(g, &c) || c.type.empty()) return false;
    if (out) *out = c;
    return true;
}

bool Goals::ActiveTimer(float* left) const {
    if (m_current < 0 || m_waiting) return false;
    bool found = false;
    std::function<void(const Node&)> walk = [&](const Node& n) {
        if (found || !n.active || n.done) return;
        if (n.kind == Node::Timer && n.limit > 0) {
            if (left) *left = std::max(0.0f, n.limit - n.elapsed);
            found = true;
            return;
        }
        for (const auto& c : n.children) walk(*c);
    };
    walk(*m_top[size_t(m_current)]);
    return found;
}

std::vector<ape::XmbNode> Goals::PhotoTargets() const {
    std::vector<ape::XmbNode> out;
    if (m_current < 0 || m_waiting) return out;
    std::function<void(const Node&)> walk = [&](const Node& n) {
        if (!n.active || n.done) return;
        if (n.kind == Node::Score && n.scoreType == "photo") {
            size_t i = 0;
            for (ape::XmbNode e = n.xml.FirstChild(kEntity); e; e = e.NextSibling(kEntity), ++i)
                if (i >= n.got.size() || !n.got[i]) out.push_back(e);
        }
        for (const auto& c : n.children) walk(*c);
    };
    walk(*m_top[size_t(m_current)]);
    return out;
}

std::vector<std::string> Goals::Waypoints() const {
    std::vector<std::string> out;
    for (const WaypointEntry& e : WaypointEntries()) out.push_back(e.name);
    return out;
}

std::vector<Goals::WaypointEntry> Goals::WaypointEntries() const {
    std::vector<WaypointEntry> out;
    if (m_current < 0 || m_waiting) return out;
    static const uint32_t kShowMarker = ape::HashName("ShowMarker"), kMarkerDef = ape::HashName("MarkerDef"),
                          kOffset = ape::HashName("OFFSET"), kHideMarker = ape::HashName("HideMarker");
    constexpr uint32_t kMarker = 0x5f3bc8f0u,      // <h_5f3bc8f0 Entity OFFSET MarkerDef ...> (FUN_0033322c)
                       kRecordGoal = 0x2dff7805u,  // (the binocucom's recording)
                       kFollowGoal = 0x11f2cc84u;  // (FUN_00331a78)
    const float zero[3]{0, 0, 0};
    std::function<void(const Node&, bool)> walk = [&](const Node& n, bool condition) {
        if (!n.active || n.done) return;
        if (n.kind == Node::Score && !condition && !scoreMet(n)) {
            const uint32_t tag = n.xml.NameHash();
            const char* kind = tag == kPhotoGoal ? "binoPhoto" : tag == kRecordGoal ? "binoRecord"
                             : tag == kFollowGoal ? "follow" : "entity";
            size_t i = 0;
            for (ape::XmbNode e = n.xml.FirstChild(kEntity); e; e = e.NextSibling(kEntity), ++i) {
                bool show = false;
                e.GetBool(kShowMarker, &show, false);
                if (!show || (i < n.got.size() && n.got[i]) || i >= n.entities.size()) continue;
                WaypointEntry w{n.entities[i], n.scoreType, e};
                w.kind = kind;
                if (const char* d = e.GetString(kMarkerDef)) w.markerDef = d;
                e.GetVec3(0x4a4d4d4du, w.offset, zero);
                e.GetBool(kHideMarker, &w.hideMarker, false);
                out.push_back(std::move(w));
            }
        }
        // (a set's marker element: its entity's waypoint while the set is active)
        if (n.kind == Node::Set && !condition)
            for (ape::XmbNode m = n.xml.FirstChild(kMarker); m; m = m.NextSibling(kMarker)) {
                const char* name = m.GetString(kEntity);
                if (!name || !*name) continue;
                WaypointEntry w{name, {}, m};
                if (const char* d = m.GetString(kMarkerDef)) w.markerDef = d;
                m.GetVec3(kOffset, w.offset, zero);
                m.GetBool(kHideMarker, &w.hideMarker, false);
                out.push_back(std::move(w));
            }
        for (const auto& c : n.children) walk(*c, condition || isCondition(*c));
    };
    walk(*m_top[size_t(m_current)], false);
    return out;
}

ape::XmbNode Goals::Top(size_t i) const { return i < m_top.size() ? m_top[i]->xml : ape::XmbNode(); }

void Goals::Button(const std::string& name) {
    if (m_current < 0 || m_waiting) return;
    forActive(*m_top[size_t(m_current)], [&](Node& n) {
        if (n.kind == Node::Button && ape::HashName(n.button) == ape::HashName(name)) ++n.count;
    });
}

}  // namespace world
