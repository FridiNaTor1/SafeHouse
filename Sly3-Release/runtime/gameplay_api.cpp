#include "gameplay_api.h"
#include "gameplay_test_floor.inl"
#include "command_session.h"
#include "spatial_api.h"
#include "ui_game.h"
#include "../menu.h"
#include "../shop.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace slyforge::commands::gameplayApi {
namespace {
namespace api = sly::gameplay;
namespace ai = sly::ai;
namespace damage = sly::damage;
namespace objective = sly::mission;
namespace geo = spatialApi;
using api::Handle;
using api::Point;

// The game thread arbitrates by distance across sessions. Keep opaque IDs,
// never a pointer into another store. The prior visible prompt owns the edge.
struct Frame {
    uint64_t previous{}, focused{}, objective{};
    float nearest{};
    bool sample{}, available{};
    glm::vec3 player{};
};
thread_local Frame frame;

uint32_t grant(uint32_t op) {
    switch (op) {
    case api::Register: case api::Remove: case api::ReadPrompt: return InteractionWrite;
    case api::Apply: case api::ReadHealth: return GameplayWrite;
    case api::SetGoal: case api::FollowPath: case api::ReadRoute: return AiWrite;
    case api::Start: case api::SetTask: case api::Complete: case api::Abort:
    case api::ReadMission: return MissionWrite;
    default: return 0;
    }
}

template<class T>
bool read(const void* input, size_t n, T& data) {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) <= 1024);
    if (!input || n != sizeof(T)) return false;
    std::memcpy(&data, input, n);
    return true;
}

bool label(const char (&value)[32]) {
    const auto* end = std::find(value, value + sizeof value, '\0');
    return end != value + sizeof value && ui::detail::labelLength(value) &&
           std::any_of(value, end, [](char c) { return c != ' '; });
}

unsigned button(unsigned action) {
    switch (action) {
    case ui::Confirm: return BTN_Cross;
    case ui::Back: return BTN_Circle;
    case ui::Previous: return BTN_L1;
    case ui::Next: return BTN_R1;
    default: return 0;
    }
}

Status segment(glm::vec3 from, glm::vec3 to) {
    if (!g_psw || !g_psw->fNavReady) return Status::NotReady;
    const auto* region = PregionAt(from, false);
    if (!region || !region->pmesh || !region->pmesh->fInWorld || region != PregionAt(to, false))
        return Status::Conflict;
    if (region->avtx.size() > 4096 || region->anode.size() > 16384 || region->apoly.size() > 128)
        return Status::Limit;
    glm::vec3 a, b;
    if (!FNavPoint(region, from, &a) || !FNavPoint(region, to, &b) ||
        !(glm::distance(a, from) <= 1.f && glm::distance(b, to) <= 1.f) ||
        FNavBlocked(region, a, b, 0) || PpolyOnSegment(region, a, b)) return Status::Conflict;
    return Status::Ok;
}
// Avoid querying game UI and player state when no module is using gameplay.
void samplePlayer() {
    frame.sample = false;
    if (!game_ui::available(g_psw) || FTitleShown() || FMenuShown() ||
        FShopShown() || FGadgetMenuShown() || FJobHelpShown() || FDebugMenuOpen()) return;
    auto* player = PloPoCurrent(g_psw);
    if (!player || !player->fInWorld || !FCidDerivedFrom(player->Cid(), S3CID(0x30))) return;
    frame.player = PosAloCenter(static_cast<ALO*>(player));
    frame.available = geo::finite(frame.player);
}
} // namespace

void beginFrame(bool allowInput) {
    const auto last = frame.focused;
    frame = {};
    frame.previous = last;
    frame.sample = allowInput;
}

void Store::clear() {
    for (const auto& p : prompts) {
        if (p.lease == frame.focused) frame.focused = 0;
        if (p.lease == frame.previous) frame.previous = 0;
    }
    if (mission == frame.objective) frame.objective = 0;
    prompts.clear();
    actors.clear();
    state = {};
    definition = {};
    mission = 0;
}

