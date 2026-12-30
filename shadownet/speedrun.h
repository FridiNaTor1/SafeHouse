#pragma once
// Speedrunner mode (every game): the launcher starts a game with SAFEHOUSE_SPEEDRUN=<board id> (e.g. "sly2.any") and a
// temporary user folder for this session only (its settings copied, no saves: a fresh game; starting speedrunner mode
// again starts from scratch). The game shows an on-screen timer from the new game's start to the category's end and
// then offers the submission to ShadowNet's board with the SafeHouse version and platform.
//
// Timing: real time (RTA) from the moment the new game starts (the player's first input on it) to the end trigger the
// game defines per category, in milliseconds, with the game's pauses included (as RTA boards do). A run with Debug
// mode on or any mod loaded is timed but never submitted (the reason is shown); glitches are fine.
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "shadownet/shadownet.h"
#include "shadownet/tasks.h"

namespace shadownet::speedrun {

inline constexpr const char* kBoardEnv = "SAFEHOUSE_SPEEDRUN";
inline constexpr const char* kOfferEnv = "SAFEHOUSE_SPEEDRUNS";

// Speedrunner mode is not offered for now (a later version's feature): without SAFEHOUSE_SPEEDRUNS=1 the launcher shows
// no way into it, no speedrun board, and a game ignores a run it is started with. A player's Speedrun folder stays.
inline bool offered() {
    const char* v = std::getenv(kOfferEnv);
    return v && std::string(v) == "1";
}

// The board of this session ("" : not a speedrun): SAFEHOUSE_SPEEDRUN, else <user-dir>/speedrun.txt (the launcher
// writes both; Android starts the games without its environment). Read once.
inline std::string& boardSetting() {
    static std::string b;
    return b;
}
inline void init(const std::filesystem::path& userDir) {
    if (!offered()) {
        boardSetting().clear();
        return;
    }
    const char* v = std::getenv(kBoardEnv);
    std::string b = v ? v : "";
    if (b.empty() && !userDir.empty()) b = readSmallFile(userDir / "speedrun.txt");
    // (only a board id: game.category)
    const bool ok = b.size() < 64 && b.find('.') != std::string::npos &&
                    b.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string::npos;
    boardSetting() = ok ? b : std::string();
}
inline const std::string& board() { return boardSetting(); }
inline bool active() { return !board().empty(); }
// "any" / "100" / "all-keys"
inline std::string category() {
    const std::string b = board();
    const size_t dot = b.find('.');
    return dot == std::string::npos ? b : b.substr(dot + 1);
}

class Timer {
public:
    void start() {
        if (m_running || m_done) return;
        m_start = std::chrono::steady_clock::now();
        m_running = true;
    }
    void stop() {
        if (!m_running) return;
        m_end = std::chrono::steady_clock::now();
        m_running = false;
        m_done = true;
    }
    void reset() { m_running = m_done = false; }
    bool running() const { return m_running; }
    bool done() const { return m_done; }
    int64_t ms() const {
        if (!m_running && !m_done) return 0;
        const auto end = m_running ? std::chrono::steady_clock::now() : m_end;
        return std::chrono::duration_cast<std::chrono::milliseconds>(end - m_start).count();
    }

private:
    std::chrono::steady_clock::time_point m_start{}, m_end{};
    bool m_running = false, m_done = false;
};

// Why this run cannot go to the leaderboard (English; the games translate the cases they show): "" when it can.
enum class Block { None, DebugMode, Mods, NotSignedIn, Unverified, Unavailable };
inline Block blocked(bool debugMode, const std::vector<std::string>& mods, const Client& c) {
    if (debugMode) return Block::DebugMode;
    if (!mods.empty()) return Block::Mods;
    switch (availability()) {
    case Availability::Available: break;
    default: return Block::Unavailable;
    }
    if (!c.hasSessionStore() || !c.signedIn()) return Block::NotSignedIn;
    if (!c.account().value("email_verified", false)) return Block::Unverified;
    return Block::None;
}

// The submission (blocking: run it on a worker). details: the splits etc. for moderators.
inline Result<json> submit(Client& c, int64_t ms, const json& details = json::object()) {
    json d = details.is_object() ? details : json::object();
    d["timing"] = "rta";
    return c.submit(board(), ms, false, {}, d);
}

// One run as a game drives it: start() at the new game's start, finish() at the category's end trigger (the time is
// fixed then), and poll() every frame for the submission's outcome. The game draws the timer and the status in its own
// font and words (State / block()).
class Run {
public:
    enum class State { Idle, Running, Blocked, Sending, Sent, Failed };
    explicit Run(const std::string& game) : m_client(game) {}
    Client& client() { return m_client; }
    void start() {
        if (!active() || m_state != State::Idle) return;
        m_timer.start();
        m_state = State::Running;
    }
    // debugMode / mods: the game's truthful state (a blocked run keeps its time on screen and is not sent)
    void finish(bool debugMode, const std::vector<std::string>& mods, const json& details = json::object()) {
        if (m_state != State::Running) return;
        m_timer.stop();
        m_block = blocked(debugMode, mods, m_client);
        if (m_block != Block::None) {
            m_state = State::Blocked;
            return;
        }
        m_state = State::Sending;
        const int64_t ms = m_timer.ms();
        Client* c = &m_client;
        m_task.start([c, ms, details] { return submit(*c, ms, details); });
    }
    void poll() {
        if (m_state != State::Sending || !m_task.ready()) return;
        auto r = m_task.take();
        if (r.ok()) {
            m_state = State::Sent;
            m_personalBest = r.value.value("personal_best", false);
            const json best = r.value.value("best", json::object());
            m_rank = best.is_object() ? best.value("rank", 0) : 0;
        } else {
            m_state = State::Failed;
            m_error = r.error.code;
            m_message = r.error.message;
        }
    }
    State state() const { return m_state; }
    Block block() const { return m_block; }
    int64_t ms() const { return m_timer.ms(); }
    bool running() const { return m_state == State::Running; }
    bool personalBest() const { return m_personalBest; }
    int rank() const { return m_rank; }
    const std::string& errorCode() const { return m_error; }
    const std::string& message() const { return m_message; }

private:
    Client m_client;
    Timer m_timer;
    Task<Result<json>> m_task;
    State m_state = State::Idle;
    Block m_block = Block::None;
    bool m_personalBest = false;
    int m_rank = 0;
    std::string m_error, m_message;
};

} // namespace shadownet::speedrun
