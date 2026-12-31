// Developers: the route pilot and its input recording. See pilot.h.
#include "pilot.h"

#include <utility>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace cane::sly4 {
namespace {

constexpr struct {
    const char* name;
    uint32_t bit;
} kButtons[] = {
    {"select", ape::Pad_Select}, {"l3", ape::Pad_L3}, {"r3", ape::Pad_R3}, {"start", ape::Pad_Start},
    {"up", ape::Pad_Up}, {"right", ape::Pad_Right}, {"down", ape::Pad_Down}, {"left", ape::Pad_Left},
    {"l2", ape::Pad_L2}, {"r2", ape::Pad_R2}, {"l1", ape::Pad_L1}, {"r1", ape::Pad_R1},
    {"triangle", ape::Pad_Triangle}, {"circle", ape::Pad_Circle}, {"cross", ape::Pad_Cross}, {"square", ape::Pad_Square},
};

uint32_t buttonBit(const std::string& n) {
    for (const auto& b : kButtons)
        if (n == b.name) return b.bit;
    return 0;
}

uint8_t axisByte(float v) { return uint8_t(std::clamp(int(std::lround(128.0f + 127.0f * std::clamp(v, -1.0f, 1.0f))), 0, 255)); }

}  // namespace

Pilot::~Pilot() {
    if (m_out) {
        flush(1 << 30);
        std::fclose(m_out);
    }
}

bool Pilot::Load(const std::string& routePath, const std::string& recordPath, std::function<void(const std::string&)> log) {
    m_log = std::move(log);
    std::ifstream in(routePath);
    if (!in) return false;
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        std::istringstream ss(line);
        Cmd c;
        c.line = n;
        if (!(ss >> c.op)) continue;
        if (c.op == "goal" || c.op == "ifgoal") {
            std::string rest;
            std::getline(ss, rest);
            rest.erase(0, rest.find_first_not_of(' '));
            while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\r')) rest.pop_back();
            c.args.push_back(rest);
        } else {
            for (std::string a; ss >> a;) c.args.push_back(a);
        }
        m_cmds.push_back(std::move(c));
    }
    if (!recordPath.empty()) m_out = std::fopen(recordPath.c_str(), "w");
    for (const char* ch : {"lx", "ly", "rx", "ry"}) m_runs.push_back({ch, 128, 0});
    for (const auto& b : kButtons) m_runs.push_back({b.name, 0, 0});
    m_active = true;
    return true;
}