Status Store::prepare(Session& session, uint32_t op, const void* input, uint32_t n,
                      uint32_t outputSize, std::vector<uint8_t>& bytes) {
    if (outputSize != sizeof(Handle)) return Status::Invalid;
    if (auto result = apply(session, op, input, n, 0); result != Status::Ok) return result;
    bytes.assign(static_cast<const uint8_t*>(input), static_cast<const uint8_t*>(input) + n);
    return Status::Ok;
}

Status Store::commit(Session& session, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket) return Status::Invalid;
    return apply(session, op, bytes.data(), bytes.size(), ticket);
}

Status Store::eligible(Session& session, const objective::Task& task) const {
    if (task.objective == objective::Custom) return task.subject ? Status::Invalid : Status::Ok;
    if (!task.subject || task.objective > objective::Arrive) return Status::Invalid;
    if (task.objective == objective::Interact) {
        if (!(session.rights & InteractionWrite)) return Status::Denied;
        for (const auto& p : prompts)
            if (p.lease == task.subject && session.scene.owns(p.spec.entity)) return Status::Ok;
        return Status::Stale;
    }
    if (!(session.rights & (task.objective == objective::Defeat ? GameplayWrite : AiWrite)))
        return Status::Denied;
    return session.scene.owns(task.subject) ? Status::Ok : Status::Stale;
}

void Store::finishTask(bool success) {
    if (state.current >= definition.count) return;
    if (success) state.completed |= 1u << state.current;
    else state.failed |= 1u << state.current;
    state.current = objective::NoTask;
}

void Store::observe(unsigned kind, uint64_t subject) {
    if (!mission || state.outcome != objective::Running || state.current >= definition.count) return;
    const auto& task = definition.tasks[state.current];
    if (task.objective == kind && task.subject == subject) finishTask(true);
}

