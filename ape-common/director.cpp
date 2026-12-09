#include "director.h"

#include <cctype>
#include <cmath>

#include "diagnostics.h"
#include "rng.h"

namespace ape {
namespace {

std::string attr(const XmbNode& node, const char* name) {
    const char* value = node.GetString(name);
    return value ? value : "";
}

} // namespace

// the def's declared variables (<int val Name>, <Hash val Name>, <Uint Name>) and objects (<object Name>)
std::unique_ptr<Director> DirectorRuntime::makeInstance(const std::string& name, const XmbNode& def) {
    auto instance = std::unique_ptr<Director>(new Director(*this));
    Director& d = *instance;
    d.name = name;
    d.def = def;
    static const uint32_t kFloatVar = HashName("FLOAT");
    static const uint32_t kInt = HashName("int"), kHash = HashName("Hash"), kUint = HashName("Uint"),
                          kObject = HashName("object");
    for (XmbNode c = d.def.FirstChild(); c; c = c.NextSibling()) {
        const uint32_t k = c.NameHash();
        const char* n = c.GetString("Name");
        if (!n) continue;
        if (k == kInt || k == kUint) {
            int32_t v = 0;
            c.GetInt(HashName("val"), &v, 0);
            d.vars.ints[HashName(n)] = v;
        } else if (k == kHash) {
            uint32_t v = 0;
            c.GetU32(HashName("val"), &v, 0);
            d.vars.ints[HashName(n)] = int32_t(v);
        } else if (k == kFloatVar) {
            float v = 0;
            c.GetFloat(HashName("val"), &v, 0);
            d.vars.floats[HashName(n)] = v;
        } else if (k == kObject) {
            d.objects.emplace(HashName(n), -1);
        }
    }
    return instance;
}

void Director::ChangeState(const std::string& s) {
    TraceCall("Director_ChangeState", "%s %s", name.c_str(), s.c_str());
    state = s;
    time = 0;
    endTime = 0;
    m_timeEvents.clear();
    m_nextTimeEvent = 0;
    m_loop = false;
    m_hold = false;
    if (!m_runtime.m_hooks.sequencesOutliveStates) dropSequences();
    static const uint32_t kState = HashName("state"), kTime = HashName("TimeEvent"),
                          kRelativeTime = 0x1b44af35u, kAlways = 0x0cee65cbu;
    const uint32_t stateHash = HashName(s);
    m_always.clear();
    float previousTime = 0;
    for (XmbNode st = def.FirstChild(kState); st; st = st.NextSibling(kState)) {
        if (HashName(attr(st, "Name")) != stateHash) continue;
        st.GetBool(HashName("Loop"), &m_loop, false);
        st.GetBool(HashName("hold"), &m_hold, false);
        for (XmbNode event = st.FirstChild(); event; event = event.NextSibling()) {
            const uint32_t kind = event.NameHash();
            if (kind == kAlways) {
                m_always.push_back(event);
            } else if (kind == kTime || kind == kRelativeTime) {
                float at = 0;
                event.GetFloat(HashName("time"), &at, 0);
                if (kind == kTime) {
                    const auto drawn = m_runtime.m_randomTimes.find({HashName(name), event.Offset()});
                    if (drawn != m_runtime.m_randomTimes.end()) at = drawn->second;
                }
                // Relative times are measured from the preceding authored timed block.
                if (kind == kRelativeTime) at += previousTime;
                m_timeEvents.emplace_back(at, event);
                previousTime = at;
            }
        }
    }
    std::stable_sort(m_timeEvents.begin(), m_timeEvents.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    if (!m_timeEvents.empty()) endTime = m_timeEvents.back().first;
    if (!m_deferStateUpdate) Update(0);
    // Notify the action block that entered this state even if a time-zero update reset the flag.
    m_changed = true;
}

void Director::Update(float dt) {
    if (state.empty() || ended) return;
    // (FUN_004bc848: a held state's clock stops once it has passed the state's length)
    if (!m_hold || time <= endTime) time += dt;
    m_changed = false;
    runSequences(dt);
    if (m_changed || ended) return;
    for (;;) {
        while (m_nextTimeEvent < m_timeEvents.size() && m_timeEvents[m_nextTimeEvent].first <= time) {
            const XmbNode event = m_timeEvents[m_nextTimeEvent++].second;
            RunActions(event);
            if (m_changed || ended) return;   // a ChangeState ran its own time-0 events
        }
        if (!m_loop || endTime <= 0 || time < endTime) break;
        // FUN_003887b0 wraps the state clock and runs the events in the remaining interval.
        time = std::fmod(time, endTime);
        m_nextTimeEvent = 0;
    }
    for (size_t i = 0; i < m_always.size(); ++i) {
        RunActions(m_always[i]);
        if (m_changed || ended) return;
    }
}

bool Director::Finished() const {
    return !m_loop && !m_hold && !state.empty() && m_nextTimeEvent >= m_timeEvents.size() && time >= endTime && m_sequences.empty();
}

bool Director::sequenceRunning(const std::string& n) const {
    for (const Sequence& q : m_sequences)
        if (q.name == n) return true;
    return false;
}

void Director::runSequences(float dt) {
    // (a state change inside a sequence's action, the sequences kept: its time-0 update does not run them again)
    if (m_inSequences) return;
    m_inSequences = true;
    struct Guard {
        bool& f;
        ~Guard() { f = false; }
    } guard{m_inSequences};
    static const uint32_t kWait = HashName("Wait"), kPause = HashName("pause"), kSeqSound = HashName("SeqPlaySound"),
                          kStartSeq = HashName("StartSequence"), kEndSeq = HashName("EndSequence"),
                          kSyncSeq = HashName("SyncSequence"), kSeqName = HashName("Seq");
    for (size_t i = 0; i < m_sequences.size();) {
        if (m_sequences[i].paused) {
            ++i;
            continue;
        }
        bool blocked = false;
        {
            Sequence& q = m_sequences[i];
            for (const std::string& w : q.waitFor)
                if (sequenceRunning(w)) blocked = true;
            if (!blocked) q.waitFor.clear();
        }
        if (!blocked && m_sequences[i].next >= m_sequences[i].actions.size() && m_sequences[i].wait > 0) {
            // a wait that is the sequence's last action (Sly 4's IGC shots end with the camera clip's length)
            m_sequences[i].wait -= dt;
            if (m_sequences[i].wait > 0) blocked = true;
        }
        if (!blocked && m_sequences[i].until) {
            if (m_sequences[i].until()) m_sequences[i].until = nullptr;
            else blocked = true;
        }
        while (!blocked && m_sequences[i].next < m_sequences[i].actions.size()) {
            Sequence& q = m_sequences[i];
            if (q.wait > 0) {
                q.wait -= dt;
                if (q.wait > 0) {
                    blocked = true;
                    break;
                }
            }
            // (a sound waits until it ends; at most 12 s of game time: an unpaced run's audio lags the game clock)
            if (q.sound && m_runtime.m_hooks.soundPlaying && m_runtime.m_hooks.soundPlaying(q.sound) && (q.soundTime += dt) < 12.0f) {
                blocked = true;
                break;
            }
            q.soundTime = 0;
            q.sound = 0;
            const XmbNode a = q.actions[q.next++];
            const uint32_t k = a.NameHash();
            if (k == kWait || k == kPause) {   // (<pause time>: the IGCs' sequences, SparkRunnerBegin's fxseq)
                a.GetFloat(HashName("time"), &q.wait, 0);
                continue;
            }
            if (k == kStartSeq) {
                // a sequence inside this one: its actions to its EndSequence run in parallel from now
                Sequence inner;
                inner.name = attr(a, "Name");
                inner.scope = m_runtime.m_nextScope++;
                int depth = 0;
                while (q.next < q.actions.size()) {
                    const XmbNode n = q.actions[q.next++];
                    if (n.NameHash() == kEndSeq && depth == 0) {
                        n.GetBool(HashName("AutoDelete"), &inner.autoDelete, true);
                        break;
                    }
                    if (n.NameHash() == kStartSeq) ++depth;
                    if (n.NameHash() == kEndSeq) --depth;
                    inner.actions.push_back(n);
                }
                TraceCall("Director_Sequence", "%s %s %zu", name.c_str(), inner.name.c_str(), inner.actions.size());
                m_sequences.push_back(std::move(inner));   // (q is not used after this: the loop takes it again)
                continue;
            }
            if (k == kSyncSeq) {
                // (Sly 4's IGCs: a SyncSequence inside the cutscene's own sequence) the rest of this sequence waits
                // for the named ones
                for (XmbNode s = a.FirstChild(kSeqName); s; s = s.NextSibling(kSeqName))
                    if (sequenceRunning(attr(s, "Name"))) q.waitFor.push_back(attr(s, "Name"));
                if (!q.waitFor.empty()) {
                    blocked = true;
                    break;
                }
                continue;
            }
            m_runningSeq = int(i);
            const bool go = runAction(a);
            m_runningSeq = -1;
            if (m_changed || ended) return;   // (a state change cleared the sequences)
            if (k == kSeqSound && m_runtime.m_hooks.sequenceSound)
                m_sequences[i].sound = m_runtime.m_hooks.sequenceSound(*this, a);
            if (!go) break;
            if (m_sequences[i].until) {
                blocked = true;
                break;
            }
        }
        if (!blocked && m_sequences[i].next >= m_sequences[i].actions.size() && m_sequences[i].wait <= 0) {
            TraceCall("Director_SequenceEnd", "%s %s", name.c_str(), m_sequences[i].name.c_str());
            endSequence(m_sequences[i]);
            m_sequences.erase(m_sequences.begin() + long(i));
            continue;
        }
        ++i;
    }
}

void Director::ScopeAdd(int entity, bool kill, bool takeOver, bool hold) {
    if (entity < 0 || m_runningSeq < 0 || size_t(m_runningSeq) >= m_sequences.size()) return;
    const uint64_t scope = m_sequences[size_t(m_runningSeq)].scope;
    if (!scope) return;
    auto& list = m_runtime.m_scoped;
    // FUN_0042c328: an entity a scope already holds moves to this one with h_5d4879b3 (its entries keep their flags);
    // without it the entity gets a second entry
    bool held = false;
    for (auto& e : list)
        if (e.entity == entity) {
            held = true;
            if (takeOver) e.scope = scope;
        }
    // (the takeOver move skips the hold: FUN_0042c328 jumps past vf 0xb0 to LAB_0042c610)
    if (held && takeOver) return;
    list.push_back({scope, entity, kill, hold});
    TraceCall("Director_ScopeAdd", "%s %d %d", name.c_str(), entity, kill ? 1 : 0);
}

bool Director::PauseSequence(const std::string& sequence, bool paused) {
    bool found = false;
    for (Sequence& q : m_sequences)
        if (HashName(q.name) == HashName(sequence)) q.paused = paused, found = true;
    return found;
}

bool Director::EndSequence(const std::string& sequence) {
    bool found = false;
    for (size_t i = 0; i < m_sequences.size();) {
        if (HashName(m_sequences[i].name) != HashName(sequence)) {
            ++i;
            continue;
        }
        endSequence(m_sequences[i]);
        m_sequences.erase(m_sequences.begin() + long(i));
        found = true;
    }
    return found;
}

void Director::endSequence(Sequence& q) {
    if (q.scope && q.autoDelete) m_runtime.releaseScope(q.scope);
    q.scope = 0;
}

void Director::dropSequences() {
    for (Sequence& q : m_sequences) endSequence(q);
    m_sequences.clear();
}

bool DirectorRuntime::Held(int entity) const {
    for (const ScopeEntry& e : m_scoped)
        if (e.entity == entity && e.hold) return true;
    return false;
}

void DirectorRuntime::releaseScope(uint64_t scope) {
    // FUN_0042b720 -> FUN_0042aee8 for each entry the scope owns: vf28(0) drops its hold, and an entry with bit 31
    // (h_639a3fe5) also gets vf28(1): the entity leaves the level
    std::vector<int> kill;
    for (size_t i = 0; i < m_scoped.size();) {
        if (m_scoped[i].scope != scope) {
            ++i;
            continue;
        }
        if (m_scoped[i].kill) kill.push_back(m_scoped[i].entity);
        m_scoped.erase(m_scoped.begin() + long(i));
    }
    for (int id : kill) {
        TraceCall("Director_ScopeKill", "%d", id);
        // (any other scope's entries for it go too: the entity is gone)
        m_scoped.erase(std::remove_if(m_scoped.begin(), m_scoped.end(), [id](const ScopeEntry& e) { return e.entity == id; }),
                       m_scoped.end());
        if (m_hooks.scopeKill) m_hooks.scopeKill(id);
        else if (m_hooks.release) m_hooks.release(id);
    }
}

int Director::Object(const std::string& objectName) const {
    const auto it = objects.find(HashName(objectName));
    return it == objects.end() ? -1 : it->second;
}

bool Director::Event(const std::string& eventName) {
    static const uint32_t kState = HashName("state"), kEvent = HashName("Event");
    if (ended) return false;
    for (XmbNode st = def.FirstChild(kState); st; st = st.NextSibling(kState)) {
        if (HashName(attr(st, "Name")) != HashName(state)) continue;
        for (XmbNode ev = st.FirstChild(kEvent); ev; ev = ev.NextSibling(kEvent))
            if (HashName(attr(ev, "Name")) == HashName(eventName)) {
                TraceCall("Director_Event", "%s %s", name.c_str(), eventName.c_str());
                m_changed = false;
                RunActions(ev);
                return true;
            }
    }
    return false;
}

bool Director::runAction(const XmbNode& a) {
    static const uint32_t kChange = HashName("ChangeState"), kCall = HashName("Call"), kCallRandom = HashName("CallRandom"),
                          kSetInt = HashName("SetInt"), kIfEquals = HashName("IfEquals"), kIfRange = HashName("IfRange"),
                          kBroadcast = HashName("BroadcastEvent"), kMsgBox = 0x4151629eu, kFlagIf = 0xbfb3bf12u,
                          kFlagSet = 0x19ea0bf7u, kParam = HashName("PARAM"), kScript = HashName("script"),
                          kStopChild = HashName("StopChildScript");
    const uint32_t k = a.NameHash();
    const DirectorHooks& hooks = m_runtime.m_hooks;
    if (k == kChange) {
        ChangeState(attr(a, "state"));
        return false;
    } else if (k == kCall || k == kCallRandom) {
        // a script started as this one's child (its own timers; OnCallScriptEnd when it ends); CallRandom picks
        // one of its <script script weight> by weight. <PARAM Name Value>: the callee's object Name = our Value.
        std::string script = attr(a, "script");
        if (k == kCallRandom) {
            // Pick the first script whose cumulative weight reaches the sample.
            float total = 0;
            for (XmbNode c = a.FirstChild(kScript); c; c = c.NextSibling(kScript)) {
                float w = 1;
                c.GetFloat(HashName("weight"), &w, 1);
                total += w;
            }
            const float at = total * m_runtime.m_rng.Unit();
            float sum = 0;
            for (XmbNode c = a.FirstChild(kScript); c; c = c.NextSibling(kScript)) {
                float w = 1;
                c.GetFloat(HashName("weight"), &w, 1);
                sum += w;
                if (at <= sum) {
                    script = attr(c, "script");
                    break;
                }
            }
        }
        std::map<uint32_t, int> params;
        for (XmbNode p = a.FirstChild(kParam); p; p = p.NextSibling(kParam))
            params[HashName(attr(p, "Name"))] = Object(attr(p, "Value"));
        // (a one-shot's / a lifetime's callee is one too: its spawns go with it)
        m_runtime.Start(script, std::string(), this, &params, this,
                       oneShot ? Director_OneShotFlag : ownSpawns >= 1 ? Director_OwnEffectsFlag : 0u);
    } else if (k == kStopChild) {
        // StopChildScript child [StopAllChildren] (FUN_004c8e34 reads them; FUN_004c9548 runs it)
        bool all = false;
        a.GetBool(HashName("StopAllChildren"), &all, false);
        m_runtime.stopChildren(*this, HashName(attr(a, "child")), all);
    } else if (k == kSetInt) {
        int32_t v = 0;
        a.GetInt(HashName("Value"), &v, 0);
        uint32_t var = 0;
        a.GetU32(HashName("variable"), &var, 0);
        if (const char* str = a.GetString("str")) v = int32_t(HashName(str));   // a Hash variable
        vars.ints[var] = v;
        if (auto f = vars.floats.find(var); f != vars.floats.end()) f->second = float(v);   // (a <FLOAT> one)
    } else if (k == kIfEquals) {
        // (Value: an int, or a name compared as its hash with a <Hash> variable: SystemCracker_Projectile_Lifetime's
        // IfEquals Value="TankBarrier" variable="entityType"; as GetU32 reads a string, 0x3c4318. GetInt read
        // a name as 0, so every such branch ran against an unset variable)
        int32_t v = 0;
        if (const char* name = a.GetString(HashName("Value")); name && *name && !(std::isdigit(uint8_t(*name)) || *name == '-'))
            v = int32_t(HashName(name));
        else
            a.GetInt(HashName("Value"), &v, 0);
        uint32_t var = 0;
        bool reverse = false;
        a.GetU32(HashName("variable"), &var, 0);
        a.GetBool(HashName("Reverse"), &reverse, false);
        // (a <FLOAT> variable compares as a float: AtomB_Lifetime's IfEquals Value="-1" variable="groupTimer")
        const auto fv = vars.floats.find(var);
        const bool eq = fv != vars.floats.end() ? fv->second == float(v) : vars.ints[var] == v;
        if (eq != reverse) RunActions(a);
        if (m_changed) return false;
    } else if (k == kIfRange) {
        // IfRange MIN Max variable: MIN <= the variable <= Max (AtomB_Lifetime: the group's atoms 1..4 -> .AtomA)
        float lo = 0, hi = 0;
        a.GetFloat(HashName("MIN"), &lo, 0);
        a.GetFloat(HashName("Max"), &hi, 0);
        uint32_t var = 0;
        a.GetU32(HashName("variable"), &var, 0);
        const auto fv = vars.floats.find(var);
        const float x = fv != vars.floats.end() ? fv->second : float(vars.ints[var]);
        if (x >= lo && x <= hi) RunActions(a);
        if (m_changed) return false;
    } else if (k == kBroadcast) {
        if (hooks.broadcastAction) hooks.broadcastAction(*this, a);
        else if (hooks.broadcast) hooks.broadcast(attr(a, "group"), attr(a, "Event"), a, Object(attr(a, "Sender")));
    } else if (k == kMsgBox) {
        if (hooks.messageBox) hooks.messageBox(attr(a, "msg"), attr(a, "ContinueMsg"));
    } else if (k == kFlagIf) {
        int32_t want = 0;
        a.GetInt(HashName("IsSet"), &want, 0);
        const bool set = hooks.notify ? hooks.notify(attr(a, "NotifyFlag"), -1) : false;
        if (set == (want != 0)) RunActions(a);
        if (m_changed) return false;
    } else if (k == kFlagSet) {
        int32_t v = 1;
        a.GetInt(HashName("SET"), &v, 1);
        if (hooks.notify) hooks.notify(attr(a, "NotifyFlag"), v ? 1 : 0);
    } else if (!hooks.action || !hooks.action(*this, a)) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "h_%08x", k);
        ++m_runtime.m_unhandled[buf];
    }
    return !(m_changed || ended);
}