void Pilot::Step(const PilotState& s, ape::PadState& pad) {
    if (!m_active) return;
    // the commands that complete this frame
    for (int guard = 0; guard < 64 && m_pc < m_cmds.size(); ++guard) {
        const Cmd& c = m_cmds[m_pc];
        auto f = [&](size_t i, float d = 0) { return i < c.args.size() ? std::strtof(c.args[i].c_str(), nullptr) : d; };
        bool done = true;
        if (c.op == "aim") {
            m_aim[0] = f(0), m_aim[1] = f(1), m_aiming = true, m_raw = false;
        } else if (c.op == "reach" || c.op == "reachy") {
            const float d = std::hypot(m_aim[0] - s.pos[0], m_aim[1] - s.pos[2]);
            const bool yOk = c.op == "reach" || std::fabs(s.pos[1] - f(1)) < 1.0f;
            if (m_waitStart < 0) m_waitStart = s.frame;
            done = (d < f(0, 0.5f) && yOk) || s.frame - m_waitStart > 1200;
            if (done && s.frame - m_waitStart > 1200 && m_log)
                m_log("pilot: line " + std::to_string(c.line) + " gave up (" + std::to_string(d) + " m away)");
        } else if (c.op == "reachx" || c.op == "reachz") {
            // (past a line: x or z beyond the value, in the aim's direction)
            const int axis = c.op == "reachx" ? 0 : 2;
            const float aim = m_aim[axis == 0 ? 0 : 1], v = f(0);
            if (m_waitStart < 0) m_waitStart = s.frame;
            done = (aim >= v ? s.pos[axis] >= v : s.pos[axis] <= v) || s.frame - m_waitStart > 1200;
        } else if (c.op == "mag") {
            m_mag = f(0, 1);
        } else if (c.op == "stop") {
            m_aiming = false;
            m_raw = false;
        } else if (c.op == "stick") {
            m_aiming = false;
            m_raw = true;
            m_rawX = f(0), m_rawY = f(1);
        } else if (c.op == "press") {
            m_presses.push_back({buttonBit(c.args.empty() ? "" : c.args[0]), int(f(1, 2))});
        } else if (c.op == "hold") {
            m_held |= buttonBit(c.args.empty() ? "" : c.args[0]);
        } else if (c.op == "release") {
            m_held &= ~buttonBit(c.args.empty() ? "" : c.args[0]);
        } else if (c.op == "look") {
            m_lookX = f(0), m_lookY = f(1);
        } else if (c.op == "wait") {
            if (m_waitStart < 0) m_waitStart = s.frame;
            done = s.frame - m_waitStart >= int(f(0));
        } else if (c.op == "goal") {
            done = !c.args.empty() && s.goal == c.args[0];
        } else if (c.op == "ifgoal") {
            // the segment's goal already over (it can end mid-segment when its fights go faster): its
            // remaining steps would only wait out their give-up times, so go on at the next goal command
            if (!c.args.empty() && s.goal != c.args[0]) {
                size_t next = m_pc + 1;
                while (next < m_cmds.size() && m_cmds[next].op != "goal") ++next;
                if (m_log) m_log("pilot: line " + std::to_string(c.line) + " ifgoal: now " + s.goal + ", skipping to line " +
                                 (next < m_cmds.size() ? std::to_string(m_cmds[next].line) : std::string("end")));
                m_pc = next - 1;
                m_aiming = false, m_raw = false;
            }
        } else if (c.op == "control") {
            done = s.control && !s.messageBox;
        } else if (c.op == "camera-look") {
            done = s.cameraLook;
        } else if (c.op == "msgbox") {
            done = s.messageBox;
        } else if (c.op == "qte") {
            done = s.qte;
        } else if (c.op == "sentry") {
            float u = 0, speed = 0;
            done = c.args.size() >= 3 && s.sentry && s.sentry(c.args[0], &u, &speed) && u >= f(1) && u <= f(2) &&
                   (c.args.size() < 4 || (speed > 0 ? 1 : speed < 0 ? -1 : 0) == int(f(3)));
        } else if (c.op == "ground") {
            done = s.grounded;
        } else if (c.op == "air") {
            done = !s.grounded && !s.climbing;
        } else if (c.op == "climb") {
            done = s.climbing;
        } else if (c.op == "fight") {
            // the nearest guard within R: steer to it, Square when in reach
            if (m_waitStart < 0) {
                m_waitStart = s.frame;
                m_fightGoal = s.goal;
                m_scBest = 1e9f, m_scStuck = 0;
            }
            const bool goalChanged = c.args.size() > 2 && c.args[2] == "goal-change" && s.goal != m_fightGoal;
            const float r = f(0, 10);
            int best = -1;
            float bestD = r;
            for (size_t i = 0; i < s.foes.size(); ++i) {
                const float d = std::hypot(s.foes[i][0] - s.pos[0], s.foes[i][2] - s.pos[2]);
                if (d < bestD && std::fabs(s.foes[i][1] - s.pos[1]) < 3) bestD = d, best = int(i);
            }
            done = best < 0 || goalChanged || s.frame - m_waitStart > int(f(1, 60) * 60);
            m_fighting = !done;
            if (!done) {
                // (the attacks carry the character forward by their clips' motion: strike from ~2.5 m, facing the
                // guard, rather than walking into him)
                // (the jabs can carry the character past the guard, then he strikes facing away: no progress for a
                // second -> steer at the guard for a quarter second, which turns him round, before striking on; out of reach
                // and walking into something (a guard knocked onto a crate) -> jump)
                if (bestD < m_scBest - 0.25f) m_scBest = bestD, m_scStuck = std::min(m_scStuck, 0);
                else if (++m_scStuck > 60) m_scStuck = -15, m_scBest = bestD;
                m_aim[0] = s.foes[size_t(best)][0], m_aim[1] = s.foes[size_t(best)][2], m_raw = false;
                m_aiming = bestD > 2.4f || (m_scStuck < 0 && bestD > 0.8f);
                if (m_scStuck == -15 && bestD > 2.4f) m_presses.push_back({ape::Pad_Cross, 2});
                if (bestD < 2.8f && !(m_scStuck < 0 && m_aiming) && --m_fightCool <= 0)
                    m_presses.push_back({ape::Pad_Square, 2}), m_fightCool = 16;
            } else {
                m_aiming = false;
            }
        } else if (c.op == "fish") {
            if (m_waitStart < 0) m_waitStart = s.frame, m_scSeen = false;
            m_scSeen = m_scSeen || s.fishing;
            done = (m_scSeen && !s.fishing) || s.frame - m_waitStart > 150 * 60;
            m_aiming = false, m_raw = !done, m_rawX = m_rawY = 0;
            if (!done && s.fishing && s.fishHasTarget) {
                // (the stick on the minigame's axes: x along the group's x, up = -z; slower within 1.5 m)
                const float d[3]{s.fishTarget[0] - s.fishMagnet[0], 0, s.fishTarget[2] - s.fishMagnet[2]};
                const float l = std::hypot(d[0], d[2]);
                const float k = l > 1e-3f ? std::min(1.0f, l / 1.5f) / l : 0;
                m_rawX = (d[0] * s.fishAx[0] + d[2] * s.fishAx[2]) * k;
                m_rawY = -(d[0] * s.fishAz[0] + d[2] * s.fishAz[2]) * k;
            }
            if (!done && s.fishCapture && --m_fightCool <= 0) m_presses.push_back({ape::Pad_Cross, 2}), m_fightCool = 10;
        } else if (c.op == "sc") {
            if (m_waitStart < 0) m_waitStart = s.frame, m_scSeen = false, m_scBest = 1e9f, m_scStuck = 0, m_scDodge = 0;
            m_scSeen = m_scSeen || s.mission;
            done = (m_scSeen && !s.mission) || s.frame - m_waitStart > 180 * 60;
            m_aiming = false, m_raw = false, m_lookX = m_lookY = 0;
            if (!done && s.sc) {
                auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[2] * b[2]; };
                if (s.scHasTarget) {
                    // (round the walls: the farthest point of the planned path the ship sees straight)
                    float aim[3]{s.scTarget[0], s.scTarget[1], s.scTarget[2]};
                    if (s.scClear) {
                        const float moved = std::hypot(s.scTarget[0] - m_scPathTo[0], s.scTarget[2] - m_scPathTo[2]);
                        if (moved > 1.0f || s.frame - m_scPlanned > 120) scPlan(s);
                        for (size_t i = 0; i < m_scPath.size() && i < 12; ++i) {
                            const float* q = m_scPath[i].data();
                            const float at[3]{q[0], s.scShip[1], q[2]};
                            if (i > 0 && !s.scClear(s.scShip, at)) break;
                            std::copy(q, q + 3, aim);
                        }
                        // (passed points dropped)
                        while (m_scPath.size() > 1 && std::hypot(m_scPath[0][0] - s.scShip[0], m_scPath[0][2] - s.scShip[2]) < 1.0f)
                            m_scPath.erase(m_scPath.begin());
                    }
                    float d[3]{aim[0] - s.scShip[0], 0, aim[2] - s.scShip[2]};
                    const float l = std::hypot(d[0], d[2]);
                    // (no nearer the goal's place for 2 s: a sidestep for a second, the side alternating, and a new plan)
                    const float left = std::hypot(s.scTarget[0] - s.scShip[0], s.scTarget[2] - s.scShip[2]) + float(m_scPath.size()) * 1.5f;
                    if (left < m_scBest - 0.25f) m_scBest = left, m_scStuck = 0;
                    else if (++m_scStuck > 120) {
                        m_scStuck = 0, m_scBest = left, m_scDodge = (m_scDodge > 0 ? -60 : 60), m_scPlanned = -1000;
                        if (m_log)
                            m_log("pilot: sc stuck at " + std::to_string(s.scShip[0]) + " " + std::to_string(s.scShip[2]) + " -> " +
                                  std::to_string(s.scTarget[0]) + " " + std::to_string(s.scTarget[2]) + ", " +
                                  std::to_string(s.foes.size()) + " foes");
                    }
                    if (l > 0.3f) {
                        d[0] /= l, d[2] /= l;
                        if (m_scDodge != 0) {
                            const float side = m_scDodge > 0 ? 1.0f : -1.0f;
                            const float nx = d[0] * 0.3f - d[2] * side, nz = d[2] * 0.3f + d[0] * side;
                            d[0] = nx, d[2] = nz;
                            m_scDodge += m_scDodge > 0 ? -1 : 1;
                        }
                        // (updateShip: move = right x lx + up x -ly)
                        m_raw = true, m_rawX = dot(d, s.scRight), m_rawY = dot(d, s.scUp);
                    }
                }
                // the nearest enemy within 30 m: fired at (aim = right x rx - forward x ry)
                int best = -1;
                float bestD = 30.0f;
                for (size_t i = 0; i < s.foes.size(); ++i) {
                    const float dd = std::hypot(s.foes[i][0] - s.scShip[0], s.foes[i][2] - s.scShip[2]);
                    if (dd < bestD && std::fabs(s.foes[i][1] - s.scShip[1]) < 6) bestD = dd, best = int(i);
                }
                if (best >= 0 && bestD > 0.1f) {
                    const float e[3]{(s.foes[size_t(best)][0] - s.scShip[0]) / bestD, 0, (s.foes[size_t(best)][2] - s.scShip[2]) / bestD};
                    m_lookX = dot(e, s.scRight), m_lookY = dot(e, s.scUp);
                }
            }
        } else if (c.op == "end") {
            m_aiming = false;
            m_active = false;
            m_pc = m_cmds.size();
            if (m_log) m_log("pilot: end");
            break;
        } else if (m_log) {
            m_log("pilot: line " + std::to_string(c.line) + ": unknown " + c.op);
        }
        if (!done) break;
        m_waitStart = -1;
        if (m_log && c.op != "aim" && c.op != "mag" && c.op != "press")
            m_log("pilot: line " + std::to_string(c.line) + " " + c.op + " done");
        ++m_pc;
    }
    // the left stick towards the aim, relative to the camera (its forward = +y, right = +x)
    ape::PadState out = pad;
    if (m_aiming) {
        const float wx = m_aim[0] - s.pos[0], wz = m_aim[1] - s.pos[2];
        const float l = std::hypot(wx, wz);
        float sx = 0, sy = 0;
        if (l > 0.05f) {
            const float dx = wx / l, dz = wz / l;
            const float cy = std::cos(s.camYaw), sn = std::sin(s.camYaw);
            // (the inverse of the player's dx = -sx cy + sy sn, dz = sx sn + sy cy)
            sx = -dx * cy + dz * sn, sy = dx * sn + dz * cy;
            // (slow down close to the aim: no overshoot)
            const float m = std::min(m_mag, std::max(0.6f, l));
            sx *= m, sy *= m;
        }
        out.lx = axisByte(sx), out.ly = axisByte(-sy);
    } else if (m_raw) {
        out.lx = axisByte(m_rawX), out.ly = axisByte(-m_rawY);
    } else {
        out.lx = 128, out.ly = 128;
    }
    out.rx = axisByte(m_lookX), out.ry = axisByte(-m_lookY);
    uint32_t buttons = m_held;
    for (Press& p : m_presses) buttons |= p.bit, --p.left;
    m_presses.erase(std::remove_if(m_presses.begin(), m_presses.end(), [](const Press& p) { return p.left <= 0; }), m_presses.end());
    // (the replay's pad computes the edges from the held buttons, as here)
    static uint32_t previous = 0;
    out.buttons = pad.buttons | buttons;
    out.pressed = pad.pressed | (buttons & ~previous);
    previous = buttons;
    m_commit = true;
    pad = out;
}