// A zero ticket is validation only. Heavy navigation work runs once at commit,
// outside the WASM callback. Recheck all grants, leases and transitions then.
Status Store::apply(Session& session, uint32_t op, const void* input, size_t n, uint64_t ticket) {
    if (!grant(op) || op > api::Abort) return Status::Unsupported;
    if (!(session.rights & grant(op))) return Status::Denied;
    auto& scene = session.scene;
    if (op == api::Register) {
        sly::interaction::Prompt p{};
        if (!read(input, n, p) || p.reserved || !p.entity || !button(p.action) ||
            !label(p.anchor.label) || !(p.anchor.radius > 0 && p.anchor.radius <= 600.f) ||
            !(glm::length(geo::vec(p.anchor.local)) <= 500.f)) return Status::Invalid;
        if (!scene.owns(p.entity)) return Status::Stale;
        if (prompts.size() >= 8) return Status::Limit;
        if (ticket) prompts.push_back({ticket, p});
        return Status::Ok;
    }
    if (op == api::Remove) {
        Handle lease{};
        if (!read(input, n, lease) || !lease) return Status::Invalid;
        auto it = std::find_if(prompts.begin(), prompts.end(), [=](const auto& p) { return p.lease == lease; });
        if (it == prompts.end() || !scene.owns(it->spec.entity)) return Status::Stale;
        if (ticket) {
            if (frame.focused == lease) frame.focused = 0;
            prompts.erase(it);
        }
        return Status::Ok;
    }
    if (op == api::Apply || op == api::SetGoal || op == api::FollowPath) {
        damage::Hit hit{};
        ai::Goal goal{};
        ai::Route route{};
        if (op == api::Apply) {
            if (!read(input, n, hit) || !hit.amount || hit.amount > 100 ||
                (hit.category != damage::Impact && hit.category != damage::Hazard)) return Status::Invalid;
            route.actor = hit.target;
        } else if (op == api::SetGoal) {
            if (!read(input, n, goal) || !geo::valid(goal.destination)) return Status::Invalid;
            route.actor = goal.actor;
            route.speed = goal.speed;
        } else {
            if (!read(input, n, route) || route.path.count < 2 || route.path.count > sly::spatial::MaxWaypoints)
                return Status::Invalid;
            for (unsigned i = 0; i < route.path.count; ++i)
                if (!geo::valid(route.path.points[i])) return Status::Invalid;
        }
        if (!route.actor || (op != api::Apply && !(route.speed >= 1.f && route.speed <= 900.f)))
            return Status::Invalid;
        glm::mat4 pose;
        if (!scene.transform(route.actor, pose)) return Status::Stale;
        auto it = std::find_if(actors.begin(), actors.end(), [&](const auto& a) { return a.entity == route.actor; });
        if (it == actors.end() && actors.size() >= sly::scene::MaxPerMod) return Status::Limit;
        if (op == api::Apply) {
            const unsigned hp = it == actors.end() ? 100 : it->hp.remaining;
            if (hit.amount >= hp) {
                // A required target must survive until its objective activates.
                if (mission && state.outcome == objective::Running) {
                    for (unsigned i = 0; i < definition.count; ++i) {
                        const auto& task = definition.tasks[i];
                        if ((state.required & ~state.completed & (1u << i)) && i != state.current &&
                            task.objective == objective::Defeat && task.subject == hit.target)
                            return Status::Conflict;
                    }
                }
                if (!ticket) return Status::Ok;
                if (auto result = scene.despawn(hit.target); result != Status::Ok) return result;
                observe(objective::Defeat, hit.target);
                if (it != actors.end()) actors.erase(it);
                std::erase_if(prompts, [&](const auto& p) { return p.spec.entity == hit.target; });
            } else if (ticket) {
                auto& actor = it == actors.end() ? actors.emplace_back(Actor{hit.target}) : *it;
                actor.hp = {hp - hit.amount, hit.category};
            }
            return Status::Ok;
        }
        if (!ticket) return Status::Ok;
        const bool flat = sly3::FModTestFloor(g_psw);
        if (!flat && (!g_psw || !g_psw->fNavReady)) return Status::NotReady;
        const glm::vec3 from(pose[3]);
        auto& path = route.path;
        if (flat) {
            if (!testFloor::prepare(geo::point(from), path, op == api::SetGoal ? &goal.destination : nullptr))
                return Status::Conflict;
        } else if (op == api::SetGoal) {
            const auto result = geo::path({geo::point(from), goal.destination, 0}, path);
            if (result != Status::Ok) return result;
            if (path.count < 2) return Status::Conflict;
        }
        const auto offset = from - geo::vec(path.points[0]);
        if (!(glm::length(glm::vec2(offset)) <= 1.f && std::abs(offset.z) <= 300.f)) return Status::Conflict;
        if (!flat) {
            // Even guest-authored routes must stay on the native mesh.
            for (unsigned i = 1; i < path.count; ++i) {
                auto result = segment(geo::vec(path.points[i-1]), geo::vec(path.points[i]));
                if (result != Status::Ok) return result;
            }
        }
        if (auto result = scene.setTransform(route.actor, pose); result != Status::Ok) return result;
        auto& actor = it == actors.end() ? actors.emplace_back(Actor{route.actor}) : *it;
        actor.path = path;
        actor.speed = route.speed;
        actor.elevation = offset.z;
        actor.progress = {ai::Moving, 1, path.count, 0};
        return Status::Ok;
    }
    if (op == api::Start) {
        objective::Definition d{};
        if (!read(input, n, d) || !d.id || !label(d.title) || !d.count || d.count > objective::MaxTasks ||
            !d.required || (d.required | d.restored) >= (1u << d.count)) return Status::Invalid;
        if (mission && state.outcome == objective::Running) return Status::Conflict;
        for (unsigned i = 0; i < d.count; ++i) {
            const auto& task = d.tasks[i];
            if (!label(task.label) || task.objective > objective::Arrive || task.after >= (1u << i))
                return Status::Invalid;
            if ((d.restored & (1u << i)) && (d.restored & task.after) != task.after) return Status::Invalid;
            if (task.objective == objective::Defeat && (d.required & (1u << i)) && task.subject) {
                for (unsigned j = 0; j < i; ++j)
                    if ((d.required & (1u << j)) && d.tasks[j].objective == objective::Defeat &&
                        d.tasks[j].subject == task.subject) return Status::Invalid;
            }
        }
        for (unsigned i = 0; i < d.count; ++i) {
            if (d.restored & (1u << i)) continue;
            if (auto result = eligible(session, d.tasks[i]); result != Status::Ok) return result;
        }
        if (ticket) {
            mission = ticket;
            definition = d;
            state = {d.id, objective::NoTask, d.restored, 0, objective::Running, d.required};
        }
        return Status::Ok;
    }
    Handle lease{};
    if (!input || n < sizeof lease) return Status::Invalid;
    std::memcpy(&lease, input, sizeof lease);
    if (!lease || (op == api::Abort ? n != sizeof lease : n != sizeof(objective::Change))) return Status::Invalid;
    if (lease != mission) return Status::Stale;
    if (state.outcome != objective::Running) return Status::Conflict;
    if (op == api::SetTask) {
        objective::Change change{};
        if (!read(input, n, change) || change.task >= definition.count ||
            change.state < objective::Active || change.state > objective::Failed) return Status::Invalid;
        const auto& task = definition.tasks[change.task];
        const unsigned bit = 1u << change.task;
        if (change.state == objective::Active) {
            if (state.current != objective::NoTask || (state.completed & bit) ||
                (task.after & state.completed) != task.after) return Status::Conflict;
            if (auto result = eligible(session, task); result != Status::Ok) return result;
            if (ticket) {
                state.failed &= ~bit;
                state.current = change.task;
            }
        } else {
            if (state.current != change.task ||
                (change.state == objective::Succeeded && task.objective != objective::Custom))
                return Status::Conflict;
            if (ticket) finishTask(change.state == objective::Succeeded);
        }
        return Status::Ok;
    }
    unsigned outcome = objective::Aborted;
    if (op == api::Complete) {
        objective::Result result{};
        if (!read(input, n, result) || result.reserved ||
            (result.outcome != objective::Success && result.outcome != objective::Failure)) return Status::Invalid;
        outcome = result.outcome;
        if (state.current != objective::NoTask || (outcome == objective::Success ?
            (state.completed & state.required) != state.required : !state.failed)) return Status::Conflict;
    }
    if (ticket) {
        state.outcome = outcome;
        state.current = objective::NoTask;
        if (frame.objective == mission) frame.objective = 0;
    }
    return Status::Ok;
}