void Director::WaitFor(float t) {
    if (m_runningSeq >= 0 && size_t(m_runningSeq) < m_sequences.size()) {
        Sequence& sequence = m_sequences[size_t(m_runningSeq)];
        sequence.wait = std::max(sequence.wait, t);
    } else {
        ExtendTo(time + t);
    }
}

void Director::WaitUntil(std::function<bool()> done) {
    if (m_runningSeq >= 0 && size_t(m_runningSeq) < m_sequences.size() && done && !done())
        m_sequences[size_t(m_runningSeq)].until = std::move(done);
}

void Director::RunActions(const XmbNode& block) {
    static const uint32_t kStart = HashName("StartSequence"), kEnd = HashName("EndSequence"), kSync = HashName("SyncSequence"),
                          kSeq = HashName("Seq");
    for (XmbNode a = block.FirstChild(); a; a = a.NextSibling()) {
        const uint32_t k = a.NameHash();
        if (k == kStart) {
            Sequence q;
            q.name = attr(a, "Name");
            q.scope = m_runtime.m_nextScope++;
            // (to its own EndSequence: a sequence started inside it (SparkRunnerBegin's fxseq) is one of its actions,
            // started in parallel when the outer one reaches it)
            int depth = 0;
            for (a = a.NextSibling(); a && (a.NameHash() != kEnd || depth > 0); a = a.NextSibling()) {
                if (a.NameHash() == kStart) ++depth;
                if (a.NameHash() == kEnd) --depth;
                q.actions.push_back(a);
            }
            if (a) a.GetBool(HashName("AutoDelete"), &q.autoDelete, true);
            TraceCall("Director_Sequence", "%s %s %zu", name.c_str(), q.name.c_str(), q.actions.size());
            m_sequences.push_back(std::move(q));
            runSequences(0);   // (its first actions now)
            if (m_changed || ended) return;
            if (!a) return;
            continue;
        }
        if (k == kSync) {
            Sequence rest;
            for (XmbNode s = a.FirstChild(kSeq); s; s = s.NextSibling(kSeq))
                if (sequenceRunning(attr(s, "Name"))) rest.waitFor.push_back(attr(s, "Name"));
            if (rest.waitFor.empty()) continue;
            for (XmbNode n = a.NextSibling(); n; n = n.NextSibling()) rest.actions.push_back(n);
            rest.name = "__sync";
            m_sequences.push_back(std::move(rest));
            return;
        }
        if (k == kEnd) continue;
        if (!runAction(a)) return;
    }
}