void Pilot::Commit(int frame, const ape::PadState& pad) {
    if (std::exchange(m_commit, false)) record(frame, pad);
}

void Pilot::record(int frame, const ape::PadState& pad) {
    if (!m_out) return;
    const int values[4]{pad.lx, pad.ly, pad.rx, pad.ry};
    for (size_t i = 0; i < m_runs.size(); ++i) {
        Run& r = m_runs[i];
        const int v = i < 4 ? values[i] : ((pad.buttons & kButtons[i - 4].bit) ? 1 : 0);
        if (v == r.value) continue;
        // the run that ends: written (a neutral stick or a released button needs no entry)
        if (i < 4 ? r.value != 128 : r.value != 0) {
            if (i < 4) std::fprintf(m_out, "%s=%d@%d+%d\n", r.name.c_str(), r.value, r.start, frame - r.start);
            else std::fprintf(m_out, "%s@%d+%d\n", r.name.c_str(), r.start, frame - r.start);
        }
        r.value = v, r.start = frame;
    }
}

void Pilot::flush(int frame) {
    for (size_t i = 0; i < m_runs.size(); ++i) {
        Run& r = m_runs[i];
        if (i < 4 ? r.value != 128 : r.value != 0) {
            if (i < 4) std::fprintf(m_out, "%s=%d@%d+%d\n", r.name.c_str(), r.value, r.start, std::min(frame - r.start, 1 << 20));
            else std::fprintf(m_out, "%s@%d+%d\n", r.name.c_str(), r.start, std::min(frame - r.start, 1 << 20));
        }
        r.value = i < 4 ? 128 : 0;
    }
}