Status Store::query(Session& session, uint32_t op, const void* input, uint32_t n, void* output, uint32_t m) {
    if (!grant(op) || op < api::ReadPrompt) return Status::Unsupported;
    if (!(session.rights & grant(op))) return Status::Denied;
    Handle lease{};
    if (!read(input, n, lease) || !lease || !output) return Status::Invalid;
    auto reply = [&](const auto& data) {
        if (m != sizeof data) return Status::Invalid;
        std::memcpy(output, &data, sizeof data);
        return Status::Ok;
    };
    if (op == api::ReadMission) return lease == mission ? reply(state) : Status::Stale;
    if (op == api::ReadPrompt) {
        for (const auto& p : prompts)
            if (p.lease == lease && session.scene.owns(p.spec.entity))
                return reply(sly::interaction::State{lease == frame.focused, p.activations});
        return Status::Stale;
    }
    if (!session.scene.owns(lease)) return Status::Stale;
    const auto it = std::find_if(actors.begin(), actors.end(), [=](const auto& a) { return a.entity == lease; });
    if (op == api::ReadHealth) return reply(it == actors.end() ? damage::Health{100, 0} : it->hp);
    return reply(it == actors.end() ? ai::Progress{} : it->progress);
}

void Store::advance(Session& session, Actor& actor, float dt) {
    auto& p = actor.progress;
    auto block = [&](Status error) {
        p.state = ai::Blocked;
        p.status = int(error);
    };
    glm::mat4 pose;
    if (!session.scene.transform(actor.entity, pose)) return block(Status::Stale);
    const auto lift = glm::vec3(0, 0, actor.elevation);
    const auto from = glm::vec3(pose[3]) - lift;
    const auto target = geo::vec(actor.path.points[p.next]);
    const auto delta = target - from;
    const auto distance = glm::length(delta);
    const auto step = std::min(dt, .1f) * actor.speed;
    const bool reached = distance <= step;
    auto next = reached ? target : from + delta * (step / distance);
    glm::vec3 ground;
    if (sly3::FModTestFloor(g_psw)) {
        if (!testFloor::segment(geo::point(from), geo::point(next))) return block(Status::Conflict);
        ground = {next.x, next.y, 0.f};
    } else {
        // Dynamic obstacles may have appeared since commit. Stay on the current
        // surface even across a slope change and leave the last good pose intact.
        if (!g_psw || !g_psw->fNavReady) return block(Status::NotReady);
        const auto* region = PregionAt(from, false);
        if (!region || !FNavPoint(region, next, &ground) || !geo::finite(ground) ||
            !(glm::distance(glm::vec2(next), glm::vec2(ground)) <= 1.f)) return block(Status::Conflict);
        if (auto result = segment(from, ground); result != Status::Ok) return block(result);
    }
    pose[3] = glm::vec4(ground + lift, 1.f);
    if (auto result = session.scene.setTransform(actor.entity, pose); result != Status::Ok) return block(result);
    if (reached && ++p.next == p.count) {
        p.state = ai::Arrived;
        observe(objective::Arrive, actor.entity);
    }
}