void DirectorRuntime::Load(const XmbNode& scripts) {
    static const uint32_t kDirector = HashName("Director");
    for (XmbNode d = scripts.FirstChild(kDirector); d; d = d.NextSibling(kDirector)) {
        const std::string name = attr(d, "Name");
        if (name.empty() || m_directors.count(name)) continue;
        // FUN_004c0e80 builds a TimeEvent when the script is built: with no "time" but both TimeMin and TimeMax it
        // draws its time once, TimeMin + (TimeMax - TimeMin) * the RNG's unit value (LavaBubble_Lifetime's repeat at
        // 2-3 s; read as 0 it re-entered "spawn" at time 0 forever: the Free Rioichi! crash).
        static const uint32_t kState = HashName("state"), kTime = HashName("TimeEvent"), kAt = HashName("time"),
                              kMin = HashName("TimeMin"), kMax = HashName("TimeMax");
        for (XmbNode st = d.FirstChild(kState); st; st = st.NextSibling(kState))
            for (XmbNode event = st.FirstChild(kTime); event; event = event.NextSibling(kTime)) {
                float at, lo, hi;
                if (event.GetFloat(kAt, &at, 0) != 0 && event.GetFloat(kMin, &lo, 0) == 0 &&
                    event.GetFloat(kMax, &hi, 0) == 0)
                    m_randomTimes[{HashName(name), event.Offset()}] = (hi - lo) * m_rng.Unit() + lo;
            }
        auto instance = makeInstance(name, d);
        m_directorsByHash.try_emplace(HashName(name), instance.get());
        m_directors.emplace(name, std::move(instance));
    }
}