// the sc command's path: A* over a 1.5 m grid on the ship's floor between the ship and the goal's place (8
// neighbours; a step is open when the ship's sphere meets no wall along it), at most 20000 expansions
void Pilot::scPlan(const PilotState& s) {
    m_scPlanned = s.frame;
    std::copy(s.scTarget, s.scTarget + 3, m_scPathTo);
    m_scPath.clear();
    const float step = 1.5f, y = s.scShip[1];
    const float x0 = std::min(s.scShip[0], s.scTarget[0]) - 40, z0 = std::min(s.scShip[2], s.scTarget[2]) - 40;
    const int nx = int((std::max(s.scShip[0], s.scTarget[0]) + 40 - x0) / step) + 1;
    const int nz = int((std::max(s.scShip[2], s.scTarget[2]) + 40 - z0) / step) + 1;
    if (nx <= 0 || nz <= 0 || nx * nz > 400000) return;
    auto cell = [&](float x, float z) { return std::clamp(int((z - z0) / step + 0.5f), 0, nz - 1) * nx + std::clamp(int((x - x0) / step + 0.5f), 0, nx - 1); };
    auto at = [&](int c, float out[3]) { out[0] = x0 + float(c % nx) * step, out[1] = y, out[2] = z0 + float(c / nx) * step; };
    const int start = cell(s.scShip[0], s.scShip[2]), goal = cell(s.scTarget[0], s.scTarget[2]);
    std::vector<float> cost(size_t(nx) * size_t(nz), 1e30f);
    std::vector<int> from(cost.size(), -1);
    std::vector<std::pair<float, int>> open{{0.0f, start}};
    cost[size_t(start)] = 0;
    int found = -1, expansions = 0;
    float gpos[3];
    at(goal, gpos);
    while (!open.empty() && expansions++ < 20000) {
        std::pop_heap(open.begin(), open.end(), std::greater<>());
        const int c = open.back().second;
        open.pop_back();
        if (c == goal) {
            found = c;
            break;
        }
        float p[3];
        at(c, p);
        if (c == start) std::copy(s.scShip, s.scShip + 3, p), p[1] = y;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int cx = c % nx + dx, cz = c / nx + dz;
                if (cx < 0 || cz < 0 || cx >= nx || cz >= nz) continue;
                const int n = cz * nx + cx;
                const float w = (dx && dz ? 1.4142f : 1.0f) * step;
                if (cost[size_t(c)] + w >= cost[size_t(n)]) continue;
                float q[3];
                at(n, q);
                if (!s.scClear(p, q)) continue;
                cost[size_t(n)] = cost[size_t(c)] + w;
                from[size_t(n)] = c;
                const float h = std::hypot(q[0] - gpos[0], q[2] - gpos[2]);
                open.push_back({cost[size_t(n)] + h, n});
                std::push_heap(open.begin(), open.end(), std::greater<>());
            }
    }
    if (found < 0) {
        if (m_log) m_log("pilot: sc no path to " + std::to_string(s.scTarget[0]) + " " + std::to_string(s.scTarget[2]));
        return;
    }
    for (int c = found; c >= 0 && c != start; c = from[size_t(c)]) {
        std::array<float, 3> q{};
        at(c, q.data());
        m_scPath.insert(m_scPath.begin(), q);
    }
    m_scPath.push_back({s.scTarget[0], s.scTarget[1], s.scTarget[2]});
}

}  // namespace cane::sly4