void Store::tick(Session& session, float dt) {
    if (prompts.empty() && actors.empty() && (!mission || state.outcome != objective::Running)) return;
    std::erase_if(actors, [&](const auto& a) { return !session.scene.owns(a.entity); });
    std::erase_if(prompts, [&](const auto& p) { return !session.scene.owns(p.spec.entity); });
    if (mission && state.outcome == objective::Running && state.current < definition.count &&
        eligible(session, definition.tasks[state.current]) != Status::Ok) finishTask(false);
    if (frame.sample) samplePlayer();
    if (!frame.available || !(dt > 0) || !std::isfinite(dt)) return;
    if (session.rights & AiWrite) {
        for (auto& actor : actors)
            if (actor.progress.state == ai::Moving) advance(session, actor, dt);
    }
    if (session.rights & InteractionWrite) {
        for (auto& p : prompts) {
            glm::mat4 pose;
            if (!session.scene.transform(p.spec.entity, pose)) continue;
            const auto& anchor = p.spec.anchor;
            const auto world = glm::vec3(pose * glm::vec4(geo::vec(anchor.local), 1.f));
            const float distance = glm::distance(frame.player, world);
            if (!(distance <= anchor.radius)) continue;
            if (!frame.focused || distance < frame.nearest) {
                frame.focused = p.lease;
                frame.nearest = distance;
            }
            if (frame.previous == p.lease && (g_joy.grfbtnPressed & button(p.spec.action))) {
                ++p.activations;
                observe(objective::Interact, p.lease);
            }
        }
    }
    if ((session.rights & MissionWrite) && !frame.objective && mission && state.outcome == objective::Running)
        frame.objective = mission;
}

void Store::draw(void (*drawCanvas)(const ui::Canvas&)) const {
    if (!drawCanvas || !frame.available || (!frame.focused && !frame.objective)) return;
    ui::Canvas hud{};
    constexpr unsigned ink = 0x14182bec, accent = 0x65e3ceff;
    if (mission && frame.objective == mission) {
        const auto count = [](unsigned mask) {
            unsigned total = 0;
            while (mask) { total += mask & 1u; mask >>= 1; }
            return total;
        };
        const auto percent = 100 * count(state.completed & state.required) / count(state.required);
        hud.rect(166, 28, 308, 49, ink);
        hud.label(178, 33, 284, 15, definition.title, accent);
        if (state.current < definition.count)
            hud.label(178, 51, 284, 15, definition.tasks[state.current].label);
        hud.bar(166, 74, 308, 3, int(percent), accent);
    }
    for (const auto& p : prompts) if (p.lease == frame.focused) {
        hud.rect(170, 353, 300, 32, ink);
        hud.button(176, 359, p.spec.action);
        hud.label(217, 361, 243, 16, p.spec.anchor.label);
        for (const auto& a : actors) if (a.entity == p.spec.entity && a.hp.remaining < 100)
            hud.bar(170, 382, 300, 3, int(a.hp.remaining), accent);
        break;
    }
    if (hud.count && ui::valid(hud)) drawCanvas(hud);
}
} // namespace slyforge::commands::gameplayApi