void DirectorRuntime::Clear() {
    m_directorsByHash.clear();
    m_directors.clear();
    m_started.clear();
    m_releasing.clear();
    m_unhandled.clear();
    m_randomTimes.clear();
    m_scoped.clear();
}

Director* DirectorRuntime::Find(const std::string& name) const {
    const auto it = m_directors.find(name);
    if (it != m_directors.end()) return it->second.get();
    const auto hashed = m_directorsByHash.find(HashName(name));
    return hashed == m_directorsByHash.end() ? nullptr : hashed->second;
}

XmbNode DirectorRuntime::Def(const std::string& name) const {
    const Director* director = Find(name);
    return director ? director->def : XmbNode();
}

Director* DirectorRuntime::Start(const std::string& name, const std::string& state, const Director* bind,
                                 const std::map<uint32_t, int>* params, Director* caller, unsigned flags,
                                 const std::map<uint32_t, int>* ints, const std::map<uint32_t, std::string>* strings) {
    const XmbNode def = Def(name);
    if (!def) {
        Log("director: no script %s", name.c_str());
        return nullptr;
    }
    TraceCall("Director_Start", "%s", name.c_str());
    auto d = makeInstance(name, def);
    if (bind)
        for (auto& [h, id] : d->objects)
            if (const auto it = bind->objects.find(h); it != bind->objects.end()) id = it->second;
    if (params)
        for (const auto& [h, id] : *params) d->objects[h] = id;
    if (ints)
        for (const auto& [h, v] : *ints) d->vars.ints[h] = v;
    if (strings)
        for (const auto& [h, v] : *strings) d->vars.strings[h] = v;
    d->caller = caller;
    d->oneShot = (flags & Director_OneShotFlag) != 0;
    d->ownSpawns = d->oneShot ? 2 : (flags & Director_OwnEffectsFlag) ? 1 : 0;
    d->m_releaseEffectsOnEnd = (flags & Director_ReleaseEffectsOnEndFlag) != 0;
    d->m_deferStateUpdate = (flags & Director_DeferStateUpdateFlag) != 0;
    std::string s = state;
    if (s.empty())
        if (const XmbNode st = def.FirstChild(HashName("state"))) s = attr(st, "Name");
    Director* out = d.get();
    m_started.push_back(std::move(d));
    if (!s.empty()) out->ChangeState(s);
    return out;
}

void DirectorRuntime::SetReleaseDelay(float seconds) { m_releaseDelay = std::max(0.0f, seconds); }
void DirectorRuntime::ReleaseLater(int entity, float delay) {
    if (entity >= 0) m_releasing.emplace_back(entity, delay < 0.0f ? m_releaseDelay : delay);
}
void DirectorRuntime::Counts(size_t* main, size_t* started, size_t* releasing) const {
    *main = m_directors.size();
    *started = 0;
    for (const auto& d : m_started) *started += d->ended ? 0 : 1;
    if (releasing) *releasing = m_releasing.size();
}

void DirectorRuntime::Update(float dt) {
    for (auto& [n, d] : m_directors)
        if (!d->state.empty()) d->Update(dt);
    // started instances (may start more while they run: by index); a Call ends when its time is over
    for (size_t i = 0; i < m_started.size(); ++i) {
        Director* d = m_started[i].get();
        if (d->ended) continue;
        d->Update(dt);
        if (d->oneShot && !d->ended && !d->caller && d->Finished()) d->ended = true;
        if (d->caller && !d->ended && d->Finished()) {
            d->ended = true;
            Director* c = d->caller;
            for (auto& [n, m] : m_directors)
                if (m.get() == c) c->Event("OnCallScriptEnd"), c = nullptr;
            if (c)
                for (size_t j = 0; j < m_started.size(); ++j)
                    if (m_started[j].get() == c && !c->ended) c->Event("OnCallScriptEnd");
        }
    }
    // Release queued entities before retiring their lifetimes and scheduling their effects for cleanup.
    for (size_t i = 0; i < m_releasing.size();) {
        if ((m_releasing[i].second -= dt) > 0) {
            ++i;
            continue;
        }
        const int id = m_releasing[i].first;
        m_releasing.erase(m_releasing.begin() + long(i));
        if (m_hooks.release) m_hooks.release(id);
    }
    // A callee whose caller ended still ends when its time is over; one in a held state never would: it goes with its
    // caller (FUN_004c8f00 destroys a script's children with it)
    for (size_t i = 0; i < m_started.size(); ++i)
        for (size_t j = 0; j < m_started.size(); ++j) {
            Director* d = m_started[i].get();
            Director* o = m_started[j].get();
            if (o->caller != d || !d->ended || o->ended) continue;
            if (o->m_hold) destroy(*o);
            else o->caller = nullptr, o->oneShot = true;
        }
    // (an ended script's sequences go with it: their scopes let their entities go)
    for (auto& d : m_started)
        if (d->ended && !d->m_sequences.empty()) d->dropSequences();
    for (auto& d : m_started)
        if (d->ended && !d->spawned.empty()) {
            const float delay = d->m_releaseEffectsOnEnd ? 0.0f : m_releaseDelay;
            for (int id : d->spawned) {
                m_releasing.emplace_back(id, delay);
                if (delay > 0 && m_hooks.releasing) m_hooks.releasing(id);
            }
            d->spawned.clear();
        }
    m_started.erase(std::remove_if(m_started.begin(), m_started.end(), [](const std::unique_ptr<Director>& d) { return d->ended; }),
                    m_started.end());
}

void DirectorRuntime::destroy(Director& d) {
    TraceCall("Director_Destroy", "%s", d.name.c_str());
    for (size_t i = 0; i < m_started.size(); ++i) {
        Director* o = m_started[i].get();
        if (o->caller == &d && !o->ended) destroy(*o);
    }
    d.ended = true;
    d.caller = nullptr;   // (no OnCallScriptEnd)
    d.dropSequences();
    for (int id : d.spawned) m_releasing.emplace_back(id, 0.0f);
    d.spawned.clear();
}

void DirectorRuntime::stopChildren(const Director& caller, uint32_t childHash, bool all) {
    for (size_t i = 0; i < m_started.size(); ++i) {
        Director* o = m_started[i].get();
        if (o->caller == &caller && !o->ended && (all || HashName(o->name) == childHash)) destroy(*o);
    }
}

std::vector<Director*> DirectorRuntime::All() const {
    std::vector<Director*> out;
    for (auto& [n, d] : m_directors) out.push_back(d.get());
    for (auto& d : m_started)
        if (!d->ended) out.push_back(d.get());
    return out;
}

} // namespace ape
